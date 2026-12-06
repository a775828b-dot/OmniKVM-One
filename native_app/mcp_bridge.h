#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "hid_keymap.h"
#include "serial_hid.h"
#include "video_d3d11.h"
#include "audio_wasapi.h"
#include "sync_bridge.h"
#include "agent_kit.h"

#pragma comment(lib, "ws2_32.lib")

// Ultra-lightweight WinSock2 HTTP bridge on 127.0.0.1:8765 so BOTH AI MCP Server AND
// zero-install CLI/Agent prompts can see 1080p frames, send CH32V203 HID/ATX commands,
// inspect local ~/.ssh discovery, and hot-configure bidirectional clipboard/file sync!
class LocalMcpBridge {
public:
    ~LocalMcpBridge() { stop(); }

    void start(SerialHidEngine* serial, NativeVideoRenderer* video, AudioPassthrough* audio,
               SyncBridge* sync = nullptr, uint16_t port = 8765) {
        serial_ = serial;
        video_ = video;
        audio_ = audio;
        sync_ = sync;
        port_ = port;
        running_.store(true);
        worker_ = std::thread([this]() { serve_loop(); });
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (listen_sock_ != INVALID_SOCKET) {
            closesocket(listen_sock_);
            listen_sock_ = INVALID_SOCKET;
        }
        if (worker_.joinable()) worker_.join();
    }

private:
    static void send_http(SOCKET s, const char* status, const char* ctype, const void* body, size_t len) {
        char hdr[256];
        int n = std::snprintf(hdr, sizeof(hdr),
                              "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                              status, ctype, len);
        send(s, hdr, n, 0);
        if (len > 0) {
            const char* p = static_cast<const char*>(body);
            size_t sent = 0;
            while (sent < len) {
                int r = send(s, p + sent, static_cast<int>(len - sent), 0);
                if (r <= 0) break;
                sent += static_cast<size_t>(r);
            }
        }
    }

    // Minimal safe flat-JSON extractors for POST /api/sync_config
    static size_t find_json_val(const std::string& json, const char* key) {
        std::string needle = std::string("\"") + key + "\"";
        size_t pos = json.find(needle);
        if (pos == std::string::npos) return std::string::npos;
        pos = json.find(':', pos + needle.size());
        if (pos == std::string::npos) return std::string::npos;
        ++pos;
        while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
        return (pos < json.size()) ? pos : std::string::npos;
    }

    static bool json_get_string(const std::string& json, const char* key, std::string& out) {
        size_t pos = find_json_val(json, key);
        if (pos == std::string::npos || json[pos] != '"') return false;
        ++pos;
        std::string val;
        while (pos < json.size()) {
            char c = json[pos++];
            if (c == '\\' && pos < json.size()) {
                char e = json[pos++];
                switch (e) {
                    case '"':  val.push_back('"'); break;
                    case '\\': val.push_back('\\'); break;
                    case '/':  val.push_back('/'); break;
                    case 'n':  val.push_back('\n'); break;
                    case 'r':  val.push_back('\r'); break;
                    case 't':  val.push_back('\t'); break;
                    default:   val.push_back(e); break;
                }
            } else if (c == '"') {
                out = std::move(val);
                return true;
            } else {
                val.push_back(c);
            }
        }
        return false;
    }

    static bool json_get_bool(const std::string& json, const char* key, bool& out) {
        size_t pos = find_json_val(json, key);
        if (pos == std::string::npos) return false;
        if (json.compare(pos, 4, "true") == 0) { out = true; return true; }
        if (json.compare(pos, 5, "false") == 0) { out = false; return true; }
        if (json[pos] == '1') { out = true; return true; }
        if (json[pos] == '0') { out = false; return true; }
        return false;
    }

    static bool json_get_int(const std::string& json, const char* key, int64_t& out) {
        size_t pos = find_json_val(json, key);
        if (pos == std::string::npos) return false;
        if (!std::isdigit(static_cast<unsigned char>(json[pos])) && json[pos] != '-') return false;
        out = std::strtoll(json.c_str() + pos, nullptr, 10);
        return true;
    }

    std::string build_sync_config_json() const {
        SyncConfig c = sync_ ? sync_->get_config() : SyncConfig{};
        SshDiscovery disc = SyncBridge::discover_ssh_env();
        agent_kit::RuntimePaths rp = sync_
            ? agent_kit::resolve_paths(sync_->exe_dir(), sync_->ini_path())
            : agent_kit::RuntimePaths{};

        std::ostringstream oss;
        oss << "{\"ok\":true"
            << ",\"enabled\":" << (c.enabled ? "true" : "false")
            << ",\"connected\":" << ((sync_ && sync_->is_connected()) ? "true" : "false")
            << ",\"peer\":\"" << sync_proto::json_escape(sync_ ? sync_->peer_label() : "") << "\""
            << ",\"error\":\"" << sync_proto::json_escape(sync_ ? sync_->last_error() : "") << "\""
            << ",\"mode\":\"" << sync_proto::json_escape(c.mode) << "\""
            << ",\"ssh_target\":\"" << sync_proto::json_escape(c.ssh_target) << "\""
            << ",\"remote_agent\":\"" << sync_proto::json_escape(c.remote_agent) << "\""
            << ",\"tcp_host\":\"" << sync_proto::json_escape(c.tcp_host) << "\""
            << ",\"tcp_port\":" << c.tcp_port
            << ",\"token\":\"" << sync_proto::json_escape(c.token) << "\""
            << ",\"max_auto_pull_mb\":" << c.max_auto_pull_mb
            << ",\"paths\":{"
            << "\"exe_dir\":\"" << sync_proto::json_escape(rp.exe_dir) << "\""
            << ",\"ini_path\":\"" << sync_proto::json_escape(rp.ini_path) << "\""
            << ",\"sync_agent_py\":\"" << sync_proto::json_escape(rp.sync_agent_py) << "\""
            << ",\"target_agent_exe\":\"" << sync_proto::json_escape(rp.target_agent_exe) << "\""
            << ",\"mcp_server_py\":\"" << sync_proto::json_escape(rp.mcp_server_py) << "\""
            << ",\"python_exe\":\"" << sync_proto::json_escape(rp.python_exe) << "\""
            << "}"
            << ",\"ssh_discovery\":{\"config_hosts\":[";
        for (size_t i = 0; i < disc.config_hosts.size(); ++i) {
            if (i > 0) oss << ",";
            const auto& h = disc.config_hosts[i];
            oss << "{\"alias\":\"" << sync_proto::json_escape(h.alias) << "\""
                << ",\"hostname\":\"" << sync_proto::json_escape(h.hostname) << "\""
                << ",\"user\":\"" << sync_proto::json_escape(h.user) << "\""
                << ",\"port\":\"" << sync_proto::json_escape(h.port) << "\"}";
        }
        oss << "],\"known_lan_hosts\":[";
        for (size_t i = 0; i < disc.known_lan_hosts.size(); ++i) {
            if (i > 0) oss << ",";
            oss << "\"" << sync_proto::json_escape(disc.known_lan_hosts[i]) << "\"";
        }
        oss << "],\"pub_keys\":[";
        for (size_t i = 0; i < disc.pub_keys.size(); ++i) {
            if (i > 0) oss << ",";
            oss << "\"" << sync_proto::json_escape(disc.pub_keys[i]) << "\"";
        }
        oss << "]}}";
        return oss.str();
    }

    void handle_client(SOCKET c) {
        DWORD tv = 3000;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

        std::string req;
        req.reserve(2048);
        char buf[1024];
        size_t hdr_end = std::string::npos;
        size_t content_len = 0;

        while (req.size() < 262144) {
            int n = recv(c, buf, sizeof(buf), 0);
            if (n <= 0) break;
            req.append(buf, n);
            if (hdr_end == std::string::npos) {
                hdr_end = req.find("\r\n\r\n");
                if (hdr_end != std::string::npos) {
                    auto cl = req.find("Content-Length:");
                    if (cl == std::string::npos) cl = req.find("content-length:");
                    if (cl != std::string::npos && cl < hdr_end) {
                        content_len = static_cast<size_t>(std::atoi(req.c_str() + cl + 15));
                    }
                }
            }
            if (hdr_end != std::string::npos && req.size() >= hdr_end + 4 + content_len) break;
        }

        if (hdr_end == std::string::npos) {
            closesocket(c);
            return;
        }

        std::string first_line = req.substr(0, req.find("\r\n"));
        std::string body = req.substr(hdr_end + 4, content_len);

        if (first_line.rfind("GET /api/status", 0) == 0) {
            SyncConfig sc = sync_ ? sync_->get_config() : SyncConfig{};
            std::string activeTarget = (sc.mode == "tcp") ? sc.tcp_host : sc.ssh_target;
            char json[1536];
            std::snprintf(json, sizeof(json),
                          "{\"ok\":true,\"mode\":\"native\",\"board\":\"OmniKVM-One-Rev4\",\"fw\":\"4.0.0-ch32v203\","
                          "\"serial_port\":\"%s\",\"video_device\":\"%s\",\"video_resolution\":\"%ux%u\","
                          "\"video_fps\":%.1f,\"gpu_ms\":%.2f,\"last_rtt_ms\":%.2f,"
                          "\"audio_active\":%s,\"audio_muted\":%s,\"audio_in_vol\":%.2f,\"audio_in_muted\":%s,"
                          "\"audio_peak\":%.4f,\"audio_err\":\"%s\","
                          "\"sync_enabled\":%s,\"sync_connected\":%s,\"sync_mode\":\"%s\","
                          "\"sync_target\":\"%s\",\"sync_peer\":\"%s\",\"sync_err\":\"%s\","
                          "\"target_power\":%s,\"vbus_b\":%s,\"hid_ready\":%s,\"kb_leds\":%u,\"ms2130_powered\":true}",
                          serial_->port_name().c_str(),
                          video_->device_name_utf8().c_str(),
                          video_->video_width(), video_->video_height(),
                          video_->fps(), video_->gpu_ms(), serial_->last_rtt_ms(),
                          (audio_ && audio_->is_active()) ? "true" : "false",
                          (audio_ && audio_->is_muted()) ? "true" : "false",
                          audio_ ? audio_->capture_endpoint_vol() : 0.0f,
                          (audio_ && audio_->capture_endpoint_muted()) ? "true" : "false",
                          audio_ ? audio_->peak_level() : 0.0f,
                          audio_ ? sync_proto::json_escape(audio_->last_error()).c_str() : "",
                          (sync_ && sync_->is_enabled()) ? "true" : "false",
                          (sync_ && sync_->is_connected()) ? "true" : "false",
                          sync_proto::json_escape(sc.mode).c_str(),
                          sync_proto::json_escape(activeTarget).c_str(),
                          sync_proto::json_escape(sync_ ? sync_->peer_label() : "").c_str(),
                          sync_proto::json_escape(sync_ ? sync_->last_error() : "").c_str(),
                          serial_->vbus_b() ? "true" : "false",
                          serial_->vbus_b() ? "true" : "false",
                          serial_->hid_ready() ? "true" : "false",
                          static_cast<unsigned>(serial_->kb_leds()));
            send_http(c, "200 OK", "application/json; charset=utf-8", json, std::strlen(json));
        } else if (first_line.rfind("GET /api/sync_config", 0) == 0) {
            std::string out = build_sync_config_json();
            send_http(c, "200 OK", "application/json; charset=utf-8", out.data(), out.size());
        } else if (first_line.rfind("POST /api/sync_config", 0) == 0) {
            if (!sync_) {
                const char* err = "{\"ok\":false,\"error\":\"sync_unavailable\"}";
                send_http(c, "503 Service Unavailable", "application/json", err, std::strlen(err));
            } else {
                SyncConfig nc = sync_->get_config();
                bool bval = false;
                int64_t ival = 0;
                std::string sval;
                if (json_get_bool(body, "enabled", bval)) nc.enabled = bval;
                if (json_get_string(body, "mode", sval)) nc.mode = sval;
                if (json_get_string(body, "ssh_target", sval)) nc.ssh_target = sval;
                if (json_get_string(body, "remote_agent", sval)) nc.remote_agent = sval;
                if (json_get_string(body, "tcp_host", sval)) nc.tcp_host = sval;
                if (json_get_int(body, "tcp_port", ival) && ival >= 1 && ival <= 65535) nc.tcp_port = static_cast<uint16_t>(ival);
                if (json_get_string(body, "token", sval)) nc.token = sval;
                if (json_get_int(body, "max_auto_pull_mb", ival) && ival >= 1 && ival <= 4096) nc.max_auto_pull_mb = static_cast<uint64_t>(ival);
                sync_->update_config(nc);
                std::string out = build_sync_config_json();
                send_http(c, "200 OK", "application/json; charset=utf-8", out.data(), out.size());
            }
        } else if (first_line.rfind("GET /api/agent_kit", 0) == 0) {
            SyncConfig sc = sync_ ? sync_->get_config() : SyncConfig{};
            SshDiscovery disc = SyncBridge::discover_ssh_env();
            agent_kit::RuntimePaths rp = sync_
                ? agent_kit::resolve_paths(sync_->exe_dir(), sync_->ini_path())
                : agent_kit::RuntimePaths{};
            bool conn = sync_ && sync_->is_connected();
            std::string peer = sync_ ? sync_->peer_label() : "";
            std::string fullP = agent_kit::build_full_agent_prompt(rp, sc, conn, peer, disc, port_);
            std::string mcpJ = agent_kit::build_mcp_json(rp);
            std::string sshP = agent_kit::build_ssh_setup_prompt(rp, sc, conn, peer, disc, port_);
            std::ostringstream oss;
            oss << "{\"ok\":true"
                << ",\"full_prompt\":\"" << sync_proto::json_escape(fullP) << "\""
                << ",\"mcp_json\":\"" << sync_proto::json_escape(mcpJ) << "\""
                << ",\"ssh_setup_prompt\":\"" << sync_proto::json_escape(sshP) << "\"}";
            std::string out = oss.str();
            send_http(c, "200 OK", "application/json; charset=utf-8", out.data(), out.size());
        } else if (first_line.rfind("GET /api/sync_agent.py", 0) == 0) {
            agent_kit::RuntimePaths rp = sync_
                ? agent_kit::resolve_paths(sync_->exe_dir(), sync_->ini_path())
                : agent_kit::RuntimePaths{};
            std::ifstream ifs(sync_proto::utf8_to_wide(rp.sync_agent_py), std::ios::binary);
            if (!rp.sync_agent_py.empty() && ifs.is_open()) {
                std::string data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                send_http(c, "200 OK", "text/x-python; charset=utf-8", data.data(), data.size());
            } else {
                const char* err = "{\"ok\":false,\"error\":\"omnikvm_sync_agent.py not found\"}";
                send_http(c, "404 Not Found", "application/json", err, std::strlen(err));
            }
        } else if (first_line.rfind("POST /api/type_text", 0) == 0) {
            int typed = 0;
            for (char ch : body) {
                if (ch == '\r') continue;
                uint8_t mod = 0, code = 0;
                if (ascii_to_hid(ch, mod, code)) {
                    uint8_t keys[6] = { code, 0, 0, 0, 0, 0 };
                    serial_->post_key_report(mod, keys);
                    Sleep(10);
                    serial_->post_key_release();
                    Sleep(10);
                    ++typed;
                }
            }
            char resp[64];
            std::snprintf(resp, sizeof(resp), "{\"ok\":true,\"typed\":%d}", typed);
            send_http(c, "200 OK", "application/json", resp, std::strlen(resp));
        } else if (first_line.rfind("POST /api/sync_push_file", 0) == 0) {
            while (!body.empty() && (body.back() == '\r' || body.back() == '\n')) body.pop_back();
            bool queued = false;
            if (sync_ && !body.empty()) {
                queued = sync_->queue_send_files({ sync_proto::utf8_to_wide(body) });
            }
            const char* resp = queued ? "{\"ok\":true,\"queued\":true}" : "{\"ok\":false,\"queued\":false}";
            send_http(c, queued ? "200 OK" : "400 Bad Request", "application/json", resp, std::strlen(resp));
        } else if (first_line.rfind("POST /api/sync_toggle", 0) == 0) {
            bool en = sync_ ? sync_->toggle_enabled() : false;
            char resp[64];
            std::snprintf(resp, sizeof(resp), "{\"ok\":true,\"sync_enabled\":%s}", en ? "true" : "false");
            send_http(c, "200 OK", "application/json", resp, std::strlen(resp));
        } else if (first_line.rfind("POST /api/cmd", 0) == 0) {
            std::string resp = serial_->send_sync(body);
            send_http(c, "200 OK", "application/json", resp.data(), resp.size());
        } else if (first_line.rfind("GET /api/screenshot.png", 0) == 0) {
            int max_w = 0;
            auto mw = first_line.find("max_width=");
            if (mw != std::string::npos) max_w = std::atoi(first_line.c_str() + mw + 10);
            auto png = video_->encode_latest_png(max_w);
            if (!png.empty()) {
                send_http(c, "200 OK", "image/png", png.data(), png.size());
            } else {
                const char* err = "{\"ok\":false,\"error\":\"no_frame\"}";
                send_http(c, "503 Service Unavailable", "application/json", err, std::strlen(err));
            }
        } else {
            const char* msg =
                "OmniKVM-One Rev 4.0 Native Client AI/MCP Bridge\n"
                "Endpoints: GET /api/status, GET /api/screenshot.png, POST /api/cmd, POST /api/type_text,\n"
                "           GET|POST /api/sync_config, GET /api/agent_kit, GET /api/sync_agent.py, POST /api/sync_push_file\n";
            send_http(c, "200 OK", "text/plain; charset=utf-8", msg, std::strlen(msg));
        }
        closesocket(c);
    }

    void serve_loop() {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return;

        listen_sock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_sock_ == INVALID_SOCKET) { WSACleanup(); return; }

        int opt = 1;
        setsockopt(listen_sock_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port_);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

        if (bind(listen_sock_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
            listen(listen_sock_, 8) == SOCKET_ERROR) {
            closesocket(listen_sock_);
            listen_sock_ = INVALID_SOCKET;
            WSACleanup();
            return;
        }

        while (running_.load()) {
            SOCKET client = accept(listen_sock_, nullptr, nullptr);
            if (client == INVALID_SOCKET) break;
            handle_client(client);
        }
        if (listen_sock_ != INVALID_SOCKET) {
            closesocket(listen_sock_);
            listen_sock_ = INVALID_SOCKET;
        }
        WSACleanup();
    }

    SerialHidEngine* serial_ = nullptr;
    NativeVideoRenderer* video_ = nullptr;
    AudioPassthrough* audio_ = nullptr;
    SyncBridge* sync_ = nullptr;
    uint16_t port_ = 8765;
    SOCKET listen_sock_ = INVALID_SOCKET;
    std::atomic<bool> running_{false};
    std::thread worker_;
};
