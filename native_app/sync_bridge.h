#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

// Unified OmniKVM-One Rev 4.0 Bidirectional Clipboard & File Transfer Bridge
// Universal, zero-hardcoding design:
//   - mode=ssh : Persistent hidden ssh.exe stdio pipe to ANY Linux/Bazzite/macOS/Windows-OpenSSH target
//   - mode=tcp : Direct LAN TCP socket + token to standalone OmniKVMTargetAgent.exe / omnikvm_sync_agent.py
//   - mode=off : Pure hardware KVM mode (default for fresh installs; zero network traffic or crosstalk)

static constexpr UINT WM_APP_SYNC_EVENT = WM_APP + 2;

namespace sync_proto {
static constexpr uint32_t MSG_TEXT_UTF8     = 0x4F4B0001;
static constexpr uint32_t MSG_FILE_BEGIN    = 0x4F4B0002;
static constexpr uint32_t MSG_FILE_CHUNK    = 0x4F4B0003;
static constexpr uint32_t MSG_FILE_END      = 0x4F4B0004;
static constexpr uint32_t MSG_FILE_OFFER    = 0x4F4B0005;
static constexpr uint32_t MSG_FILE_PULL_REQ = 0x4F4B0006;
static constexpr uint32_t MSG_PING          = 0x4F4B0007;
static constexpr uint32_t MSG_PONG          = 0x4F4B0008;
static constexpr uint32_t MSG_AUTH          = 0x4F4B0009;
static constexpr uint32_t MSG_STATUS_NOTE   = 0x4F4B000A;

static constexpr uint32_t MAX_FRAME_LEN     = 16u * 1024u * 1024u;
static constexpr uint32_t MAX_TEXT_LEN      = 2u * 1024u * 1024u;
static constexpr size_t   CHUNK_SIZE        = 65536u;

inline void put_u16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
inline void put_u32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}
inline void put_u64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}
inline uint16_t get_u16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline uint32_t get_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t get_u64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= (static_cast<uint64_t>(p[i]) << (i * 8));
    return v;
}

inline std::string wide_to_utf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), &out[0], len, nullptr, nullptr);
    return out;
}

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], len);
    return out;
}

inline uint64_t fnv1a_64(const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h ^ (static_cast<uint64_t>(len) << 32);
}

inline std::wstring safe_filename_w(const std::wstring& raw) {
    std::wstring name = raw;
    size_t pos = name.find_last_of(L"/\\");
    if (pos != std::wstring::npos) name = name.substr(pos + 1);
    std::wstring out;
    out.reserve(name.size());
    for (wchar_t c : name) {
        if (c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' ||
            c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*') {
            out.push_back(L'_');
        } else {
            out.push_back(c);
        }
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    while (!out.empty() && (out.front() == L' ' || out.front() == L'.')) out.erase(out.begin());
    if (out.empty()) out = L"omnikvm_file";
    return out;
}

inline std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", unsigned(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

inline std::string trim_copy(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}
} // namespace sync_proto

struct SyncConfig {
    bool enabled = false;
    std::string mode = "off"; // "ssh", "tcp", or "off" (universal clean default!)
    std::string ssh_target;
    std::string remote_agent = "~/.local/bin/omnikvm_sync_agent.py";
    std::string tcp_host;
    uint16_t tcp_port = 8766;
    std::string token = "omnikvm";
    uint64_t max_auto_pull_mb = 100;
};

struct SshHostEntry {
    std::string alias;
    std::string hostname;
    std::string user;
    std::string port;
};

struct SshDiscovery {
    std::vector<SshHostEntry> config_hosts;
    std::vector<std::string> known_lan_hosts;
    std::vector<std::string> pub_keys; // filenames only, NEVER private keys!
};

struct SyncUiEvent {
    enum class Kind { Toast, ApplyText, ApplyFiles, StateChanged };
    Kind kind = Kind::Toast;
    std::wstring text;
    std::vector<std::wstring> files;
    int toast_ms = 2800;
};

class SyncBridge {
public:
    ~SyncBridge() { stop(); }

    void start(HWND notifyHwnd) {
        notifyHwnd_ = notifyHwnd;
        init_paths();
        ensure_default_ini();
        load_config();

        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) wsaStarted_ = true;

        running_.store(true);
        bool startOn = cfg_.enabled && is_config_runnable(cfg_);
        enabled_.store(startOn);
        connThread_ = std::thread([this]() { connection_loop(); });
        txThread_ = std::thread([this]() { transfer_loop(); });
    }

    void stop() {
        if (!running_.exchange(false)) return;
        enabled_.store(false);
        signal_cancel_transport();
        txCv_.notify_all();
        if (connThread_.joinable()) connThread_.join();
        if (txThread_.joinable()) txThread_.join();
        cleanup_transport_handles();
        if (wsaStarted_) {
            WSACleanup();
            wsaStarted_ = false;
        }
    }

    bool is_enabled() const { return enabled_.load(); }
    bool is_connected() const { return connected_.load(); }

    SyncConfig get_config() const {
        std::lock_guard<std::mutex> lk(cfgMu_);
        return cfg_;
    }

    std::string mode_str() const {
        std::lock_guard<std::mutex> lk(cfgMu_);
        return cfg_.mode;
    }

    std::string peer_label() const {
        std::lock_guard<std::mutex> lk(statusMu_);
        return peerLabel_;
    }

    std::string last_error() const {
        std::lock_guard<std::mutex> lk(statusMu_);
        return lastError_;
    }

    std::wstring ini_path() const { return iniPath_; }
    std::wstring exe_dir() const { return exeDir_; }

    // Hot-update configuration from AI Agent / MCP / UI and persist to omnikvm_sync.ini!
    bool update_config(const SyncConfig& nc) {
        SyncConfig clean = nc;
        std::transform(clean.mode.begin(), clean.mode.end(), clean.mode.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (clean.mode != "ssh" && clean.mode != "tcp" && clean.mode != "off") clean.mode = "off";
        if (clean.remote_agent.empty()) clean.remote_agent = "~/.local/bin/omnikvm_sync_agent.py";
        if (clean.tcp_port == 0) clean.tcp_port = 8766;
        if (clean.max_auto_pull_mb == 0) clean.max_auto_pull_mb = 100;

        {
            std::lock_guard<std::mutex> lk(cfgMu_);
            cfg_ = clean;
        }
        save_config_ini(clean);

        bool shouldRun = clean.enabled && is_config_runnable(clean);
        enabled_.store(false);
        signal_cancel_transport();
        if (shouldRun) {
            set_status("", "connecting");
            enabled_.store(true);
            std::wstring target = sync_proto::utf8_to_wide(clean.mode == "tcp" ? clean.tcp_host : clean.ssh_target);
            push_toast(L"已更新协同目标 (" + sync_proto::utf8_to_wide(clean.mode) + L": " + target + L")，正在连接...", 2800);
        } else {
            set_status("", "paused");
            push_toast(L"已切换为纯硬件模式（未开启网络协同）", 2600);
        }
        push_ui_event({ SyncUiEvent::Kind::StateChanged });
        return true;
    }

    // Toggle ON/OFF from toolbar button; turning ON reloads omnikvm_sync.ini immediately!
    bool toggle_enabled() {
        if (enabled_.load()) {
            enabled_.store(false);
            signal_cancel_transport();
            set_status("", "paused");
            push_ui_event({ SyncUiEvent::Kind::StateChanged });
            push_toast(L"已切换为纯硬件模式（双向协同已暂停）", 2600);
            return false;
        } else {
            load_config();
            SyncConfig cur = get_config();
            if (!is_config_runnable(cur)) {
                set_status("", "unconfigured");
                push_ui_event({ SyncUiEvent::Kind::StateChanged });
                push_toast(L"尚未配置协同目标：点击【AI接入】让你的 Agent 自动配置，或右键【协同】编辑配置", 4200);
                return false;
            }
            enabled_.store(true);
            set_status("", "connecting");
            push_ui_event({ SyncUiEvent::Kind::StateChanged });
            std::wstring m = sync_proto::utf8_to_wide(cur.mode);
            std::wstring tgt = sync_proto::utf8_to_wide(cur.mode == "tcp" ? cur.tcp_host : cur.ssh_target);
            push_toast(L"正在连接双向协同 (" + m + L": " + tgt + L")...", 2400);
            return true;
        }
    }

    // Safely inspect %USERPROFILE%\.ssh\config, known_hosts (LAN IPs only), and *.pub filenames
    static SshDiscovery discover_ssh_env() {
        SshDiscovery out;
        wchar_t prof[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH) == 0) return out;
        std::wstring sshDir = std::wstring(prof) + L"\\.ssh";

        // 1. Parse ~/.ssh/config Host blocks (aliases, HostName, User, Port only)
        {
            std::ifstream ifs(sshDir + L"\\config");
            if (ifs.is_open()) {
                std::string line;
                std::vector<SshHostEntry> active;
                auto flush_active = [&]() {
                    for (auto& e : active) {
                        if (!e.alias.empty() && e.alias != "*" && e.alias.find('*') == std::string::npos && e.alias.find('?') == std::string::npos) {
                            out.config_hosts.push_back(e);
                        }
                    }
                    active.clear();
                };
                while (std::getline(ifs, line)) {
                    size_t hash = line.find('#');
                    if (hash != std::string::npos) line.resize(hash);
                    line = sync_proto::trim_copy(line);
                    if (line.empty()) continue;
                    std::istringstream iss(line);
                    std::string key;
                    iss >> key;
                    std::string keyLow = key;
                    std::transform(keyLow.begin(), keyLow.end(), keyLow.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (keyLow == "host") {
                        flush_active();
                        std::string alias;
                        while (iss >> alias) {
                            SshHostEntry e;
                            e.alias = alias;
                            active.push_back(std::move(e));
                        }
                    } else if (!active.empty()) {
                        std::string val;
                        std::getline(iss, val);
                        val = sync_proto::trim_copy(val);
                        if (keyLow == "hostname") {
                            for (auto& e : active) e.hostname = val;
                        } else if (keyLow == "user") {
                            for (auto& e : active) e.user = val;
                        } else if (keyLow == "port") {
                            for (auto& e : active) e.port = val;
                        }
                    }
                }
                flush_active();
            }
        }

        // 2. Scan unhashed private-LAN hosts from ~/.ssh/known_hosts
        {
            std::ifstream ifs(sshDir + L"\\known_hosts");
            std::set<std::string> seen;
            if (ifs.is_open()) {
                std::string line;
                while (std::getline(ifs, line)) {
                    line = sync_proto::trim_copy(line);
                    if (line.empty() || line[0] == '#' || line[0] == '|') continue;
                    size_t sp = line.find_first_of(" \t");
                    if (sp == std::string::npos) continue;
                    std::string hostField = line.substr(0, sp);
                    std::stringstream ss(hostField);
                    std::string item;
                    while (std::getline(ss, item, ',')) {
                        if (item.size() > 2 && item.front() == '[') {
                            size_t rb = item.find(']');
                            if (rb != std::string::npos) item = item.substr(1, rb - 1);
                        }
                        bool isLan = item.rfind("192.168.", 0) == 0 ||
                                     item.rfind("10.", 0) == 0 ||
                                     (item.size() > 6 && item.rfind(".local") == item.size() - 6);
                        if (!isLan && item.rfind("172.", 0) == 0) {
                            int oct2 = std::atoi(item.c_str() + 4);
                            if (oct2 >= 16 && oct2 <= 31) isLan = true;
                        }
                        if (isLan && seen.insert(item).second && out.known_lan_hosts.size() < 24) {
                            out.known_lan_hosts.push_back(item);
                        }
                    }
                }
            }
        }

        // 3. List existing *.pub public keys (filenames only)
        {
            WIN32_FIND_DATAW fd{};
            HANDLE hFind = FindFirstFileW((sshDir + L"\\*.pub").c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                        out.pub_keys.push_back(sync_proto::wide_to_utf8(fd.cFileName));
                    }
                } while (FindNextFileW(hFind, &fd));
                FindClose(hFind);
            }
        }
        return out;
    }

    // Called from UI thread on WM_CLIPBOARDUPDATE (100% non-blocking!)
    bool on_local_text_utf8(const std::string& utf8) {
        if (!connected_.load() || utf8.empty() || utf8.size() > sync_proto::MAX_TEXT_LEN) return false;
        uint64_t h = sync_proto::fnv1a_64(utf8.data(), utf8.size());
        {
            std::lock_guard<std::mutex> lk(hashMu_);
            if (h == lastTextHash_) return false;
            lastTextHash_ = h;
        }
        {
            std::lock_guard<std::mutex> lk(txMu_);
            pendingText_ = utf8;
            hasPendingText_ = true;
        }
        txCv_.notify_one();
        return true;
    }

    void record_applied_text_utf8(const std::string& utf8) {
        uint64_t h = sync_proto::fnv1a_64(utf8.data(), utf8.size());
        std::lock_guard<std::mutex> lk(hashMu_);
        lastTextHash_ = h;
    }

    bool queue_send_files(const std::vector<std::wstring>& paths) {
        if (paths.empty()) return false;
        if (!connected_.load()) {
            push_toast(L"当前为纯硬件模式（未连接协同）：点击【AI接入】让 Agent 一键部署双向传文件", 3600);
            return false;
        }
        std::vector<std::wstring> files;
        int skippedDirs = 0;
        for (const auto& p : paths) {
            DWORD attr = GetFileAttributesW(p.c_str());
            if (attr == INVALID_FILE_ATTRIBUTES) continue;
            if (attr & FILE_ATTRIBUTE_DIRECTORY) {
                ++skippedDirs;
                continue;
            }
            files.push_back(p);
        }
        if (files.empty()) {
            if (skippedDirs > 0) push_toast(L"暂仅支持拖拽文件（文件夹请打包成 zip 后拖入）", 3200);
            return false;
        }
        if (skippedDirs > 0) {
            push_toast(L"已跳过 " + std::to_wstring(skippedDirs) + L" 个文件夹，正在发送文件...", 2500);
        }
        {
            std::lock_guard<std::mutex> lk(txMu_);
            txFileQueue_.push_back(std::move(files));
        }
        txCv_.notify_one();
        return true;
    }

    bool pop_ui_event(SyncUiEvent& ev) {
        std::lock_guard<std::mutex> lk(uiMu_);
        if (uiQueue_.empty()) return false;
        ev = std::move(uiQueue_.front());
        uiQueue_.pop_front();
        return true;
    }

private:
    static bool is_config_runnable(const SyncConfig& c) {
        if (c.mode == "ssh") return !c.ssh_target.empty();
        if (c.mode == "tcp") return !c.tcp_host.empty();
        return false;
    }

    void init_paths() {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring dir(exePath);
        size_t pos = dir.find_last_of(L"\\/");
        if (pos != std::wstring::npos) dir.resize(pos);
        exeDir_ = dir;
        iniPath_ = dir + L"\\omnikvm_sync.ini";

        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        pullDir_ = std::wstring(tmp) + L"OmniKVM_Pull";
        CreateDirectoryW(pullDir_.c_str(), nullptr);
    }

    // Generic template for brand-new installations (ZERO personal usernames or IPs!)
    void ensure_default_ini() {
        if (GetFileAttributesW(iniPath_.c_str()) != INVALID_FILE_ATTRIBUTES) return;
        SyncConfig def;
        save_config_ini(def);
    }

    void save_config_ini(const SyncConfig& c) {
        std::ostringstream oss;
        oss << "; OmniKVM-One Rev 4.0 通用双向剪贴板 & 拖拽传文件配置\r\n"
            << "; 推荐使用工具栏【AI接入】按钮复制提示词，让你的 AI Agent 自动检测已有 SSH 或帮新电脑部署！\r\n"
            << "; 也可以右键工具栏【协同】打开本文件手动编辑，保存后左键点击【协同】关->开立即生效。\r\n"
            << ";\r\n"
            << "; mode=off  : 纯硬件 KVM 模式（默认，适用任意陌生电脑/BIOS/无网环境）\r\n"
            << "; mode=ssh  : 免密 SSH 通道（支持 Linux/macOS/Windows-OpenSSH，ssh_target 可填 ~/.ssh/config 别名或 user@ip）\r\n"
            << "; mode=tcp  : 局域网直连（被控端运行 OmniKVMTargetAgent.exe 或 omnikvm_sync_agent.py --listen）\r\n"
            << "[sync]\r\n"
            << "enabled=" << (c.enabled ? 1 : 0) << "\r\n"
            << "mode=" << c.mode << "\r\n"
            << "ssh_target=" << c.ssh_target << "\r\n"
            << "remote_agent=" << c.remote_agent << "\r\n"
            << "tcp_host=" << c.tcp_host << "\r\n"
            << "tcp_port=" << c.tcp_port << "\r\n"
            << "token=" << c.token << "\r\n"
            << "max_auto_pull_mb=" << c.max_auto_pull_mb << "\r\n";
        std::string content = oss.str();
        HANDLE h = CreateFileW(iniPath_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
            CloseHandle(h);
        }
    }

    static std::string read_ini_utf8(const std::wstring& path, const wchar_t* key, const wchar_t* defVal) {
        wchar_t buf[512]{};
        GetPrivateProfileStringW(L"sync", key, defVal, buf, 512, path.c_str());
        return sync_proto::trim_copy(sync_proto::wide_to_utf8(buf));
    }

    void load_config() {
        SyncConfig nc;
        nc.enabled = GetPrivateProfileIntW(L"sync", L"enabled", 0, iniPath_.c_str()) != 0;
        nc.mode = read_ini_utf8(iniPath_, L"mode", L"off");
        std::transform(nc.mode.begin(), nc.mode.end(), nc.mode.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        nc.ssh_target = read_ini_utf8(iniPath_, L"ssh_target", L"");
        nc.remote_agent = read_ini_utf8(iniPath_, L"remote_agent", L"~/.local/bin/omnikvm_sync_agent.py");
        if (nc.remote_agent.empty()) nc.remote_agent = "~/.local/bin/omnikvm_sync_agent.py";
        nc.tcp_host = read_ini_utf8(iniPath_, L"tcp_host", L"");
        nc.tcp_port = static_cast<uint16_t>(std::clamp<int>(GetPrivateProfileIntW(L"sync", L"tcp_port", 8766, iniPath_.c_str()), 1, 65535));
        nc.token = read_ini_utf8(iniPath_, L"token", L"omnikvm");
        nc.max_auto_pull_mb = static_cast<uint64_t>(std::max<int>(1, GetPrivateProfileIntW(L"sync", L"max_auto_pull_mb", 100, iniPath_.c_str())));
        std::lock_guard<std::mutex> lk(cfgMu_);
        cfg_ = nc;
    }

    void push_ui_event(SyncUiEvent ev) {
        {
            std::lock_guard<std::mutex> lk(uiMu_);
            if (uiQueue_.size() > 64) uiQueue_.pop_front();
            uiQueue_.push_back(std::move(ev));
        }
        if (notifyHwnd_) PostMessageW(notifyHwnd_, WM_APP_SYNC_EVENT, 0, 0);
    }

    void push_toast(const std::wstring& msg, int ms = 2600) {
        SyncUiEvent ev;
        ev.kind = SyncUiEvent::Kind::Toast;
        ev.text = msg;
        ev.toast_ms = ms;
        push_ui_event(std::move(ev));
    }

    void set_status(const std::string& peer, const std::string& err) {
        std::lock_guard<std::mutex> lk(statusMu_);
        peerLabel_ = peer;
        lastError_ = err;
    }

    void signal_cancel_transport() {
        std::lock_guard<std::mutex> lk(ctrlMu_);
        connected_.store(false);
        if (sock_ != INVALID_SOCKET) shutdown(sock_, SD_BOTH);
        if (childProc_ != nullptr) TerminateProcess(childProc_, 0);
    }

    void cleanup_transport_handles() {
        std::lock_guard<std::mutex> wlk(writeMu_);
        std::lock_guard<std::mutex> clk(ctrlMu_);
        connected_.store(false);
        if (sock_ != INVALID_SOCKET) {
            closesocket(sock_);
            sock_ = INVALID_SOCKET;
        }
        if (pipeInWr_ != INVALID_HANDLE_VALUE) {
            CloseHandle(pipeInWr_);
            pipeInWr_ = INVALID_HANDLE_VALUE;
        }
        if (pipeOutRd_ != INVALID_HANDLE_VALUE) {
            CloseHandle(pipeOutRd_);
            pipeOutRd_ = INVALID_HANDLE_VALUE;
        }
        if (childProc_ != nullptr) {
            TerminateProcess(childProc_, 0);
            WaitForSingleObject(childProc_, 500);
            CloseHandle(childProc_);
            childProc_ = nullptr;
        }
        isTcpActive_ = false;
    }

    static bool ends_with_ci(const std::string& s, const std::string& suf) {
        if (s.size() < suf.size()) return false;
        for (size_t i = 0; i < suf.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(s[s.size() - suf.size() + i])) !=
                std::tolower(static_cast<unsigned char>(suf[i]))) return false;
        }
        return true;
    }

    bool open_ssh_transport(const SyncConfig& c) {
        if (c.ssh_target.empty()) {
            set_status("", "ssh_target_empty");
            return false;
        }
        SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
        HANDLE inRd = INVALID_HANDLE_VALUE, inWr = INVALID_HANDLE_VALUE;
        HANDLE outRd = INVALID_HANDLE_VALUE, outWr = INVALID_HANDLE_VALUE;
        if (!CreatePipe(&inRd, &inWr, &sa, 0)) return false;
        if (!CreatePipe(&outRd, &outWr, &sa, 0)) {
            CloseHandle(inRd); CloseHandle(inWr);
            return false;
        }
        SetHandleInformation(inWr, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outRd, HANDLE_FLAG_INHERIT, 0);

        HANDLE nulErr = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

        // Support both Linux/macOS python3 agent AND Windows OpenSSH OmniKVMTargetAgent.exe --stdio!
        std::wstring remoteCmd;
        if (ends_with_ci(c.remote_agent, ".exe")) {
            remoteCmd = sync_proto::utf8_to_wide(c.remote_agent) + L" --stdio";
        } else {
            remoteCmd = L"python3 " + sync_proto::utf8_to_wide(c.remote_agent) + L" --stdio";
        }

        std::wstring cmd =
            L"ssh.exe -T -o BatchMode=yes -o ConnectTimeout=4 -o ServerAliveInterval=5 -o ServerAliveCountMax=2 "
            L"-o StrictHostKeyChecking=accept-new " +
            sync_proto::utf8_to_wide(c.ssh_target) +
            L" \"" + remoteCmd + L"\"";

        STARTUPINFOW si{ sizeof(si) };
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdInput = inRd;
        si.hStdOutput = outWr;
        si.hStdError = (nulErr != INVALID_HANDLE_VALUE) ? nulErr : outWr;

        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');

        BOOL ok = CreateProcessW(
            nullptr, cmdBuf.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);

        CloseHandle(inRd);
        CloseHandle(outWr);
        if (nulErr != INVALID_HANDLE_VALUE) CloseHandle(nulErr);

        if (!ok) {
            CloseHandle(inWr);
            CloseHandle(outRd);
            set_status("", "ssh_spawn_failed");
            return false;
        }
        CloseHandle(pi.hThread);

        {
            std::lock_guard<std::mutex> wlk(writeMu_);
            std::lock_guard<std::mutex> clk(ctrlMu_);
            childProc_ = pi.hProcess;
            pipeInWr_ = inWr;
            pipeOutRd_ = outRd;
            isTcpActive_ = false;
        }
        return true;
    }

    bool open_tcp_transport(const SyncConfig& c) {
        if (c.tcp_host.empty()) {
            set_status("", "tcp_host_empty");
            return false;
        }
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        char portStr[16];
        std::snprintf(portStr, sizeof(portStr), "%u", static_cast<unsigned>(c.tcp_port));
        addrinfo* res = nullptr;
        if (getaddrinfo(c.tcp_host.c_str(), portStr, &hints, &res) != 0 || !res) {
            set_status("", "tcp_resolve_failed");
            return false;
        }

        SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if (s == INVALID_SOCKET) {
            freeaddrinfo(res);
            set_status("", "tcp_socket_failed");
            return false;
        }

        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen));
        freeaddrinfo(res);

        fd_set wfds{};
        FD_ZERO(&wfds);
        FD_SET(s, &wfds);
        timeval tv{ 3, 0 };
        int sel = select(0, nullptr, &wfds, nullptr, &tv);
        int soErr = 0;
        int soLen = sizeof(soErr);
        if (sel <= 0 || getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &soLen) != 0 || soErr != 0) {
            closesocket(s);
            set_status("", "tcp_unreachable");
            return false;
        }

        nb = 0;
        ioctlsocket(s, FIONBIO, &nb);
        int nodelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
        DWORD rcvTo = 10000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rcvTo), sizeof(rcvTo));
        DWORD sndTo = 8000;
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&sndTo), sizeof(sndTo));

        {
            std::lock_guard<std::mutex> wlk(writeMu_);
            std::lock_guard<std::mutex> clk(ctrlMu_);
            sock_ = s;
            isTcpActive_ = true;
        }

        if (!send_frame(sync_proto::MSG_AUTH, c.token.data(), static_cast<uint32_t>(c.token.size()))) {
            cleanup_transport_handles();
            set_status("", "tcp_auth_send_failed");
            return false;
        }
        return true;
    }

    bool write_all_locked(const uint8_t* data, size_t len) {
        size_t sent = 0;
        while (sent < len) {
            if (isTcpActive_) {
                SOCKET s = sock_;
                if (s == INVALID_SOCKET) return false;
                int n = send(s, reinterpret_cast<const char*>(data + sent), static_cast<int>(len - sent), 0);
                if (n <= 0) return false;
                sent += static_cast<size_t>(n);
            } else {
                HANDLE h = pipeInWr_;
                if (h == INVALID_HANDLE_VALUE) return false;
                DWORD w = 0;
                if (!WriteFile(h, data + sent, static_cast<DWORD>(len - sent), &w, nullptr) || w == 0) return false;
                sent += w;
            }
        }
        return true;
    }

    bool send_frame(uint32_t msgType, const void* payload, uint32_t len) {
        std::lock_guard<std::mutex> wlk(writeMu_);
        uint8_t hdr[8];
        hdr[0] = static_cast<uint8_t>(msgType & 0xFF);
        hdr[1] = static_cast<uint8_t>((msgType >> 8) & 0xFF);
        hdr[2] = static_cast<uint8_t>((msgType >> 16) & 0xFF);
        hdr[3] = static_cast<uint8_t>((msgType >> 24) & 0xFF);
        hdr[4] = static_cast<uint8_t>(len & 0xFF);
        hdr[5] = static_cast<uint8_t>((len >> 8) & 0xFF);
        hdr[6] = static_cast<uint8_t>((len >> 16) & 0xFF);
        hdr[7] = static_cast<uint8_t>((len >> 24) & 0xFF);
        if (!write_all_locked(hdr, 8)) return false;
        if (len > 0 && payload != nullptr) {
            if (!write_all_locked(static_cast<const uint8_t*>(payload), len)) return false;
        }
        return true;
    }

    bool read_exact(uint8_t* dst, size_t len) {
        size_t got = 0;
        while (got < len) {
            if (!running_.load() || !enabled_.load()) return false;
            if (isTcpActive_) {
                SOCKET s = sock_;
                if (s == INVALID_SOCKET) return false;
                int n = recv(s, reinterpret_cast<char*>(dst + got), static_cast<int>(len - got), 0);
                if (n > 0) {
                    got += static_cast<size_t>(n);
                } else if (n == SOCKET_ERROR && WSAGetLastError() == WSAETIMEDOUT) {
                    if (!send_frame(sync_proto::MSG_PING, nullptr, 0)) return false;
                } else {
                    return false;
                }
            } else {
                HANDLE h = pipeOutRd_;
                if (h == INVALID_HANDLE_VALUE) return false;
                DWORD r = 0;
                if (!ReadFile(h, dst + got, static_cast<DWORD>(len - got), &r, nullptr) || r == 0) return false;
                got += r;
            }
        }
        return true;
    }

    bool recv_frame(uint32_t& msgType, std::vector<uint8_t>& payload) {
        uint8_t hdr[8];
        if (!read_exact(hdr, 8)) return false;
        msgType = sync_proto::get_u32(hdr);
        uint32_t len = sync_proto::get_u32(hdr + 4);
        if (len > sync_proto::MAX_FRAME_LEN) return false;
        payload.resize(len);
        if (len > 0 && !read_exact(payload.data(), len)) return false;
        return true;
    }

    void abort_rx_file() {
        if (rxFile_.is_open()) rxFile_.close();
        if (!rxTmpPath_.empty()) {
            DeleteFileW(rxTmpPath_.c_str());
            rxTmpPath_.clear();
        }
        rxFinalPath_.clear();
    }

    void handle_rx_file_begin(const std::vector<uint8_t>& pl) {
        abort_rx_file();
        if (pl.size() < 2) return;
        uint16_t nlen = sync_proto::get_u16(pl.data());
        if (pl.size() < static_cast<size_t>(2 + nlen + 8)) return;
        std::string rawName(reinterpret_cast<const char*>(pl.data() + 2), nlen);
        size_t off = 2 + nlen;
        uint64_t totalSize = sync_proto::get_u64(pl.data() + off);
        off += 8;
        uint32_t batchId = 0;
        uint16_t idx = 0, count = 1;
        if (pl.size() >= off + 8) {
            batchId = sync_proto::get_u32(pl.data() + off);
            idx = sync_proto::get_u16(pl.data() + off + 4);
            count = sync_proto::get_u16(pl.data() + off + 6);
        }

        if (batchId != rxBatchId_ || idx == 0) {
            rxBatchId_ = batchId;
            rxBatchCount_ = std::max<uint16_t>(1, count);
            rxBatchFiles_.clear();
        }

        CreateDirectoryW(pullDir_.c_str(), nullptr);
        std::wstring safeName = sync_proto::safe_filename_w(sync_proto::utf8_to_wide(rawName));
        rxFinalPath_ = pullDir_ + L"\\" + safeName;
        rxTmpPath_ = pullDir_ + L"\\.omnikvm_" + safeName + L".part";
        rxExpectedSize_ = totalSize;
        rxReceivedSize_ = 0;
        rxFile_.open(rxTmpPath_, std::ios::binary | std::ios::trunc);
        if (!rxFile_.is_open()) {
            abort_rx_file();
            return;
        }
        push_toast(L"正在从被控端拉取: " + safeName + L"...", 2000);
    }

    void handle_rx_file_chunk(const std::vector<uint8_t>& pl) {
        if (rxFile_.is_open() && !pl.empty()) {
            rxFile_.write(reinterpret_cast<const char*>(pl.data()), static_cast<std::streamsize>(pl.size()));
            rxReceivedSize_ += pl.size();
        }
    }

    void handle_rx_file_end() {
        if (!rxFile_.is_open()) return;
        rxFile_.flush();
        rxFile_.close();
        if (MoveFileExW(rxTmpPath_.c_str(), rxFinalPath_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            rxBatchFiles_.push_back(rxFinalPath_);
            if (rxBatchFiles_.size() >= rxBatchCount_) {
                SyncUiEvent ev;
                ev.kind = SyncUiEvent::Kind::ApplyFiles;
                ev.files = rxBatchFiles_;
                std::wstring firstName = rxBatchFiles_[0];
                size_t pos = firstName.find_last_of(L"\\/");
                if (pos != std::wstring::npos) firstName = firstName.substr(pos + 1);
                if (rxBatchFiles_.size() == 1) {
                    ev.text = L"已拉取文件 " + firstName + L"（直接 Ctrl+V 粘贴）";
                } else {
                    ev.text = L"已拉取 " + std::to_wstring(rxBatchFiles_.size()) + L" 个文件（直接 Ctrl+V 粘贴）";
                }
                ev.toast_ms = 3500;
                push_ui_event(std::move(ev));
                rxBatchFiles_.clear();
            }
        } else {
            DeleteFileW(rxTmpPath_.c_str());
        }
        rxTmpPath_.clear();
        rxFinalPath_.clear();
    }

    void handle_file_offer(const std::vector<uint8_t>& pl) {
        if (pl.size() < 18) return;
        uint32_t batchId = sync_proto::get_u32(pl.data());
        uint16_t idx = sync_proto::get_u16(pl.data() + 4);
        uint16_t count = sync_proto::get_u16(pl.data() + 6);
        uint64_t size = sync_proto::get_u64(pl.data() + 8);
        uint16_t plen = sync_proto::get_u16(pl.data() + 16);
        if (pl.size() < static_cast<size_t>(18 + plen + 2)) return;
        uint16_t nlen = sync_proto::get_u16(pl.data() + 18 + plen);
        if (pl.size() < static_cast<size_t>(18 + plen + 2 + nlen)) return;

        uint64_t maxBytes = 100ULL * 1024ULL * 1024ULL;
        {
            std::lock_guard<std::mutex> lk(cfgMu_);
            maxBytes = cfg_.max_auto_pull_mb * 1024ULL * 1024ULL;
        }
        if (size > maxBytes) {
            std::string nameUtf8(reinterpret_cast<const char*>(pl.data() + 20 + plen), nlen);
            push_toast(L"被控端文件 " + sync_proto::utf8_to_wide(nameUtf8) +
                       L" 超过自动拉取上限，已跳过", 3200);
            return;
        }

        std::vector<uint8_t> req;
        req.reserve(10 + plen);
        sync_proto::put_u32(req, batchId);
        sync_proto::put_u16(req, idx);
        sync_proto::put_u16(req, count);
        sync_proto::put_u16(req, plen);
        req.insert(req.end(), pl.begin() + 18, pl.begin() + 18 + plen);
        send_frame(sync_proto::MSG_FILE_PULL_REQ, req.data(), static_cast<uint32_t>(req.size()));
    }

    void connection_loop() {
        while (running_.load()) {
            if (!enabled_.load()) {
                Sleep(150);
                continue;
            }

            SyncConfig c = get_config();
            if (!is_config_runnable(c)) {
                enabled_.store(false);
                continue;
            }

            bool opened = (c.mode == "tcp") ? open_tcp_transport(c) : open_ssh_transport(c);
            if (!opened) {
                for (int i = 0; i < 35 && running_.load() && enabled_.load(); ++i) Sleep(100);
                continue;
            }

            uint32_t msgType = 0;
            std::vector<uint8_t> payload;
            if (!recv_frame(msgType, payload) || msgType != sync_proto::MSG_PONG) {
                cleanup_transport_handles();
                if (last_error().empty() || last_error() == "connecting") {
                    set_status("", (c.mode == "tcp") ? "tcp_auth_failed" : "ssh_agent_offline");
                }
                for (int i = 0; i < 35 && running_.load() && enabled_.load(); ++i) Sleep(100);
                continue;
            }

            std::string peer(reinterpret_cast<const char*>(payload.data()), payload.size());
            connected_.store(true);
            set_status(peer, "");
            push_ui_event({ SyncUiEvent::Kind::StateChanged });
            push_toast(L"双向协同已连接: " + sync_proto::utf8_to_wide(peer), 2400);

            while (running_.load() && enabled_.load()) {
                if (!recv_frame(msgType, payload)) break;
                switch (msgType) {
                    case sync_proto::MSG_TEXT_UTF8: {
                        if (!payload.empty() && payload.size() <= sync_proto::MAX_TEXT_LEN) {
                            std::string utf8(reinterpret_cast<const char*>(payload.data()), payload.size());
                            record_applied_text_utf8(utf8);
                            SyncUiEvent ev;
                            ev.kind = SyncUiEvent::Kind::ApplyText;
                            ev.text = sync_proto::utf8_to_wide(utf8);
                            push_ui_event(std::move(ev));
                        }
                        break;
                    }
                    case sync_proto::MSG_FILE_OFFER:
                        handle_file_offer(payload);
                        break;
                    case sync_proto::MSG_FILE_BEGIN:
                        handle_rx_file_begin(payload);
                        break;
                    case sync_proto::MSG_FILE_CHUNK:
                        handle_rx_file_chunk(payload);
                        break;
                    case sync_proto::MSG_FILE_END:
                        handle_rx_file_end();
                        break;
                    case sync_proto::MSG_PONG:
                        if (!payload.empty()) {
                            std::string p(reinterpret_cast<const char*>(payload.data()), payload.size());
                            set_status(p, "");
                        }
                        break;
                    case sync_proto::MSG_STATUS_NOTE:
                        break;
                    default:
                        break;
                }
            }

            bool wasConnected = connected_.exchange(false);
            abort_rx_file();
            cleanup_transport_handles();
            if (wasConnected && running_.load()) {
                set_status("", enabled_.load() ? "reconnecting" : "paused");
                push_ui_event({ SyncUiEvent::Kind::StateChanged });
            }
            for (int i = 0; i < 30 && running_.load() && enabled_.load(); ++i) Sleep(100);
        }
    }

    void transfer_loop() {
        uint32_t batchCounter = 1;
        std::vector<uint8_t> buf(sync_proto::CHUNK_SIZE);
        while (running_.load()) {
            std::string textToSend;
            bool sendText = false;
            std::vector<std::wstring> batch;

            {
                std::unique_lock<std::mutex> lk(txMu_);
                txCv_.wait(lk, [this]() {
                    return !running_.load() || hasPendingText_ || !txFileQueue_.empty();
                });
                if (!running_.load()) break;
                if (hasPendingText_) {
                    textToSend = std::move(pendingText_);
                    pendingText_.clear();
                    hasPendingText_ = false;
                    sendText = true;
                } else if (!txFileQueue_.empty()) {
                    batch = std::move(txFileQueue_.front());
                    txFileQueue_.pop_front();
                }
            }

            if (sendText) {
                if (connected_.load() && !textToSend.empty()) {
                    send_frame(sync_proto::MSG_TEXT_UTF8, textToSend.data(), static_cast<uint32_t>(textToSend.size()));
                }
                continue;
            }

            if (batch.empty() || !connected_.load()) continue;

            uint32_t bid = ++batchCounter;
            uint16_t count = static_cast<uint16_t>(std::min<size_t>(batch.size(), 65535));
            int okCount = 0;
            std::wstring lastSentName;

            for (uint16_t idx = 0; idx < count && running_.load() && connected_.load(); ++idx) {
                const std::wstring& path = batch[idx];
                std::ifstream ifs(path, std::ios::binary | std::ios::ate);
                if (!ifs.is_open()) continue;
                uint64_t totalSize = static_cast<uint64_t>(ifs.tellg());
                ifs.seekg(0, std::ios::beg);

                std::wstring baseW = path;
                size_t pos = baseW.find_last_of(L"\\/");
                if (pos != std::wstring::npos) baseW = baseW.substr(pos + 1);
                std::string nameUtf8 = sync_proto::wide_to_utf8(baseW);
                if (nameUtf8.size() > 65000) nameUtf8.resize(65000);

                std::vector<uint8_t> beginPl;
                beginPl.reserve(2 + nameUtf8.size() + 16);
                sync_proto::put_u16(beginPl, static_cast<uint16_t>(nameUtf8.size()));
                beginPl.insert(beginPl.end(), nameUtf8.begin(), nameUtf8.end());
                sync_proto::put_u64(beginPl, totalSize);
                sync_proto::put_u32(beginPl, bid);
                sync_proto::put_u16(beginPl, idx);
                sync_proto::put_u16(beginPl, count);

                push_toast(L"正在发送: " + baseW + L"...", 2000);
                if (!send_frame(sync_proto::MSG_FILE_BEGIN, beginPl.data(), static_cast<uint32_t>(beginPl.size()))) {
                    break;
                }

                uint64_t sent = 0;
                auto lastToast = std::chrono::steady_clock::now();
                bool ok = true;
                while (ifs && running_.load() && connected_.load()) {
                    ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
                    std::streamsize n = ifs.gcount();
                    if (n <= 0) break;
                    if (!send_frame(sync_proto::MSG_FILE_CHUNK, buf.data(), static_cast<uint32_t>(n))) {
                        ok = false;
                        break;
                    }
                    sent += static_cast<uint64_t>(n);
                    auto now = std::chrono::steady_clock::now();
                    if (totalSize > 256 * 1024 && now - lastToast > std::chrono::milliseconds(250)) {
                        lastToast = now;
                        int pct = static_cast<int>(std::min<uint64_t>(100, (sent * 100) / std::max<uint64_t>(1, totalSize)));
                        push_toast(L"正在发送 " + baseW + L" (" + std::to_wstring(pct) + L"%)", 1500);
                    }
                }
                if (ok && send_frame(sync_proto::MSG_FILE_END, nullptr, 0)) {
                    ++okCount;
                    lastSentName = baseW;
                }
            }

            if (okCount == 1) {
                push_toast(L"已发送到被控端桌面: " + lastSentName, 3200);
            } else if (okCount > 1) {
                push_toast(L"已发送 " + std::to_wstring(okCount) + L" 个文件到被控端桌面", 3200);
            } else {
                push_toast(L"文件发送中断，请检查协同连接", 3000);
            }
        }
    }

    HWND notifyHwnd_ = nullptr;
    std::wstring exeDir_;
    std::wstring iniPath_;
    std::wstring pullDir_;
    bool wsaStarted_ = false;

    mutable std::mutex cfgMu_;
    SyncConfig cfg_;

    mutable std::mutex statusMu_;
    std::string peerLabel_;
    std::string lastError_;

    std::atomic<bool> running_{ false };
    std::atomic<bool> enabled_{ false };
    std::atomic<bool> connected_{ false };

    std::mutex ctrlMu_;
    std::mutex writeMu_;
    HANDLE childProc_ = nullptr;
    HANDLE pipeInWr_ = INVALID_HANDLE_VALUE;
    HANDLE pipeOutRd_ = INVALID_HANDLE_VALUE;
    SOCKET sock_ = INVALID_SOCKET;
    bool isTcpActive_ = false;

    std::mutex hashMu_;
    uint64_t lastTextHash_ = 0;

    std::mutex uiMu_;
    std::deque<SyncUiEvent> uiQueue_;

    std::mutex txMu_;
    std::condition_variable txCv_;
    std::string pendingText_;
    bool hasPendingText_ = false;
    std::deque<std::vector<std::wstring>> txFileQueue_;

    std::ofstream rxFile_;
    std::wstring rxTmpPath_;
    std::wstring rxFinalPath_;
    uint64_t rxExpectedSize_ = 0;
    uint64_t rxReceivedSize_ = 0;
    uint32_t rxBatchId_ = 0;
    uint16_t rxBatchCount_ = 1;
    std::vector<std::wstring> rxBatchFiles_;

    std::thread connThread_;
    std::thread txThread_;
};
