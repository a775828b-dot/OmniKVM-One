// OmniKVM-One Rev 4.0 — Standalone Zero-Dependency Windows Target Sync Agent
// Drop this single EXE onto ANY Windows Target PC (no SSH, no Python, no VC++ runtime needed!)
// and double-click to enable instant bidirectional Chinese clipboard & drag-and-drop file transfer!
//
// Usage:
//   OmniKVMTargetAgent.exe [--port 8766] [--token omnikvm]   (TCP mode: double-click on Windows Target)
//   OmniKVMTargetAgent.exe --stdio                           (SSH mode: invoked by Windows OpenSSH Server!)
//
// Uses the exact same binary protocol as software/omnikvm_sync_agent.py and native_app/sync_bridge.h.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <io.h>
#include <fcntl.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

namespace proto {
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

inline void put_u16(std::vector<uint8_t>& o, uint16_t v) { o.push_back(v & 0xFF); o.push_back((v >> 8) & 0xFF); }
inline void put_u32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((v >> (i * 8)) & 0xFF); }
inline void put_u64(std::vector<uint8_t>& o, uint64_t v) { for (int i = 0; i < 8; ++i) o.push_back((v >> (i * 8)) & 0xFF); }
inline uint16_t get_u16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
inline uint32_t get_u32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
inline uint64_t get_u64(const uint8_t* p) { uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= (uint64_t(p[i]) << (i * 8)); return v; }

inline std::string wide_to_utf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, ws.data(), int(ws.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), int(ws.size()), &s[0], n, nullptr, nullptr);
    return s;
}
inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring ws(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &ws[0], n);
    return ws;
}
inline uint64_t fnv1a_64(const void* d, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(d);
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h ^ (uint64_t(len) << 32);
}
inline std::wstring safe_filename_w(const std::wstring& raw) {
    std::wstring name = raw;
    size_t pos = name.find_last_of(L"/\\");
    if (pos != std::wstring::npos) name = name.substr(pos + 1);
    std::wstring out;
    for (wchar_t c : name) {
        if (c < 32 || wcschr(L"<>:\"/\\|?*", c)) out.push_back(L'_');
        else out.push_back(c);
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    while (!out.empty() && (out.front() == L' ' || out.front() == L'.')) out.erase(out.begin());
    return out.empty() ? L"omnikvm_file" : out;
}
} // namespace proto

static std::wstring get_desktop_dir() {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p)) && p) {
        std::wstring dir(p);
        CoTaskMemFree(p);
        return dir;
    }
    wchar_t prof[MAX_PATH]{};
    GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH);
    return std::wstring(prof) + L"\\Desktop";
}

static std::string get_identity() {
    char host[128]{};
    if (gethostname(host, sizeof(host) - 1) != 0) strcpy_s(host, sizeof(host), "windows");
    return std::string("windows:") + host;
}

static bool open_clip_retry() {
    for (int i = 0; i < 6; ++i) {
        if (OpenClipboard(nullptr)) return true;
        Sleep(15);
    }
    return false;
}

static bool write_clip_text(const std::wstring& ws) {
    if (!open_clip_retry()) return false;
    EmptyClipboard();
    size_t bytes = (ws.size() + 1) * sizeof(wchar_t);
    HGLOBAL hm = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hm) { CloseClipboard(); return false; }
    void* p = GlobalLock(hm);
    std::memcpy(p, ws.c_str(), bytes);
    GlobalUnlock(hm);
    bool ok = (SetClipboardData(CF_UNICODETEXT, hm) != nullptr);
    if (!ok) GlobalFree(hm);
    CloseClipboard();
    return ok;
}

static bool write_clip_files(const std::vector<std::wstring>& files) {
    if (files.empty() || !open_clip_retry()) return false;
    size_t wc = 1;
    for (const auto& f : files) wc += f.size() + 1;
    size_t total = sizeof(DROPFILES) + wc * sizeof(wchar_t);
    EmptyClipboard();
    HGLOBAL hm = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, total);
    if (!hm) { CloseClipboard(); return false; }
    auto* df = static_cast<DROPFILES*>(GlobalLock(hm));
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<uint8_t*>(df) + sizeof(DROPFILES));
    for (const auto& f : files) {
        std::memcpy(dst, f.c_str(), (f.size() + 1) * sizeof(wchar_t));
        dst += f.size() + 1;
    }
    *dst = L'\0';
    GlobalUnlock(hm);
    bool ok = (SetClipboardData(CF_HDROP, hm) != nullptr);
    if (!ok) GlobalFree(hm);
    CloseClipboard();
    return ok;
}

static uint64_t files_sig(const std::vector<std::wstring>& files) {
    std::string acc;
    for (const auto& f : files) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        acc += proto::wide_to_utf8(f);
        if (GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &fad)) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "|%lu|%lu|%lu|%lu\n",
                          fad.nFileSizeHigh, fad.nFileSizeLow,
                          fad.ftLastWriteTime.dwHighDateTime, fad.ftLastWriteTime.dwLowDateTime);
            acc += buf;
        }
    }
    return proto::fnv1a_64(acc.data(), acc.size());
}

static bool read_clip_state(std::string& outText, std::vector<std::wstring>& outFiles) {
    outText.clear();
    outFiles.clear();
    if (!open_clip_retry()) return false;
    if (IsClipboardFormatAvailable(CF_HDROP)) {
        HANDLE h = GetClipboardData(CF_HDROP);
        if (h) {
            UINT cnt = DragQueryFileW(static_cast<HDROP>(h), 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < cnt; ++i) {
                UINT ln = DragQueryFileW(static_cast<HDROP>(h), i, nullptr, 0);
                if (ln == 0) continue;
                std::wstring p(ln, L'\0');
                DragQueryFileW(static_cast<HDROP>(h), i, &p[0], ln + 1);
                DWORD attr = GetFileAttributesW(p.c_str());
                if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    outFiles.push_back(std::move(p));
                }
            }
        }
    } else if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
            if (p) {
                std::wstring ws(p);
                GlobalUnlock(h);
                outText = proto::wide_to_utf8(ws);
            }
        }
    }
    CloseClipboard();
    return !outText.empty() || !outFiles.empty();
}

struct IoChannel {
    bool isStdio = false;
    SOCKET sock = INVALID_SOCKET;
    HANDLE hIn = INVALID_HANDLE_VALUE;
    HANDLE hOut = INVALID_HANDLE_VALUE;

    bool send_all(const void* data, size_t len) const {
        const char* p = static_cast<const char*>(data);
        size_t sent = 0;
        while (sent < len) {
            if (isStdio) {
                DWORD w = 0;
                if (!WriteFile(hOut, p + sent, DWORD(len - sent), &w, nullptr) || w == 0) return false;
                sent += w;
            } else {
                int n = send(sock, p + sent, int(len - sent), 0);
                if (n <= 0) return false;
                sent += size_t(n);
            }
        }
        return true;
    }

    bool recv_exact(void* dst, size_t len) const {
        char* p = static_cast<char*>(dst);
        size_t got = 0;
        while (got < len) {
            if (isStdio) {
                DWORD r = 0;
                if (!ReadFile(hIn, p + got, DWORD(len - got), &r, nullptr) || r == 0) return false;
                got += r;
            } else {
                int n = recv(sock, p + got, int(len - got), 0);
                if (n <= 0) return false;
                got += size_t(n);
            }
        }
        return true;
    }
};

static bool send_frame(const IoChannel& ch, std::mutex& mu, uint32_t type, const void* payload, uint32_t len) {
    std::lock_guard<std::mutex> lk(mu);
    uint8_t hdr[8];
    hdr[0] = type & 0xFF; hdr[1] = (type >> 8) & 0xFF; hdr[2] = (type >> 16) & 0xFF; hdr[3] = (type >> 24) & 0xFF;
    hdr[4] = len & 0xFF;  hdr[5] = (len >> 8) & 0xFF;  hdr[6] = (len >> 16) & 0xFF;  hdr[7] = (len >> 24) & 0xFF;
    if (!ch.send_all(hdr, 8)) return false;
    if (len > 0 && payload) return ch.send_all(payload, len);
    return true;
}

static bool recv_frame(const IoChannel& ch, uint32_t& type, std::vector<uint8_t>& pl) {
    uint8_t hdr[8];
    if (!ch.recv_exact(hdr, 8)) return false;
    type = proto::get_u32(hdr);
    uint32_t len = proto::get_u32(hdr + 4);
    if (len > proto::MAX_FRAME_LEN) return false;
    pl.resize(len);
    if (len > 0 && !ch.recv_exact(pl.data(), len)) return false;
    return true;
}

static void handle_session(const IoChannel& ch, bool requireAuth, const std::string& expectedToken, const std::wstring& saveDir) {
    uint32_t t = 0;
    std::vector<uint8_t> pl;
    if (requireAuth) {
        int nodelay = 1;
        setsockopt(ch.sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
        DWORD authTo = 5000;
        setsockopt(ch.sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&authTo), sizeof(authTo));
        if (!recv_frame(ch, t, pl) || t != proto::MSG_AUTH) {
            std::fprintf(stderr, "[OmniKVM Target Agent] Rejected client (missing AUTH)\n");
            return;
        }
        std::string tok(reinterpret_cast<const char*>(pl.data()), pl.size());
        if (tok != expectedToken) {
            std::fprintf(stderr, "[OmniKVM Target Agent] Rejected client (invalid token)\n");
            return;
        }
        DWORD noTo = 0;
        setsockopt(ch.sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&noTo), sizeof(noTo));
    }

    std::mutex writeMu;
    std::mutex stateMu;
    std::atomic<bool> alive{ true };
    uint64_t lastTextHash = 0;
    uint64_t lastFilesHash = 0;
    uint32_t batchCounter = 1;

    {
        std::string txt;
        std::vector<std::wstring> files;
        if (read_clip_state(txt, files)) {
            if (!txt.empty()) lastTextHash = proto::fnv1a_64(txt.data(), txt.size());
            if (!files.empty()) lastFilesHash = files_sig(files);
        }
    }

    std::string id = get_identity();
    if (!send_frame(ch, writeMu, proto::MSG_PONG, id.data(), uint32_t(id.size()))) return;
    if (!ch.isStdio) std::printf("[OmniKVM Target Agent] Connected and authenticated (%s)\n", id.c_str());

    std::thread poller([&]() {
        DWORD lastSeq = GetClipboardSequenceNumber();
        while (alive.load()) {
            DWORD seq = GetClipboardSequenceNumber();
            if (seq != lastSeq) {
                lastSeq = seq;
                std::string txt;
                std::vector<std::wstring> files;
                if (read_clip_state(txt, files)) {
                    if (!txt.empty() && txt.size() <= proto::MAX_TEXT_LEN) {
                        uint64_t h = proto::fnv1a_64(txt.data(), txt.size());
                        bool emit = false;
                        {
                            std::lock_guard<std::mutex> lk(stateMu);
                            if (h != lastTextHash) { lastTextHash = h; emit = true; }
                        }
                        if (emit) {
                            if (!send_frame(ch, writeMu, proto::MSG_TEXT_UTF8, txt.data(), uint32_t(txt.size()))) {
                                alive.store(false);
                                break;
                            }
                        }
                    } else if (!files.empty()) {
                        uint64_t sig = files_sig(files);
                        bool emit = false;
                        uint32_t bid = 0;
                        {
                            std::lock_guard<std::mutex> lk(stateMu);
                            if (sig != lastFilesHash) { lastFilesHash = sig; bid = ++batchCounter; emit = true; }
                        }
                        if (emit) {
                            uint16_t cnt = uint16_t(std::min<size_t>(files.size(), 65535));
                            for (uint16_t idx = 0; idx < cnt; ++idx) {
                                WIN32_FILE_ATTRIBUTE_DATA fad{};
                                if (!GetFileAttributesExW(files[idx].c_str(), GetFileExInfoStandard, &fad)) continue;
                                uint64_t sz = (uint64_t(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
                                std::string pathU8 = proto::wide_to_utf8(files[idx]);
                                size_t slash = files[idx].find_last_of(L"\\/");
                                std::wstring base = (slash != std::wstring::npos) ? files[idx].substr(slash + 1) : files[idx];
                                std::string nameU8 = proto::wide_to_utf8(base);
                                if (pathU8.size() > 65000 || nameU8.size() > 65000) continue;
                                std::vector<uint8_t> offer;
                                proto::put_u32(offer, bid);
                                proto::put_u16(offer, idx);
                                proto::put_u16(offer, cnt);
                                proto::put_u64(offer, sz);
                                proto::put_u16(offer, uint16_t(pathU8.size()));
                                offer.insert(offer.end(), pathU8.begin(), pathU8.end());
                                proto::put_u16(offer, uint16_t(nameU8.size()));
                                offer.insert(offer.end(), nameU8.begin(), nameU8.end());
                                if (!send_frame(ch, writeMu, proto::MSG_FILE_OFFER, offer.data(), uint32_t(offer.size()))) {
                                    alive.store(false);
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            Sleep(120);
        }
    });

    std::ofstream rxFp;
    std::wstring rxTmp, rxFinal;
    uint32_t rxBatchId = 0;
    uint16_t rxBatchCount = 1;
    std::vector<std::wstring> rxBatchFiles;
    std::vector<uint8_t> txBuf(proto::CHUNK_SIZE);

    while (alive.load()) {
        if (!recv_frame(ch, t, pl)) break;
        if (t == proto::MSG_PING) {
            if (!send_frame(ch, writeMu, proto::MSG_PONG, id.data(), uint32_t(id.size()))) break;
        } else if (t == proto::MSG_TEXT_UTF8) {
            if (!pl.empty() && pl.size() <= proto::MAX_TEXT_LEN) {
                std::string u8(reinterpret_cast<const char*>(pl.data()), pl.size());
                uint64_t h = proto::fnv1a_64(u8.data(), u8.size());
                {
                    std::lock_guard<std::mutex> lk(stateMu);
                    lastTextHash = h;
                }
                write_clip_text(proto::utf8_to_wide(u8));
            }
        } else if (t == proto::MSG_FILE_BEGIN) {
            if (rxFp.is_open()) { rxFp.close(); DeleteFileW(rxTmp.c_str()); }
            if (pl.size() >= 10) {
                uint16_t nlen = proto::get_u16(pl.data());
                if (pl.size() >= size_t(2 + nlen + 8)) {
                    std::string rawName(reinterpret_cast<const char*>(pl.data() + 2), nlen);
                    size_t off = 2 + nlen + 8;
                    uint32_t bid = 0; uint16_t idx = 0, cnt = 1;
                    if (pl.size() >= off + 8) {
                        bid = proto::get_u32(pl.data() + off);
                        idx = proto::get_u16(pl.data() + off + 4);
                        cnt = proto::get_u16(pl.data() + off + 6);
                    }
                    if (bid != rxBatchId || idx == 0) {
                        rxBatchId = bid; rxBatchCount = std::max<uint16_t>(1, cnt); rxBatchFiles.clear();
                    }
                    CreateDirectoryW(saveDir.c_str(), nullptr);
                    std::wstring safe = proto::safe_filename_w(proto::utf8_to_wide(rawName));
                    rxFinal = saveDir + L"\\" + safe;
                    rxTmp = saveDir + L"\\.omnikvm_" + safe + L".part";
                    rxFp.open(rxTmp, std::ios::binary | std::ios::trunc);
                }
            }
        } else if (t == proto::MSG_FILE_CHUNK) {
            if (rxFp.is_open() && !pl.empty()) {
                rxFp.write(reinterpret_cast<const char*>(pl.data()), std::streamsize(pl.size()));
            }
        } else if (t == proto::MSG_FILE_END) {
            if (rxFp.is_open()) {
                rxFp.flush();
                rxFp.close();
                if (MoveFileExW(rxTmp.c_str(), rxFinal.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                    std::string savedU8 = proto::wide_to_utf8(rxFinal);
                    if (!ch.isStdio) std::printf("[OmniKVM Target Agent] Saved file: %s\n", savedU8.c_str());
                    send_frame(ch, writeMu, proto::MSG_STATUS_NOTE, savedU8.data(), uint32_t(savedU8.size()));
                    rxBatchFiles.push_back(rxFinal);
                    if (rxBatchFiles.size() >= rxBatchCount) {
                        {
                            std::lock_guard<std::mutex> lk(stateMu);
                            lastFilesHash = files_sig(rxBatchFiles);
                        }
                        write_clip_files(rxBatchFiles);
                    }
                } else {
                    DeleteFileW(rxTmp.c_str());
                }
            }
        } else if (t == proto::MSG_FILE_PULL_REQ) {
            if (pl.size() >= 10) {
                uint32_t bid = proto::get_u32(pl.data());
                uint16_t idx = proto::get_u16(pl.data() + 4);
                uint16_t cnt = proto::get_u16(pl.data() + 6);
                uint16_t plen = proto::get_u16(pl.data() + 8);
                if (pl.size() >= size_t(10 + plen)) {
                    std::wstring fpath = proto::utf8_to_wide(std::string(reinterpret_cast<const char*>(pl.data() + 10), plen));
                    std::ifstream ifs(fpath, std::ios::binary | std::ios::ate);
                    if (ifs.is_open()) {
                        uint64_t total = uint64_t(ifs.tellg());
                        ifs.seekg(0, std::ios::beg);
                        size_t sl = fpath.find_last_of(L"\\/");
                        std::string nameU8 = proto::wide_to_utf8(sl != std::wstring::npos ? fpath.substr(sl + 1) : fpath);
                        std::vector<uint8_t> bpl;
                        proto::put_u16(bpl, uint16_t(nameU8.size()));
                        bpl.insert(bpl.end(), nameU8.begin(), nameU8.end());
                        proto::put_u64(bpl, total);
                        proto::put_u32(bpl, bid);
                        proto::put_u16(bpl, idx);
                        proto::put_u16(bpl, cnt);
                        if (send_frame(ch, writeMu, proto::MSG_FILE_BEGIN, bpl.data(), uint32_t(bpl.size()))) {
                            while (ifs) {
                                ifs.read(reinterpret_cast<char*>(txBuf.data()), std::streamsize(txBuf.size()));
                                std::streamsize n = ifs.gcount();
                                if (n <= 0) break;
                                if (!send_frame(ch, writeMu, proto::MSG_FILE_CHUNK, txBuf.data(), uint32_t(n))) break;
                            }
                            send_frame(ch, writeMu, proto::MSG_FILE_END, nullptr, 0);
                        }
                    }
                }
            }
        }
    }

    alive.store(false);
    if (rxFp.is_open()) { rxFp.close(); DeleteFileW(rxTmp.c_str()); }
    poller.join();
    if (!ch.isStdio) std::printf("[OmniKVM Target Agent] Client disconnected\n");
}

int main(int argc, char** argv) {
    uint16_t port = 8766;
    std::string token = "omnikvm";
    bool stdioMode = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--stdio") == 0) stdioMode = true;
        else if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) port = uint16_t(std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--token") == 0 && i + 1 < argc) token = argv[++i];
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;

    std::wstring saveDir = get_desktop_dir();
    if (stdioMode) {
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
        IoChannel ch;
        ch.isStdio = true;
        ch.hIn = GetStdHandle(STD_INPUT_HANDLE);
        ch.hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        handle_session(ch, false, "", saveDir);
        WSACleanup();
        return 0;
    }

    SetConsoleOutputCP(CP_UTF8);
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(srv, 4) == SOCKET_ERROR) {
        std::printf("[ERROR] Failed to bind TCP port %u\n", unsigned(port));
        closesocket(srv);
        WSACleanup();
        return 1;
    }

    std::printf("=========================================================\n");
    std::printf(" OmniKVM-One Rev 4.0 — Windows Target Sync Agent\n");
    std::printf("=========================================================\n");
    std::printf(" Listening : 0.0.0.0:%u\n", unsigned(port));
    std::printf(" Token     : %s\n", token.c_str());
    std::printf(" Save Dir  : %s\n", proto::wide_to_utf8(saveDir).c_str());

    char host[128]{};
    if (gethostname(host, sizeof(host) - 1) == 0) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        if (getaddrinfo(host, nullptr, &hints, &res) == 0 && res) {
            std::printf(" Local IP  :");
            for (auto* p = res; p; p = p->ai_next) {
                char ip[64]{};
                inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(p->ai_addr)->sin_addr, ip, sizeof(ip));
                if (std::strncmp(ip, "127.", 4) != 0) std::printf(" %s", ip);
            }
            std::printf("\n");
            freeaddrinfo(res);
        }
    }
    std::printf("---------------------------------------------------------\n");
    std::printf(" 在主控端点击【AI接入】或 omnikvm_sync.ini 设 mode=tcp 与上方 IP 即可互通!\n");
    std::printf(" (亦支持 Windows OpenSSH 下通过 OmniKVMTargetAgent.exe --stdio 免开端口运行)\n");
    std::printf(" 按 Ctrl+C 或关闭窗口可退出。\n\n");

    while (true) {
        sockaddr_in ca{};
        int calen = sizeof(ca);
        SOCKET client = accept(srv, reinterpret_cast<sockaddr*>(&ca), &calen);
        if (client == INVALID_SOCKET) break;
        char cip[64]{};
        inet_ntop(AF_INET, &ca.sin_addr, cip, sizeof(cip));
        std::printf("[OmniKVM Target Agent] Incoming connection from %s:%u\n", cip, unsigned(ntohs(ca.sin_port)));
        IoChannel ch;
        ch.isStdio = false;
        ch.sock = client;
        handle_session(ch, true, token, saveDir);
        closesocket(client);
    }

    closesocket(srv);
    WSACleanup();
    return 0;
}
