#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "sync_bridge.h"
#include "agent_kit.h"

// Native HiDPI Dark "AI Agent Onboarding Center" dialog:
// Lets ANY user on ANY PC copy a complete self-contained onboarding guide (capabilities +
// all 15 MCP tools + local HTTP bridge + safe SSH/sync deployment + prompt to await user request),
// or copy standalone MCP JSON / SSH setup shortcut, or open omnikvm_sync.ini.
class AgentKitDialog {
public:
    ~AgentKitDialog() { destroy(); }

    void init(HINSTANCE hInst, HWND owner, SyncBridge* sync, uint16_t bridgePort = 8765) {
        hInst_ = hInst;
        owner_ = owner;
        sync_ = sync;
        port_ = bridgePort;

        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst_;
        wc.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(101));
        wc.hIconSm = LoadIconW(hInst_, MAKEINTRESOURCEW(101));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(RGB(11, 17, 32));
        wc.lpszClassName = L"OmniKVM_AgentDialog";
        RegisterClassExW(&wc);
    }

    void show_or_focus() {
        if (!hwnd_) {
            create_window();
        }
        refresh_content(activeTab_);
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
    }

    void destroy() {
        if (hwnd_) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        if (titleFont_) { DeleteObject(titleFont_); titleFont_ = nullptr; }
        if (uiFont_) { DeleteObject(uiFont_); uiFont_ = nullptr; }
        if (monoFont_) { DeleteObject(monoFont_); monoFont_ = nullptr; }
        if (editBgBrush_) { DeleteObject(editBgBrush_); editBgBrush_ = nullptr; }
    }

    bool is_visible() const { return hwnd_ && IsWindowVisible(hwnd_); }

private:
    enum TabId { TAB_FULL = 0, TAB_MCP = 1, TAB_SSH = 2, BTN_OPEN_INI = 3 };

    struct ActionBtn {
        int id;
        const wchar_t* label;
        int minWidth;
        bool primary;
        RECT rc{};
    };

    int dp(int px) const { return static_cast<int>(std::lround(px * dpiScale_)); }

    void update_dpi() {
        UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : (owner_ ? GetDpiForWindow(owner_) : 96);
        if (dpi == 0) dpi = 96;
        dpiScale_ = static_cast<float>(dpi) / 96.0f;

        if (titleFont_) DeleteObject(titleFont_);
        if (uiFont_) DeleteObject(uiFont_);
        if (monoFont_) DeleteObject(monoFont_);
        titleFont_ = CreateFontW(-dp(15), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        uiFont_ = CreateFontW(-dp(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        monoFont_ = CreateFontW(-dp(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        if (editHwnd_) SendMessageW(editHwnd_, WM_SETFONT, reinterpret_cast<WPARAM>(monoFont_), TRUE);
    }

    static std::wstring to_crlf_wide(const std::string& utf8) {
        std::wstring ws = sync_proto::utf8_to_wide(utf8);
        std::wstring out;
        out.reserve(ws.size() + ws.size() / 16);
        for (size_t i = 0; i < ws.size(); ++i) {
            if (ws[i] == L'\n' && (i == 0 || ws[i - 1] != L'\r')) out.push_back(L'\r');
            out.push_back(ws[i]);
        }
        return out;
    }

    bool copy_to_local_clipboard_no_sync(const std::string& utf8) {
        if (utf8.empty()) return false;
        // Prevent pushing our local Agent prompt onto Target B's clipboard!
        if (sync_) sync_->record_applied_text_utf8(utf8);
        std::wstring ws = sync_proto::utf8_to_wide(utf8);
        bool opened = false;
        for (int i = 0; i < 6; ++i) {
            if (OpenClipboard(hwnd_)) { opened = true; break; }
            Sleep(15);
        }
        if (!opened) return false;
        EmptyClipboard();
        size_t bytes = (ws.size() + 1) * sizeof(wchar_t);
        HGLOBAL hm = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (!hm) { CloseClipboard(); return false; }
        void* p = GlobalLock(hm);
        if (!p) { GlobalFree(hm); CloseClipboard(); return false; }
        std::memcpy(p, ws.c_str(), bytes);
        GlobalUnlock(hm);
        bool ok = (SetClipboardData(CF_UNICODETEXT, hm) != nullptr);
        if (!ok) GlobalFree(hm);
        CloseClipboard();
        return ok;
    }

    void refresh_content(int tab) {
        activeTab_ = tab;
        SyncConfig sc = sync_ ? sync_->get_config() : SyncConfig{};
        SshDiscovery disc = SyncBridge::discover_ssh_env();
        agent_kit::RuntimePaths rp = sync_
            ? agent_kit::resolve_paths(sync_->exe_dir(), sync_->ini_path())
            : agent_kit::RuntimePaths{};
        bool conn = sync_ && sync_->is_connected();
        std::string peer = sync_ ? sync_->peer_label() : "";

        fullPrompt_ = agent_kit::build_full_agent_prompt(rp, sc, conn, peer, disc, port_);
        mcpJson_    = agent_kit::build_mcp_json(rp);
        sshPrompt_  = agent_kit::build_ssh_setup_prompt(rp, sc, conn, peer, disc, port_);

        std::wstring status = L"本地接口: 127.0.0.1:" + std::to_wstring(port_) + L"  |  协同: ";
        if (conn) {
            status += L"已连接 (" + sync_proto::utf8_to_wide(peer) + L")";
        } else if (sync_ && sync_->is_enabled()) {
            status += L"重连中 (" + sync_proto::utf8_to_wide(sc.mode == "tcp" ? sc.tcp_host : sc.ssh_target) + L")";
        } else {
            status += L"纯硬件模式";
        }
        status += L"  |  自动发现 " + std::to_wstring(disc.config_hosts.size()) +
                  L" 个 SSH 别名 / " + std::to_wstring(disc.known_lan_hosts.size()) +
                  L" 个局域网记录 / " + std::to_wstring(disc.pub_keys.size()) + L" 个公钥" +
                  (rp.mcp_server_py.empty() ? L"" : L"  |  MCP 15工具就绪");
        statusLine_ = status;

        const std::string& cur = (tab == TAB_MCP) ? mcpJson_ : ((tab == TAB_SSH) ? sshPrompt_ : fullPrompt_);
        if (editHwnd_) {
            std::wstring w = to_crlf_wide(cur);
            SetWindowTextW(editHwnd_, w.c_str());
        }
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void layout() {
        if (!hwnd_ || !editHwnd_) return;
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        int topH = dp(132);
        int pad = dp(14);
        SetWindowPos(editHwnd_, nullptr,
                     pad, topH,
                     std::max(100, static_cast<int>(rc.right - rc.left) - pad * 2),
                     std::max(100, static_cast<int>(rc.bottom - rc.top) - topH - pad),
                     SWP_NOZORDER);
    }

    void create_window() {
        editBgBrush_ = CreateSolidBrush(RGB(15, 23, 42));
        btns_ = {
            { TAB_FULL,     L"★ 一键复制全能接入提示词 (推荐)", 252, true  },
            { TAB_MCP,      L"仅复制 MCP 配置 JSON",            172, false },
            { TAB_SSH,      L"复制“部署双向同步/SSH”指令",       220, false },
            { BTN_OPEN_INI, L"打开同步配置 INI",                138, false },
        };

        RECT ownerRc{};
        if (owner_) GetWindowRect(owner_, &ownerRc);
        UINT dpi = owner_ ? GetDpiForWindow(owner_) : 96;
        if (dpi == 0) dpi = 96;
        dpiScale_ = static_cast<float>(dpi) / 96.0f;

        int w = dp(920);
        int h = dp(650);
        int x = owner_ ? (ownerRc.left + (ownerRc.right - ownerRc.left - w) / 2) : CW_USEDEFAULT;
        int y = owner_ ? (ownerRc.top + (ownerRc.bottom - ownerRc.top - h) / 2) : CW_USEDEFAULT;

        hwnd_ = CreateWindowExW(
            WS_EX_WINDOWEDGE,
            L"OmniKVM_AgentDialog",
            L"OmniKVM-One · AI Agent 接入中心 — 复制发给任意 Agent，直接说出你的需求即可",
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            x, y, w, h,
            owner_, nullptr, hInst_, this);

        update_dpi();
        editHwnd_ = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            dp(14), dp(132), w - dp(28), h - dp(146),
            hwnd_, nullptr, hInst_, nullptr);
        SendMessageW(editHwnd_, WM_SETFONT, reinterpret_cast<WPARAM>(monoFont_), TRUE);
        SendMessageW(editHwnd_, EM_SETLIMITTEXT, 262144, 0);
        layout();
    }

    void on_action(int id) {
        if (id == BTN_OPEN_INI) {
            if (sync_) ShellExecuteW(hwnd_, L"open", sync_->ini_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            bannerMsg_ = L"已用系统记事本打开 omnikvm_sync.ini（保存后点击主窗口【协同】关->开即可热生效）";
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        refresh_content(id);
        const std::string& cur = (id == TAB_MCP) ? mcpJson_ : ((id == TAB_SSH) ? sshPrompt_ : fullPrompt_);
        if (copy_to_local_clipboard_no_sync(cur)) {
            if (id == TAB_MCP) {
                bannerMsg_ = L"✅ 已复制本机自适应 MCP JSON！粘贴到 Cursor / Claude / Codex / T3 Code / Antigravity 的 mcpServers 即可。";
            } else if (id == TAB_SSH) {
                bannerMsg_ = L"✅ 已复制「部署双向同步/SSH」指令！直接粘贴发给你的 AI Agent（将优先复用本机已有 SSH）。";
            } else {
                bannerMsg_ = L"✅ 已复制全能接入提示词！直接粘贴发给任意 AI Agent，然后说出你想让它做的事即可（不会覆盖被控端剪贴板）。";
            }
        } else {
            bannerMsg_ = L"⚠ 写入剪贴板失败，请在下方预览框按 Ctrl+A / Ctrl+C 手动复制。";
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        AgentKitDialog* self = reinterpret_cast<AgentKitDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<AgentKitDialog*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return TRUE;
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

        switch (msg) {
            case WM_SIZE:
                self->layout();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_DPICHANGED: {
                self->update_dpi();
                auto* prc = reinterpret_cast<RECT*>(lp);
                if (prc) {
                    SetWindowPos(hwnd, nullptr, prc->left, prc->top,
                                 prc->right - prc->left, prc->bottom - prc->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                self->layout();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_KEYDOWN:
                if (wp == VK_ESCAPE) {
                    ShowWindow(hwnd, SW_HIDE);
                    return 0;
                }
                break;
            case WM_LBUTTONDOWN: {
                POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                for (const auto& b : self->btns_) {
                    if (PtInRect(&b.rc, pt)) {
                        self->on_action(b.id);
                        return 0;
                    }
                }
                return 0;
            }
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLOREDIT: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, RGB(226, 232, 240));
                SetBkColor(hdc, RGB(15, 23, 42));
                return reinterpret_cast<LRESULT>(self->editBgBrush_);
            }
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                RECT cr{};
                GetClientRect(hwnd, &cr);
                int topH = self->dp(132);
                RECT topRc{ 0, 0, cr.right, topH };
                HBRUSH bg = CreateSolidBrush(RGB(11, 17, 32));
                FillRect(hdc, &topRc, bg);
                DeleteObject(bg);

                SetBkMode(hdc, TRANSPARENT);

                // Header Intro Line: crystal-clear 3-step guide for any user
                SelectObject(hdc, self->titleFont_);
                SetTextColor(hdc, RGB(241, 245, 249));
                RECT hdRc{ self->dp(14), self->dp(10), cr.right - self->dp(14), self->dp(34) };
                DrawTextW(hdc,
                          L"如何接入：点下方蓝色按钮复制全能说明 → 粘贴发给任意 AI Agent → 直接说出你的需求（控电脑 / 配 MCP / 装 SSH 双向传文件）",
                          -1, &hdRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                SelectObject(hdc, self->uiFont_);
                int x = self->dp(14);
                int y = self->dp(40);
                int bh = self->dp(34);
                int gap = self->dp(8);
                int rad = self->dp(7);
                for (auto& b : self->btns_) {
                    int bw = self->dp(b.minWidth);
                    b.rc = { x, y, x + bw, y + bh };
                    x += bw + gap;

                    bool selected = (b.id == self->activeTab_);
                    COLORREF fill = b.primary
                        ? (selected ? RGB(37, 99, 235) : RGB(29, 78, 216))
                        : (selected ? RGB(22, 101, 52) : RGB(30, 41, 59));
                    COLORREF border = b.primary
                        ? RGB(96, 165, 250)
                        : (selected ? RGB(34, 197, 94) : RGB(51, 65, 85));

                    HBRUSH br = CreateSolidBrush(fill);
                    HPEN pen = CreatePen(PS_SOLID, 1, border);
                    HGDIOBJ ob = SelectObject(hdc, br);
                    HGDIOBJ op = SelectObject(hdc, pen);
                    RoundRect(hdc, b.rc.left, b.rc.top, b.rc.right, b.rc.bottom, rad, rad);
                    SelectObject(hdc, ob);
                    SelectObject(hdc, op);
                    DeleteObject(br);
                    DeleteObject(pen);

                    SetTextColor(hdc, RGB(248, 250, 252));
                    RECT tr = b.rc;
                    DrawTextW(hdc, b.label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }

                // Line 1: auto-detected hardware / SSH / MCP status
                RECT stRc{ self->dp(14), self->dp(80), cr.right - self->dp(14), self->dp(102) };
                SetTextColor(hdc, RGB(148, 163, 184));
                DrawTextW(hdc, self->statusLine_.c_str(), -1, &stRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                // Line 2: feedback / guidance banner
                RECT bnRc{ self->dp(14), self->dp(103), cr.right - self->dp(14), self->dp(126) };
                const std::wstring& bn = self->bannerMsg_.empty()
                    ? L"已包含：本软件全部硬件/软件功能、15 个 MCP 工具 + 自适应 JSON、本地 HTTP API、安全规范与待命指令（复制不会影响被控端剪贴板）。"
                    : self->bannerMsg_;
                SetTextColor(hdc, self->bannerMsg_.empty() ? RGB(96, 165, 250) : RGB(74, 222, 128));
                DrawTextW(hdc, bn.c_str(), -1, &bnRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_CLOSE:
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HINSTANCE hInst_ = nullptr;
    HWND owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND editHwnd_ = nullptr;
    SyncBridge* sync_ = nullptr;
    uint16_t port_ = 8765;

    float dpiScale_ = 1.0f;
    HFONT titleFont_ = nullptr;
    HFONT uiFont_ = nullptr;
    HFONT monoFont_ = nullptr;
    HBRUSH editBgBrush_ = nullptr;

    int activeTab_ = TAB_FULL;
    std::vector<ActionBtn> btns_;
    std::string fullPrompt_;
    std::string mcpJson_;
    std::string sshPrompt_;
    std::wstring statusLine_;
    std::wstring bannerMsg_;
};
