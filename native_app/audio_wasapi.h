#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#pragma comment(lib, "ole32.lib")

// Low-latency WASAPI Audio Passthrough: MS2130 ("C1-1 USB3 Audio" / "USB Digital Audio") -> Default Speakers
// Uses explicit 48kHz 16-bit Stereo PCM + AUTOCONVERTPCM on BOTH capture and render clients
// so it works across ANY capture/playback sample-rate & channel-mask combination on Windows 10/11.
class AudioPassthrough {
public:
    ~AudioPassthrough() { stop(); }

    void start() {
        if (running_.exchange(true)) return;
        worker_ = std::thread([this]() { run_loop(); });
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (worker_.joinable()) worker_.join();
    }

    void set_muted(bool m) { muted_.store(m); }
    bool is_muted() const { return muted_.load(); }
    bool is_active() const { return active_.load(); }
    float peak_level() const { return peak_.load(); }
    float capture_endpoint_vol() const { return cap_vol_.load(); }
    bool capture_endpoint_muted() const { return cap_muted_.load(); }

    std::string last_error() const {
        std::lock_guard<std::mutex> lk(err_mtx_);
        return err_;
    }

    std::string device_name() const {
        std::lock_guard<std::mutex> lk(err_mtx_);
        return dev_name_;
    }

private:
    void set_err(const std::string& e) {
        std::lock_guard<std::mutex> lk(err_mtx_);
        err_ = e;
    }

    static bool str_contains_ci(const std::wstring& hay, const wchar_t* needle) {
        std::wstring h = hay, n = needle;
        for (auto& c : h) c = towlower(c);
        for (auto& c : n) c = towlower(c);
        return h.find(n) != std::wstring::npos;
    }

    IMMDevice* find_ms2130_audio(IMMDeviceEnumerator* enumerator) {
        IMMDeviceCollection* col = nullptr;
        if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) || !col)
            return nullptr;
        UINT count = 0;
        col->GetCount(&count);
        IMMDevice* matched = nullptr;
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(col->Item(i, &dev)) || !dev) continue;
            IPropertyStore* props = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
                    std::wstring name(pv.pwszVal);
                    if (str_contains_ci(name, L"C1-1 USB3") ||
                        str_contains_ci(name, L"USB3 Audio") ||
                        str_contains_ci(name, L"USB Digital Audio") ||
                        str_contains_ci(name, L"MS2130")) {
                        int n = WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, nullptr, 0, nullptr, nullptr);
                        if (n > 1) {
                            std::string u8(n - 1, '\0');
                            WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, u8.data(), n, nullptr, nullptr);
                            std::lock_guard<std::mutex> lk(err_mtx_);
                            dev_name_ = u8;
                        }
                        matched = dev;
                        PropVariantClear(&pv);
                        props->Release();
                        break;
                    }
                }
                PropVariantClear(&pv);
                props->Release();
            }
            dev->Release();
        }
        col->Release();
        return matched;
    }

    void run_loop() {
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        while (running_.load()) {
            IMMDeviceEnumerator* enumerator = nullptr;
            IMMDevice* capDev = nullptr;
            IMMDevice* renDev = nullptr;
            IAudioClient* capClient = nullptr;
            IAudioClient* renClient = nullptr;
            IAudioCaptureClient* capSrv = nullptr;
            IAudioRenderClient* renSrv = nullptr;
            IAudioEndpointVolume* capEpVol = nullptr;
            HRESULT hr = S_OK;

            do {
                hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
                if (FAILED(hr) || !enumerator) { set_err("MMDeviceEnumerator failed"); break; }

                capDev = find_ms2130_audio(enumerator);
                if (!capDev) { set_err("MS2130 audio endpoint not found"); break; }

                // Inspect endpoint mute/volume (diagnostics only)
                if (SUCCEEDED(capDev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                               reinterpret_cast<void**>(&capEpVol))) && capEpVol) {
                    BOOL m = FALSE;
                    float lv = 1.0f;
                    if (SUCCEEDED(capEpVol->GetMute(&m))) cap_muted_.store(m == TRUE);
                    if (SUCCEEDED(capEpVol->GetMasterVolumeLevelScalar(&lv))) cap_vol_.store(lv);
                }

                hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &renDev);
                if (FAILED(hr) || !renDev) { set_err("Default speaker endpoint not found"); break; }

                hr = capDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&capClient));
                if (FAILED(hr) || !capClient) { set_err("capClient Activate failed"); break; }

                hr = renDev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&renClient));
                if (FAILED(hr) || !renClient) { set_err("renClient Activate failed"); break; }

                // Universal clean PCM 48kHz 16-bit Stereo with WASAPI AUTOCONVERTPCM on BOTH sides!
                WAVEFORMATEX fmt{};
                fmt.wFormatTag = WAVE_FORMAT_PCM;
                fmt.nChannels = 2;
                fmt.nSamplesPerSec = 48000;
                fmt.wBitsPerSample = 16;
                fmt.nBlockAlign = (fmt.nChannels * fmt.wBitsPerSample) / 8;
                fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
                fmt.cbSize = 0;

                const DWORD autoFlags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                const REFERENCE_TIME capDur = 400000; // 40ms ring
                const REFERENCE_TIME renDur = 600000; // 60ms ring (prevents clock-drift underruns)

                hr = capClient->Initialize(AUDCLNT_SHAREMODE_SHARED, autoFlags, capDur, 0, &fmt, nullptr);
                if (FAILED(hr)) {
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), "capClient Initialize hr=0x%08lx", static_cast<unsigned long>(hr));
                    set_err(msg);
                    break;
                }

                hr = renClient->Initialize(AUDCLNT_SHAREMODE_SHARED, autoFlags, renDur, 0, &fmt, nullptr);
                if (FAILED(hr)) {
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), "renClient Initialize hr=0x%08lx", static_cast<unsigned long>(hr));
                    set_err(msg);
                    break;
                }

                hr = capClient->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capSrv));
                if (FAILED(hr) || !capSrv) { set_err("GetService CaptureClient failed"); break; }

                hr = renClient->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&renSrv));
                if (FAILED(hr) || !renSrv) { set_err("GetService RenderClient failed"); break; }

                UINT32 renBufFrames = 0;
                renClient->GetBufferSize(&renBufFrames);

                // Pre-prime 10ms of silence into render buffer to avoid immediate start underrun
                UINT32 primeFrames = std::min<UINT32>(480, renBufFrames / 4);
                BYTE* primeBuf = nullptr;
                if (primeFrames > 0 && SUCCEEDED(renSrv->GetBuffer(primeFrames, &primeBuf)) && primeBuf) {
                    std::memset(primeBuf, 0, primeFrames * fmt.nBlockAlign);
                    renSrv->ReleaseBuffer(primeFrames, 0);
                }

                if (FAILED(capClient->Start()) || FAILED(renClient->Start())) {
                    set_err("WASAPI Start failed");
                    break;
                }

                set_err("");
                active_.store(true);
                const UINT32 frameBytes = fmt.nBlockAlign;

                while (running_.load()) {
                    UINT32 pktLen = 0;
                    if (FAILED(capSrv->GetNextPacketSize(&pktLen))) break;
                    if (pktLen == 0) {
                        Sleep(4);
                        continue;
                    }
                    while (pktLen > 0 && running_.load()) {
                        BYTE* data = nullptr;
                        UINT32 numFrames = 0;
                        DWORD flags = 0;
                        if (FAILED(capSrv->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr))) {
                            pktLen = 0;
                            break;
                        }

                        // Compute live peak amplitude for diagnostics
                        int maxAbs = 0;
                        if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data && numFrames > 0) {
                            const int16_t* samples = reinterpret_cast<const int16_t*>(data);
                            const UINT32 totalSamples = numFrames * 2;
                            for (UINT32 i = 0; i < totalSamples; i += 4) {
                                int a = samples[i] < 0 ? -samples[i] : samples[i];
                                if (a > maxAbs) maxAbs = a;
                            }
                        }
                        peak_.store(static_cast<float>(maxAbs) / 32768.0f);

                        UINT32 pad = 0;
                        if (SUCCEEDED(renClient->GetCurrentPadding(&pad)) && renBufFrames > pad) {
                            UINT32 avail = renBufFrames - pad;
                            UINT32 toWrite = (numFrames <= avail) ? numFrames : avail;
                            if (toWrite > 0) {
                                BYTE* outBuf = nullptr;
                                if (SUCCEEDED(renSrv->GetBuffer(toWrite, &outBuf)) && outBuf) {
                                    if (muted_.load() || (flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                                        std::memset(outBuf, 0, toWrite * frameBytes);
                                    } else {
                                        std::memcpy(outBuf, data, toWrite * frameBytes);
                                    }
                                    renSrv->ReleaseBuffer(toWrite, 0);
                                }
                            }
                        }
                        capSrv->ReleaseBuffer(numFrames);
                        if (FAILED(capSrv->GetNextPacketSize(&pktLen))) break;
                    }
                }
                capClient->Stop();
                renClient->Stop();
            } while (false);

            active_.store(false);
            if (capEpVol) capEpVol->Release();
            if (capSrv) capSrv->Release();
            if (renSrv) renSrv->Release();
            if (capClient) capClient->Release();
            if (renClient) renClient->Release();
            if (capDev) capDev->Release();
            if (renDev) renDev->Release();
            if (enumerator) enumerator->Release();

            if (running_.load()) Sleep(1000); // Retry cleanly if audio endpoint re-enumerated
        }

        if (SUCCEEDED(hrCo)) CoUninitialize();
    }

    std::atomic<bool> running_{false};
    std::atomic<bool> muted_{false};
    std::atomic<bool> active_{false};
    std::atomic<float> peak_{0.0f};
    std::atomic<float> cap_vol_{1.0f};
    std::atomic<bool> cap_muted_{false};
    mutable std::mutex err_mtx_;
    std::string err_;
    std::string dev_name_;
    std::thread worker_;
};
