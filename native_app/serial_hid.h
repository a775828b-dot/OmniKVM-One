#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <setupapi.h>
#include <devguid.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "advapi32.lib")

// Auto-discover OmniKVM-One Rev 4.0 CH32V203 CDC COM port (VID_1A86&PID_FE0C / OMNIKVM)
inline std::string find_omnikvm_com_port() {
    HDEVINFO hDevInfo = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT);
    if (hDevInfo == INVALID_HANDLE_VALUE) return "";

    std::string found;
    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);

    for (DWORD i = 0; SetupDiEnumDeviceInfo(hDevInfo, i, &devData); ++i) {
        char hwid[512] = {};
        if (!SetupDiGetDeviceRegistryPropertyA(hDevInfo, &devData, SPDRP_HARDWAREID, nullptr,
                                               reinterpret_cast<PBYTE>(hwid), sizeof(hwid) - 1, nullptr)) {
            continue;
        }
        char instanceId[512] = {};
        SetupDiGetDeviceInstanceIdA(hDevInfo, &devData, instanceId, sizeof(instanceId) - 1, nullptr);

        std::string combined = std::string(hwid) + " " + instanceId;
        for (char& c : combined) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));

        if (combined.find("VID_1A86&PID_FE0C") != std::string::npos ||
            combined.find("OMNIKVM") != std::string::npos) {
            HKEY hKey = SetupDiOpenDevRegKey(hDevInfo, &devData, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
            if (hKey != INVALID_HANDLE_VALUE) {
                char portName[64] = {};
                DWORD sz = sizeof(portName) - 1;
                DWORD type = 0;
                if (RegQueryValueExA(hKey, "PortName", nullptr, &type, reinterpret_cast<LPBYTE>(portName), &sz) == ERROR_SUCCESS) {
                    found = portName;
                }
                RegCloseKey(hKey);
            }
            if (!found.empty()) break;
        }
    }
    SetupDiDestroyDeviceInfoList(hDevInfo);
    return found;
}

class SerialHidEngine {
public:
    struct MouseMove {
        uint16_t x = 16384;
        uint16_t y = 16384;
        uint8_t buttons = 0;
        bool pending = false;
    };

    SerialHidEngine() {
        wake_evt_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }

    ~SerialHidEngine() {
        stop();
        if (wake_evt_) CloseHandle(wake_evt_);
    }

    void start(const std::string& preferred_port = "") {
        preferred_port_ = preferred_port;
        running_.store(true);
        worker_ = std::thread([this]() { worker_loop(); });
        SetThreadPriority(worker_.native_handle(), THREAD_PRIORITY_HIGHEST);
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (wake_evt_) SetEvent(wake_evt_);
        if (worker_.joinable()) worker_.join();
        close_port();
    }

    // Coalesced pure mouse move (zero queue lag at 500Hz+)
    void post_mouse_move(uint16_t x, uint16_t y, uint8_t buttons) {
        {
            std::lock_guard<std::mutex> lk(q_mtx_);
            mouse_.x = x;
            mouse_.y = y;
            mouse_.buttons = buttons;
            mouse_.pending = true;
        }
        SetEvent(wake_evt_);
    }

    // Ordered non-coalesced command (button transitions, wheel, keyboard, ATX)
    void post_ordered_json(const std::string& json_line) {
        {
            std::lock_guard<std::mutex> lk(q_mtx_);
            if (cmd_queue_.size() > 256) cmd_queue_.pop_front();
            cmd_queue_.push_back(json_line);
        }
        SetEvent(wake_evt_);
    }

    void post_mouse_event(uint16_t x, uint16_t y, uint8_t buttons, int8_t wheel) {
        char buf[96];
        std::snprintf(buf, sizeof(buf),
                      "{\"cmd\":\"mouse_abs\",\"x\":%u,\"y\":%u,\"buttons\":%u,\"wheel\":%d}\n",
                      x, y, buttons & 0x07, static_cast<int>(wheel));
        {
            std::lock_guard<std::mutex> lk(q_mtx_);
            mouse_.pending = false; // Drop stale hover before button/wheel transition
            cmd_queue_.push_back(buf);
        }
        SetEvent(wake_evt_);
    }

    void post_key_report(uint8_t mod, const uint8_t keys[6]) {
        char buf[96];
        std::snprintf(buf, sizeof(buf),
                      "{\"cmd\":\"key_report\",\"mod\":%u,\"keys\":[%u,%u,%u,%u,%u,%u]}\n",
                      mod, keys[0], keys[1], keys[2], keys[3], keys[4], keys[5]);
        post_ordered_json(buf);
    }

    void post_key_release() {
        post_ordered_json("{\"cmd\":\"key_release\"}\n");
    }

    void post_hid_reset() {
        post_ordered_json("{\"cmd\":\"hid_reset\"}\n");
    }

    void post_atx(const char* action) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "{\"cmd\":\"atx\",\"action\":\"%s\"}\n", action);
        post_ordered_json(buf);
    }

    // Synchronous command for MCP HTTP bridge (/api/cmd & /api/status)
    std::string send_sync(const std::string& json_line) {
        std::lock_guard<std::mutex> lk(io_mtx_);
        if (hCom_ == INVALID_HANDLE_VALUE) {
            if (!open_port_locked()) {
                return "{\"ok\":false,\"error\":\"serial_not_connected\"}";
            }
        }
        std::string line = json_line;
        if (line.empty() || line.back() != '\n') line.push_back('\n');
        std::string resp = transact_locked(line);
        if (resp.empty()) {
            close_port_locked();
            if (open_port_locked()) {
                resp = transact_locked(line);
            }
        }
        return resp.empty() ? "{\"ok\":false,\"error\":\"serial_timeout\"}" : resp;
    }

    std::string port_name() const {
        std::lock_guard<std::mutex> lk(state_mtx_);
        return active_port_;
    }

    bool connected() const { return connected_.load(); }
    bool hid_ready() const { return hid_ready_.load(); }
    bool vbus_b() const { return vbus_b_.load(); }
    uint8_t kb_leds() const { return kb_leds_.load(); }
    double last_rtt_ms() const { return last_rtt_ms_.load(); }

private:
    bool open_port_locked() {
        std::string port = preferred_port_.empty() ? find_omnikvm_com_port() : preferred_port_;
        if (port.empty()) return false;

        std::string devPath = "\\\\.\\" + port;
        HANDLE h = CreateFileA(devPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;

        DCB dcb{};
        dcb.DCBlength = sizeof(dcb);
        if (GetCommState(h, &dcb)) {
            dcb.BaudRate = CBR_115200;
            dcb.ByteSize = 8;
            dcb.Parity = NOPARITY;
            dcb.StopBits = ONESTOPBIT;
            dcb.fDtrControl = DTR_CONTROL_ENABLE;
            dcb.fRtsControl = RTS_CONTROL_ENABLE;
            SetCommState(h, &dcb);
        }

        // Win32 MSDN fast-return mode:
        // ReadIntervalTimeout=MAXDWORD + ReadTotalTimeoutMultiplier=MAXDWORD + Constant=60ms
        // -> returns IMMEDIATELY the microsecond a USB packet arrives (0ms trailing interval wait!)
        COMMTIMEOUTS to{};
        to.ReadIntervalTimeout = MAXDWORD;
        to.ReadTotalTimeoutMultiplier = MAXDWORD;
        to.ReadTotalTimeoutConstant = 60;
        to.WriteTotalTimeoutConstant = 50;
        to.WriteTotalTimeoutMultiplier = 0;
        SetCommTimeouts(h, &to);
        PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);

        hCom_ = h;
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            active_port_ = port;
        }
        connected_.store(true);
        return true;
    }

    void close_port_locked() {
        if (hCom_ != INVALID_HANDLE_VALUE) {
            CloseHandle(hCom_);
            hCom_ = INVALID_HANDLE_VALUE;
        }
        connected_.store(false);
    }

    void close_port() {
        std::lock_guard<std::mutex> lk(io_mtx_);
        close_port_locked();
    }

    std::string transact_locked(const std::string& line) {
        if (hCom_ == INVALID_HANDLE_VALUE) return "";

        auto t0 = std::chrono::steady_clock::now();
        DWORD written = 0;
        if (!WriteFile(hCom_, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) ||
            written != line.size()) {
            return "";
        }

        // Read single '\n'-terminated JSON line cleanly
        std::string out;
        out.reserve(160);
        char chunk[128];
        for (int tries = 0; tries < 8; ++tries) {
            DWORD nread = 0;
            if (!ReadFile(hCom_, chunk, sizeof(chunk), &nread, nullptr)) {
                return "";
            }
            if (nread == 0) break;
            for (DWORD i = 0; i < nread; ++i) {
                char c = chunk[i];
                if (c == '\r') continue;
                if (c == '\n') {
                    auto t1 = std::chrono::steady_clock::now();
                    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
                    last_rtt_ms_.store(ms);
                    parse_status_hints(out);
                    return out;
                }
                out.push_back(c);
            }
        }
        return out;
    }

    void parse_status_hints(const std::string& resp) {
        if (resp.find("\"hid_ready\":true") != std::string::npos) hid_ready_.store(true);
        else if (resp.find("\"hid_ready\":false") != std::string::npos) hid_ready_.store(false);

        if (resp.find("\"vbus_b\":true") != std::string::npos) vbus_b_.store(true);
        else if (resp.find("\"vbus_b\":false") != std::string::npos) vbus_b_.store(false);

        auto pos = resp.find("\"kb_leds\":");
        if (pos != std::string::npos) {
            kb_leds_.store(static_cast<uint8_t>(std::atoi(resp.c_str() + pos + 10)));
        }
    }

    void worker_loop() {
        auto last_status_poll = std::chrono::steady_clock::now() - std::chrono::seconds(10);
        while (running_.load()) {
            if (hCom_ == INVALID_HANDLE_VALUE) {
                {
                    std::lock_guard<std::mutex> lk(io_mtx_);
                    open_port_locked();
                }
                if (hCom_ == INVALID_HANDLE_VALUE) {
                    WaitForSingleObject(wake_evt_, 400);
                    continue;
                }
            }

            std::string next_cmd;
            bool has_work = false;
            {
                std::lock_guard<std::mutex> lk(q_mtx_);
                if (!cmd_queue_.empty()) {
                    next_cmd = std::move(cmd_queue_.front());
                    cmd_queue_.pop_front();
                    has_work = true;
                } else if (mouse_.pending) {
                    char buf[96];
                    std::snprintf(buf, sizeof(buf),
                                  "{\"cmd\":\"mouse_abs\",\"x\":%u,\"y\":%u,\"buttons\":%u,\"wheel\":0}\n",
                                  mouse_.x, mouse_.y, mouse_.buttons & 0x07);
                    next_cmd = buf;
                    mouse_.pending = false;
                    has_work = true;
                }
            }

            if (has_work) {
                std::lock_guard<std::mutex> lk(io_mtx_);
                if (transact_locked(next_cmd).empty()) {
                    close_port_locked();
                }
                continue;
            }

            // Periodic low-priority status poll when completely idle (every 2s)
            auto now = std::chrono::steady_clock::now();
            if (now - last_status_poll >= std::chrono::seconds(2)) {
                last_status_poll = now;
                std::lock_guard<std::mutex> lk(io_mtx_);
                if (transact_locked("{\"cmd\":\"status\"}\n").empty()) {
                    close_port_locked();
                }
            }

            WaitForSingleObject(wake_evt_, 100);
        }
    }

    std::string preferred_port_;
    mutable std::mutex state_mtx_;
    std::string active_port_;

    std::mutex io_mtx_;
    HANDLE hCom_ = INVALID_HANDLE_VALUE;

    std::mutex q_mtx_;
    MouseMove mouse_{};
    std::deque<std::string> cmd_queue_;
    HANDLE wake_evt_ = nullptr;

    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> hid_ready_{false};
    std::atomic<bool> vbus_b_{false};
    std::atomic<uint8_t> kb_leds_{0};
    std::atomic<double> last_rtt_ms_{0.0};
    std::thread worker_;
};
