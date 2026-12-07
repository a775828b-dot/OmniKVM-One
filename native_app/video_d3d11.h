#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_5.h>
#include <d3dcompiler.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wincodec.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")

// Full-screen triangle vertex shader + high-precision BT.709 Studio->Full bilinear YUY2->RGB pixel shader
static const char* kYuy2ShaderHLSL = R"(
cbuffer Params : register(b0) {
    float2 vidSize;
    float2 invVidSize;
};

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv  = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

Texture2D<float4> yuy2Tex : register(t0);

float3 yuy2_fetch_rgb(int ix, int iy) {
    ix = clamp(ix, 0, (int)vidSize.x - 1);
    iy = clamp(iy, 0, (int)vidSize.y - 1);
    float4 p = yuy2Tex.Load(int3(ix >> 1, iy, 0));
    float Y = ((ix & 1) == 0) ? p.r : p.b;
    float U = p.g;
    float V = p.a;
    // BT.709 Studio Range (Y: 16..235, UV: 16..240) -> Full Range RGB [0..1]
    float y = (Y - 0.0627451) * 1.16438356;
    float u = (U - 0.5019608) * 1.13839286;
    float v = (V - 0.5019608) * 1.13839286;
    return saturate(float3(
        y + 1.5748 * v,
        y - 0.1873 * u - 0.4681 * v,
        y + 1.8556 * u
    ));
}

float4 PSMain(VSOut inp) : SV_TARGET {
    float fx = inp.uv.x * vidSize.x - 0.5;
    float fy = inp.uv.y * vidSize.y - 0.5;
    int x0 = (int)floor(fx);
    int y0 = (int)floor(fy);
    float tx = saturate(fx - x0);
    float ty = saturate(fy - y0);

    float3 c00 = yuy2_fetch_rgb(x0,     y0);
    float3 c10 = yuy2_fetch_rgb(x0 + 1, y0);
    float3 c01 = yuy2_fetch_rgb(x0,     y0 + 1);
    float3 c11 = yuy2_fetch_rgb(x0 + 1, y0 + 1);

    float3 top = lerp(c00, c10, tx);
    float3 bot = lerp(c01, c11, tx);
    return float4(lerp(top, bot, ty), 1.0);
}
)";

struct VideoViewportRect {
    int left = 0;
    int top = 0;
    int width = 1280;
    int height = 720;
};

class NativeVideoRenderer : public IMFSourceReaderCallback {
public:
    NativeVideoRenderer() = default;
    ~NativeVideoRenderer() { shutdown(); }

    // IUnknown for IMFSourceReaderCallback
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFSourceReaderCallback)) {
            *ppv = static_cast<IMFSourceReaderCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_cnt_); }
    STDMETHODIMP_(ULONG) Release() override { return InterlockedDecrement(&ref_cnt_); }

    // IMFSourceReaderCallback
    STDMETHODIMP OnReadSample(HRESULT hrStatus, DWORD, DWORD dwStreamFlags, LONGLONG, IMFSample* pSample) override {
        if (FAILED(hrStatus) || !capturing_.load()) return S_OK;

        if (pSample && !(dwStreamFlags & MF_SOURCE_READERF_STREAMTICK)) {
            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED(pSample->ConvertToContiguousBuffer(&buf)) && buf) {
                BYTE* pData = nullptr;
                DWORD maxLen = 0, curLen = 0;
                if (SUCCEEDED(buf->Lock(&pData, &maxLen, &curLen)) && pData) {
                    const uint32_t expected = vid_w_ * vid_h_ * 2;
                    if (curLen >= expected) {
                        upload_and_present_yuy2(pData, vid_w_ * 2);
                    }
                    buf->Unlock();
                }
                buf->Release();
            }
        }

        if (capturing_.load()) {
            std::lock_guard<std::mutex> lk(mf_mtx_);
            if (capturing_.load() && reader_) {
                reader_->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, nullptr, nullptr, nullptr);
            }
        }
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

    bool init(HWND hwnd, int top_offset_px, uint32_t target_w = 1920, uint32_t target_h = 1080) {
        hwnd_ = hwnd;
        top_offset_ = top_offset_px;
        vid_w_ = target_w;
        vid_h_ = target_h;

        if (!init_d3d11()) return false;
        if (!init_media_foundation(target_w, target_h)) {
            status_text_ = "MS2130 未连接或被占用";
            return false;
        }
        return true;
    }

    // Live switch capture resolution between 1K (1920x1080@60) and 2K (2560x1440@50) without recreating D3D11!
    bool switch_resolution(uint32_t target_w, uint32_t target_h) {
        if (switching_.exchange(true)) return false;
        capturing_.store(false);
        has_frame_.store(false);
        {
            std::lock_guard<std::mutex> lk(mf_mtx_);
            if (reader_) {
                reader_->Flush(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
                reader_->Release();
                reader_ = nullptr;
            }
            if (media_src_) {
                media_src_->Shutdown();
                media_src_->Release();
                media_src_ = nullptr;
            }
        }
        Sleep(60);
        {
            std::lock_guard<std::mutex> lk(snap_mtx_);
            snap_yuy2_.clear();
        }
        bool ok = init_media_foundation(target_w, target_h);
        if (!ok) {
            status_text_ = "切换分辨率失败";
        }
        switching_.store(false);
        return ok;
    }

    void set_top_offset(int px) {
        std::lock_guard<std::mutex> lk(d3d_mtx_);
        top_offset_ = px;
        update_viewport_locked();
    }

    void on_resize(int win_w, int win_h) {
        if (win_w < 16 || win_h < 16) return;
        std::lock_guard<std::mutex> lk(d3d_mtx_);
        win_w_ = win_w;
        win_h_ = win_h;
        if (!swapchain_ || !device_) return;
        if (rtv_) { rtv_->Release(); rtv_ = nullptr; }
        ctx_->OMSetRenderTargets(0, nullptr, nullptr);
        UINT flags = allow_tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        if (SUCCEEDED(swapchain_->ResizeBuffers(2, static_cast<UINT>(win_w), static_cast<UINT>(win_h),
                                                DXGI_FORMAT_B8G8R8A8_UNORM, flags))) {
            create_rtv_locked();
            update_viewport_locked();
            render_current_locked();
        }
    }

    void repaint() {
        std::lock_guard<std::mutex> lk(d3d_mtx_);
        render_current_locked();
    }

    VideoViewportRect get_viewport_rect() const {
        std::lock_guard<std::mutex> lk(vp_mtx_);
        return vp_rect_;
    }

    // Encode latest in-memory YUY2 frame directly to PNG via Windows WIC (<15ms, zero camera lock!)
    std::vector<uint8_t> encode_latest_png(int max_width = 0) {
        std::vector<uint8_t> yuy2;
        uint32_t w = 0, h = 0;
        {
            std::lock_guard<std::mutex> lk(snap_mtx_);
            if (snap_yuy2_.empty()) return {};
            yuy2 = snap_yuy2_;
            w = vid_w_;
            h = vid_h_;
        }

        // Convert YUY2 -> BGRA32 (BT.709 Studio -> Full)
        std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
        auto clamp_u8 = [](int v) -> uint8_t {
            return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
        };
        const uint8_t* src = yuy2.data();
        uint8_t* dst = bgra.data();
        const size_t pairs = (static_cast<size_t>(w) * h) / 2;
        for (size_t i = 0; i < pairs; ++i) {
            int y0 = static_cast<int>(src[0]) - 16;
            int u  = static_cast<int>(src[1]) - 128;
            int y1 = static_cast<int>(src[2]) - 16;
            int v  = static_cast<int>(src[3]) - 128;
            src += 4;

            int c0 = y0 * 298;
            int c1 = y1 * 298;
            int r_add = 459 * v;
            int g_sub = -55 * u - 136 * v;
            int b_add = 541 * u;

            dst[0] = clamp_u8((c0 + b_add + 128) >> 8);
            dst[1] = clamp_u8((c0 + g_sub + 128) >> 8);
            dst[2] = clamp_u8((c0 + r_add + 128) >> 8);
            dst[3] = 255;

            dst[4] = clamp_u8((c1 + b_add + 128) >> 8);
            dst[5] = clamp_u8((c1 + g_sub + 128) >> 8);
            dst[6] = clamp_u8((c1 + r_add + 128) >> 8);
            dst[7] = 255;
            dst += 8;
        }

        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::vector<uint8_t> png_out;
        IWICImagingFactory* factory = nullptr;
        IWICBitmap* bmp = nullptr;
        IWICBitmapScaler* scaler = nullptr;
        IWICBitmapSource* source = nullptr;
        IStream* stream = nullptr;
        IWICBitmapEncoder* encoder = nullptr;
        IWICBitmapFrameEncode* frame = nullptr;

        do {
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&factory)))) break;
            if (FAILED(factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGRA,
                                                       w * 4, static_cast<UINT>(bgra.size()),
                                                       bgra.data(), &bmp))) break;
            source = bmp;
            UINT outW = w, outH = h;
            if (max_width > 0 && static_cast<int>(w) > max_width) {
                outW = static_cast<UINT>(max_width);
                outH = static_cast<UINT>(std::max(1, static_cast<int>(std::lround(h * (double(max_width) / w)))));
                if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
                    SUCCEEDED(scaler->Initialize(bmp, outW, outH, WICBitmapInterpolationModeFant))) {
                    source = scaler;
                }
            }

            if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) break;
            if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) break;
            if (FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) break;
            if (FAILED(encoder->CreateNewFrame(&frame, nullptr))) break;
            if (FAILED(frame->Initialize(nullptr))) break;
            if (FAILED(frame->SetSize(outW, outH))) break;
            WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
            frame->SetPixelFormat(&pf);
            if (FAILED(frame->WriteSource(source, nullptr))) break;
            if (FAILED(frame->Commit())) break;
            if (FAILED(encoder->Commit())) break;

            STATSTG stg{};
            if (SUCCEEDED(stream->Stat(&stg, STATFLAG_NONAME)) && stg.cbSize.QuadPart > 0) {
                png_out.resize(static_cast<size_t>(stg.cbSize.QuadPart));
                LARGE_INTEGER zero{};
                stream->Seek(zero, STREAM_SEEK_SET, nullptr);
                ULONG rd = 0;
                stream->Read(png_out.data(), static_cast<ULONG>(png_out.size()), &rd);
            }
        } while (false);

        if (frame) frame->Release();
        if (encoder) encoder->Release();
        if (stream) stream->Release();
        if (scaler) scaler->Release();
        if (bmp) bmp->Release();
        if (factory) factory->Release();
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return png_out;
    }

    uint32_t video_width() const { return vid_w_; }
    uint32_t video_height() const { return vid_h_; }
    double fps() const { return fps_.load(); }
    double gpu_ms() const { return gpu_ms_.load(); }
    bool is_streaming() const { return has_frame_.load(); }
    std::string device_name_utf8() const { return dev_name_utf8_; }
    std::string status_text() const { return status_text_; }

    void shutdown() {
        capturing_.store(false);
        if (reader_) {
            reader_->Flush(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
            reader_->Release();
            reader_ = nullptr;
        }
        if (media_src_) {
            media_src_->Shutdown();
            media_src_->Release();
            media_src_ = nullptr;
        }
        if (mf_started_) {
            MFShutdown();
            mf_started_ = false;
        }
        std::lock_guard<std::mutex> lk(d3d_mtx_);
        if (yuy2_srv_) { yuy2_srv_->Release(); yuy2_srv_ = nullptr; }
        if (yuy2_tex_) { yuy2_tex_->Release(); yuy2_tex_ = nullptr; }
        if (cbuf_) { cbuf_->Release(); cbuf_ = nullptr; }
        if (ps_) { ps_->Release(); ps_ = nullptr; }
        if (vs_) { vs_->Release(); vs_ = nullptr; }
        if (rtv_) { rtv_->Release(); rtv_ = nullptr; }
        if (swapchain_) { swapchain_->Release(); swapchain_ = nullptr; }
        if (ctx_) { ctx_->Release(); ctx_ = nullptr; }
        if (device_) { device_->Release(); device_ = nullptr; }
    }

private:
    bool init_d3d11() {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        win_w_ = std::max(16L, rc.right - rc.left);
        win_h_ = std::max(16L, rc.bottom - rc.top);

        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        UINT devFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, devFlags,
                                     &fl, 1, D3D11_SDK_VERSION, &device_, nullptr, &ctx_))) {
            return false;
        }

        IDXGIDevice1* dxgiDev = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory2 = nullptr;
        IDXGIFactory5* factory5 = nullptr;
        if (FAILED(device_->QueryInterface(IID_PPV_ARGS(&dxgiDev)))) return false;
        dxgiDev->SetMaximumFrameLatency(1); // Critical: zero queued GPU frames!
        dxgiDev->GetAdapter(&adapter);
        adapter->GetParent(IID_PPV_ARGS(&factory2));

        BOOL tearing = FALSE;
        if (SUCCEEDED(factory2->QueryInterface(IID_PPV_ARGS(&factory5))) && factory5) {
            if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing)))) {
                allow_tearing_ = (tearing == TRUE);
            }
            factory5->Release();
        }

        DXGI_SWAP_CHAIN_DESC1 scd{};
        scd.Width = static_cast<UINT>(win_w_);
        scd.Height = static_cast<UINT>(win_h_);
        scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.SampleDesc.Count = 1;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = 2;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scd.Scaling = DXGI_SCALING_STRETCH;
        scd.Flags = allow_tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

        HRESULT hr = factory2->CreateSwapChainForHwnd(device_, hwnd_, &scd, nullptr, nullptr, &swapchain_);
        factory2->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
        factory2->Release();
        adapter->Release();
        dxgiDev->Release();
        if (FAILED(hr)) return false;

        create_rtv_locked();

        // Compile embedded HLSL YUY2->RGB BT.709 shader
        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* psBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        if (FAILED(D3DCompile(kYuy2ShaderHLSL, std::strlen(kYuy2ShaderHLSL), nullptr, nullptr, nullptr,
                              "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &errBlob))) {
            if (errBlob) errBlob->Release();
            return false;
        }
        if (FAILED(D3DCompile(kYuy2ShaderHLSL, std::strlen(kYuy2ShaderHLSL), nullptr, nullptr, nullptr,
                              "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &errBlob))) {
            vsBlob->Release();
            if (errBlob) errBlob->Release();
            return false;
        }
        device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_);
        device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_);
        vsBlob->Release();
        psBlob->Release();

        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = 16;
        cbd.Usage = D3D11_USAGE_DEFAULT;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        device_->CreateBuffer(&cbd, nullptr, &cbuf_);

        create_yuy2_texture_locked(vid_w_, vid_h_);
        update_viewport_locked();
        return true;
    }

    void create_rtv_locked() {
        ID3D11Texture2D* backbuf = nullptr;
        if (SUCCEEDED(swapchain_->GetBuffer(0, IID_PPV_ARGS(&backbuf))) && backbuf) {
            device_->CreateRenderTargetView(backbuf, nullptr, &rtv_);
            backbuf->Release();
        }
    }

    void create_yuy2_texture_locked(uint32_t w, uint32_t h) {
        if (yuy2_srv_) { yuy2_srv_->Release(); yuy2_srv_ = nullptr; }
        if (yuy2_tex_) { yuy2_tex_->Release(); yuy2_tex_ = nullptr; }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = w / 2; // 2 pixels per RGBA8 texel: [Y0, U, Y1, V]
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DYNAMIC;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        device_->CreateTexture2D(&td, nullptr, &yuy2_tex_);
        device_->CreateShaderResourceView(yuy2_tex_, nullptr, &yuy2_srv_);

        float params[4] = { static_cast<float>(w), static_cast<float>(h),
                            1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h) };
        ctx_->UpdateSubresource(cbuf_, 0, nullptr, params, 0, 0);
    }

    void update_viewport_locked() {
        int avail_w = std::max(1, win_w_);
        int avail_h = std::max(1, win_h_ - top_offset_);
        double boxRatio = static_cast<double>(avail_w) / avail_h;
        double vidRatio = static_cast<double>(vid_w_) / std::max(1u, vid_h_);

        int dw = avail_w, dh = avail_h, ox = 0, oy = top_offset_;
        if (boxRatio > vidRatio) {
            dw = static_cast<int>(std::lround(avail_h * vidRatio));
            ox = (avail_w - dw) / 2;
        } else {
            dh = static_cast<int>(std::lround(avail_w / vidRatio));
            oy = top_offset_ + (avail_h - dh) / 2;
        }
        std::lock_guard<std::mutex> lk(vp_mtx_);
        vp_rect_ = { ox, oy, std::max(1, dw), std::max(1, dh) };
    }

    static bool wstr_has_ci(const std::wstring& hay, const wchar_t* needle) {
        std::wstring h = hay, n = needle;
        for (auto& c : h) c = towlower(c);
        for (auto& c : n) c = towlower(c);
        return h.find(n) != std::wstring::npos;
    }

    bool init_media_foundation(uint32_t target_w, uint32_t target_h) {
        if (!mf_started_) {
            if (FAILED(MFStartup(MF_VERSION))) return false;
            mf_started_ = true;
        }

        IMFAttributes* enumAttr = nullptr;
        IMFActivate** devices = nullptr;
        UINT32 count = 0;

        if (FAILED(MFCreateAttributes(&enumAttr, 1))) return false;
        enumAttr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        if (FAILED(MFEnumDeviceSources(enumAttr, &devices, &count)) || count == 0) {
            enumAttr->Release();
            return false;
        }
        enumAttr->Release();

        UINT32 chosen = 0;
        int bestScore = -1;
        std::wstring chosenName;
        for (UINT32 i = 0; i < count; ++i) {
            WCHAR* name = nullptr;
            UINT32 nlen = 0;
            WCHAR* sym = nullptr;
            UINT32 slen = 0;
            devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &nlen);
            devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &sym, &slen);

            std::wstring wn = name ? name : L"";
            std::wstring ws = sym ? sym : L"";
            int score = 0;
            if (wstr_has_ci(ws, L"vid_345f&pid_2130")) score = 100;
            else if (wstr_has_ci(ws, L"vid_534d&pid_2130")) score = 90;
            else if (wstr_has_ci(wn, L"C1-1 USB3") || wstr_has_ci(wn, L"MS2130") || wstr_has_ci(wn, L"USB3 Video")) score = 80;
            else if (wstr_has_ci(wn, L"USB Video")) score = 50;

            if (score > bestScore) {
                bestScore = score;
                chosen = i;
                chosenName = wn;
            }
            if (name) CoTaskMemFree(name);
            if (sym) CoTaskMemFree(sym);
        }

        if (!chosenName.empty()) {
            int n = WideCharToMultiByte(CP_UTF8, 0, chosenName.c_str(), -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
                dev_name_utf8_.resize(n - 1);
                WideCharToMultiByte(CP_UTF8, 0, chosenName.c_str(), -1, dev_name_utf8_.data(), n, nullptr, nullptr);
            }
        }

        HRESULT hr = devices[chosen]->ActivateObject(IID_PPV_ARGS(&media_src_));
        for (UINT32 i = 0; i < count; ++i) devices[i]->Release();
        CoTaskMemFree(devices);
        if (FAILED(hr) || !media_src_) return false;

        IMFAttributes* readerAttr = nullptr;
        MFCreateAttributes(&readerAttr, 4);
        readerAttr->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, static_cast<IMFSourceReaderCallback*>(this));
        readerAttr->SetUINT32(MF_LOW_LATENCY, TRUE);
        readerAttr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, FALSE); // ZERO CPU color conversion!
        readerAttr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);

        hr = MFCreateSourceReaderFromMediaSource(media_src_, readerAttr, &reader_);
        readerAttr->Release();
        if (FAILED(hr) || !reader_) return false;

        // Explicitly select native UNCOMPRESSED YUY2 1920x1080 @ 60fps!
        IMFMediaType* bestType = nullptr;
        int bestMtScore = -1;
        uint32_t bestW = target_w, bestH = target_h;

        for (DWORD idx = 0;; ++idx) {
            IMFMediaType* mt = nullptr;
            if (FAILED(reader_->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, idx, &mt))) break;
            GUID sub{};
            UINT32 w = 0, h = 0, fn = 0, fd = 1;
            mt->GetGUID(MF_MT_SUBTYPE, &sub);
            MFGetAttributeSize(mt, MF_MT_FRAME_SIZE, &w, &h);
            MFGetAttributeRatio(mt, MF_MT_FRAME_RATE, &fn, &fd);
            double rfps = fd ? (double(fn) / fd) : 0.0;

            if (sub == MFVideoFormat_YUY2 && w <= 2560 && h <= 1600) {
                int s = 100;
                if (w == target_w && h == target_h) s += 2000;
                else if (w == 1920 && h == 1080) s += 900;
                else if (w == 2560 && h == 1440) s += 800;
                else if (w == 1280 && h == 720) s += 500;
                s += static_cast<int>(rfps * 2.0);
                if (s > bestMtScore) {
                    bestMtScore = s;
                    bestW = w;
                    bestH = h;
                    if (bestType) bestType->Release();
                    bestType = mt;
                    bestType->AddRef();
                }
            }
            mt->Release();
        }

        if (!bestType) return false;
        hr = reader_->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, bestType);
        bestType->Release();
        if (FAILED(hr)) return false;

        {
            std::lock_guard<std::mutex> lk(d3d_mtx_);
            vid_w_ = bestW;
            vid_h_ = bestH;
            create_yuy2_texture_locked(vid_w_, vid_h_);
            update_viewport_locked();
        }

        {
            std::lock_guard<std::mutex> lk(mf_mtx_);
            capturing_.store(true);
            fps_start_ = std::chrono::steady_clock::now();
            fps_frames_ = 0;
            status_text_ = "YUY2 4:2:2 无损直出";
            hr = reader_->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, nullptr, nullptr, nullptr);
        }
        return SUCCEEDED(hr);
    }

    void upload_and_present_yuy2(const uint8_t* yuy2_data, uint32_t src_pitch) {
        auto t0 = std::chrono::steady_clock::now();

        {
            std::lock_guard<std::mutex> lk(snap_mtx_);
            size_t total = static_cast<size_t>(vid_w_) * vid_h_ * 2;
            if (snap_yuy2_.size() != total) snap_yuy2_.resize(total);
            std::memcpy(snap_yuy2_.data(), yuy2_data, total);
        }

        {
            std::lock_guard<std::mutex> lk(d3d_mtx_);
            if (!ctx_ || !yuy2_tex_ || !rtv_) return;

            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(ctx_->Map(yuy2_tex_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                if (mapped.RowPitch == src_pitch) {
                    std::memcpy(mapped.pData, yuy2_data, static_cast<size_t>(src_pitch) * vid_h_);
                } else {
                    uint8_t* dst = static_cast<uint8_t*>(mapped.pData);
                    for (uint32_t y = 0; y < vid_h_; ++y) {
                        std::memcpy(dst + static_cast<size_t>(y) * mapped.RowPitch,
                                    yuy2_data + static_cast<size_t>(y) * src_pitch, src_pitch);
                    }
                }
                ctx_->Unmap(yuy2_tex_, 0);
            }
            has_frame_.store(true);
            render_current_locked();
        }

        auto t1 = std::chrono::steady_clock::now();
        gpu_ms_.store(std::chrono::duration<double, std::milli>(t1 - t0).count());

        fps_frames_++;
        double elapsed = std::chrono::duration<double>(t1 - fps_start_).count();
        if (elapsed >= 1.0) {
            fps_.store(fps_frames_ / elapsed);
            fps_frames_ = 0;
            fps_start_ = t1;
        }
    }

    void render_current_locked() {
        if (!ctx_ || !rtv_ || !swapchain_) return;
        const float bg[4] = { 0.02f, 0.03f, 0.06f, 1.0f };
        ctx_->OMSetRenderTargets(1, &rtv_, nullptr);
        ctx_->ClearRenderTargetView(rtv_, bg);

        if (has_frame_.load() && yuy2_srv_) {
            VideoViewportRect vr = get_viewport_rect();
            D3D11_VIEWPORT vp{};
            vp.TopLeftX = static_cast<float>(vr.left);
            vp.TopLeftY = static_cast<float>(vr.top);
            vp.Width = static_cast<float>(vr.width);
            vp.Height = static_cast<float>(vr.height);
            vp.MinDepth = 0.0f;
            vp.MaxDepth = 1.0f;
            ctx_->RSSetViewports(1, &vp);

            ctx_->IASetInputLayout(nullptr);
            ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx_->VSSetShader(vs_, nullptr, 0);
            ctx_->PSSetShader(ps_, nullptr, 0);
            ctx_->PSSetConstantBuffers(0, 1, &cbuf_);
            ctx_->PSSetShaderResources(0, 1, &yuy2_srv_);
            ctx_->Draw(3, 0);

            ID3D11ShaderResourceView* nullSrv = nullptr;
            ctx_->PSSetShaderResources(0, 1, &nullSrv);
        }

        // Present immediately with ZERO VSync queue wait!
        UINT presentFlags = allow_tearing_ ? DXGI_PRESENT_ALLOW_TEARING : 0;
        swapchain_->Present(0, presentFlags);
    }

    LONG ref_cnt_ = 1;
    HWND hwnd_ = nullptr;
    int top_offset_ = 36;
    int win_w_ = 1280;
    int win_h_ = 720;
    uint32_t vid_w_ = 1920;
    uint32_t vid_h_ = 1080;
    bool allow_tearing_ = false;
    bool mf_started_ = false;

    std::mutex d3d_mtx_;
    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    IDXGISwapChain1* swapchain_ = nullptr;
    ID3D11RenderTargetView* rtv_ = nullptr;
    ID3D11VertexShader* vs_ = nullptr;
    ID3D11PixelShader* ps_ = nullptr;
    ID3D11Buffer* cbuf_ = nullptr;
    ID3D11Texture2D* yuy2_tex_ = nullptr;
    ID3D11ShaderResourceView* yuy2_srv_ = nullptr;

    std::mutex mf_mtx_;
    IMFMediaSource* media_src_ = nullptr;
    IMFSourceReader* reader_ = nullptr;

    mutable std::mutex vp_mtx_;
    VideoViewportRect vp_rect_{};

    std::mutex snap_mtx_;
    std::vector<uint8_t> snap_yuy2_;

    std::atomic<bool> capturing_{false};
    std::atomic<bool> switching_{false};
    std::atomic<bool> has_frame_{false};
    std::atomic<double> fps_{0.0};
    std::atomic<double> gpu_ms_{0.0};
    std::chrono::steady_clock::time_point fps_start_;
    int fps_frames_ = 0;
    std::string dev_name_utf8_;
    std::string status_text_;
};
