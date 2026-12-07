// OmniKVM-One Rev 4.0 — Pure Native Win32 Ultra-Low-Latency KVM Client
//   Video : Windows Media Foundation (MFVideoFormat_YUY2 1920x1080@60, MF_LOW_LATENCY)
//           -> Direct3D 11 GPU HLSL BT.709 Shader -> DXGI FLIP_DISCARD + ALLOW_TEARING
//   Input : Direct Win32 COMx Serial (0.5-1.9ms RTT) + WH_KEYBOARD_LL Hardware ScanCode Hook
//   Audio : Low-latency WASAPI loopback (MS2130 -> Default Speakers)
//   UI    : Dark Native Win32 Toolbar + Floating WS_EX_NOACTIVATE Virtual Keyboard
//   AI    : Built-in 127.0.0.1:8765 MCP Bridge (/api/status, /api/cmd, /api/screenshot.png)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <timeapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "hid_keymap.h"
#include "serial_hid.h"
#include "video_d3d11.h"
#include "audio_wasapi.h"
#include "vkbd_window.h"
#include "sync_bridge.h"
#include "agent_dialog.h"
#include "mcp_bridge.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winmm.lib")

static int g_toolbarHeight = 44;
static float g_dpiScale = 1.0f;
static constexpr UINT_PTR kTimerHud = 101;

static inline int dp(int px) {
    return static_cast<int>(std::lround(px * g_dpiScale));
}

struct ToolBtn {
    int id;
    const wchar_t* label;
    int width;
    bool danger;
    RECT rc{};
};

enum BtnId {
    BTN_FULLSCREEN = 1,
    BTN_RES,
    BTN_VKBD,
    BTN_CURSOR,
    BTN_AUDIO,
    BTN_SYNC,
    BTN_AGENT,
    BTN_PASTE,
    BTN_SHOT,
    BTN_F2,
    BTN_DEL,
    BTN_F12,
    BTN_CAD,
    BTN_TTY1,
    BTN_TTY3,
    BTN_RESET_HID,
    BTN_ATX_PWR,
    BTN_ATX_RST,
    BTN_ATX_FORCE,
};

// Global single-instance application state
static HINSTANCE            g_hInst = nullptr;
static HWND                 g_mainHwnd = nullptr;
static HWND                 g_toolbarHwnd = nullptr;
static HWND                 g_videoHwnd = nullptr;
static HHOOK                g_kbHook = nullptr;
static HFONT                g_uiFont = nullptr;

static SerialHidEngine      g_serial;
static NativeVideoRenderer  g_video;
static AudioPassthrough     g_audio;
static VirtualKeyboardWindow g_vkbd;
static SyncBridge           g_sync;
static AgentKitDialog       g_agentDlg;
static LocalMcpBridge       g_mcp;

static bool                 g_fullscreen = false;
static WINDOWPLACEMENT      g_savedPlacement{ sizeof(WINDOWPLACEMENT) };
static DWORD                g_savedStyle = 0;
static bool                 g_hideCursor = true;  // Default ON: single Target B cursor inside video!
static bool                 g_res2k = false;      // false = 1K (1920x1080@60), true = 2K (2560x1440@50)
static bool                 g_kbdCapture = true;
static uint8_t              g_activeMod = 0;
static uint8_t              g_activeKeys[6] = { 0 };
static uint8_t              g_mouseButtons = 0;
static uint16_t             g_lastHidX = 16384;
static uint16_t             g_lastHidY = 16384;
static std::wstring         g_toastMsg;
static std::chrono::steady_clock::time_point g_toastUntil;

static std::vector<ToolBtn> g_btns = {
    { BTN_FULLSCREEN, L"全屏F11",      62, false },
    { BTN_RES,        L"1K 60",        54, false },
    { BTN_VKBD,       L"虚拟键盘",     68, false },
    { BTN_CURSOR,     L"单指针",       56, false },
    { BTN_AUDIO,      L"声音:开",      62, false },
    { BTN_SYNC,       L"协同:连",      64, false },
    { BTN_AGENT,      L"AI接入",       60, false },
    { BTN_PASTE,      L"硬件键入",     68, false },
    { BTN_SHOT,       L"截图",         44, false },
    { BTN_F2,         L"F2",           32, false },
    { BTN_DEL,        L"DEL",          38, false },
    { BTN_F12,        L"F12",          38, false },
    { BTN_CAD,        L"Ctrl+Alt+Del", 92, false },
    { BTN_TTY1,       L"桌面TTY1",     68, false },
    { BTN_TTY3,       L"终端TTY3",     68, false },
    { BTN_RESET_HID,  L"清卡键",       54, false },
    { BTN_ATX_PWR,    L"ATX开关",      64, false },
    { BTN_ATX_RST,    L"重启",         44, false },
    { BTN_ATX_FORCE,  L"5s强断",       56, true  },
};

static void update_dpi_metrics(HWND hwnd) {
    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi == 0) dpi = 96;
    g_dpiScale = static_cast<float>(dpi) / 96.0f;
    g_toolbarHeight = dp(44);
    if (g_uiFont) DeleteObject(g_uiFont);
    g_uiFont = CreateFontW(-dp(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
}

static void show_toast(const std::wstring& msg, int ms = 2500) {
    g_toastMsg = msg;
    g_toastUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    if (g_toolbarHwnd) InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
}

static void release_all_hid() {
    bool changed = (g_activeMod != 0);
    for (int i = 0; i < 6; ++i) {
        if (g_activeKeys[i] != 0) changed = true;
        g_activeKeys[i] = 0;
    }
    g_activeMod = 0;
    if (changed) g_serial.post_key_release();
    if (g_mouseButtons != 0) {
        g_mouseButtons = 0;
        g_serial.post_mouse_event(g_lastHidX, g_lastHidY, 0, 0);
    }
}

static void send_combo_async(uint8_t mod, uint8_t key, int hold_ms = 60) {
    std::thread([mod, key, hold_ms]() {
        uint8_t keys[6] = { key, 0, 0, 0, 0, 0 };
        g_serial.post_key_report(mod, keys);
        Sleep(hold_ms);
        g_serial.post_key_release();
    }).detach();
}

static void paste_clipboard_to_target() {
    if (!OpenClipboard(g_mainHwnd)) return;
    HANDLE hData = GetClipboardData(CF_TEXT);
    std::string text;
    if (hData) {
        const char* psz = static_cast<const char*>(GlobalLock(hData));
        if (psz) {
            text = psz;
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();

    if (text.empty()) {
        show_toast(L"剪贴板为空或非 ASCII 文本");
        return;
    }
    show_toast(L"硬件模拟键入 " + std::to_wstring(text.size()) + L" 字符...");
    std::thread([text]() {
        for (char c : text) {
            if (c == '\r') continue;
            uint8_t mod = 0, code = 0;
            if (ascii_to_hid(c, mod, code)) {
                uint8_t keys[6] = { code, 0, 0, 0, 0, 0 };
                g_serial.post_key_report(mod, keys);
                Sleep(10);
                g_serial.post_key_release();
                Sleep(10);
            }
        }
    }).detach();
}

static bool open_clipboard_retry(HWND hwnd) {
    for (int i = 0; i < 5; ++i) {
        if (OpenClipboard(hwnd)) return true;
        Sleep(15);
    }
    return false;
}

static std::string read_local_clipboard_utf8(HWND hwnd) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_HDROP)) return {};
    if (!open_clipboard_retry(hwnd)) return {};
    std::wstring ws;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
        if (p) {
            ws = p;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    if (ws.empty()) return {};
    return sync_proto::wide_to_utf8(ws);
}

static bool write_local_clipboard_text(HWND hwnd, const std::wstring& ws) {
    if (!open_clipboard_retry(hwnd)) return false;
    EmptyClipboard();
    size_t bytes = (ws.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        CloseClipboard();
        return false;
    }
    void* ptr = GlobalLock(hMem);
    if (!ptr) {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    std::memcpy(ptr, ws.c_str(), bytes);
    GlobalUnlock(hMem);
    bool ok = (SetClipboardData(CF_UNICODETEXT, hMem) != nullptr);
    if (!ok) GlobalFree(hMem);
    CloseClipboard();
    return ok;
}

static bool write_local_clipboard_files(HWND hwnd, const std::vector<std::wstring>& files) {
    if (files.empty()) return false;
    size_t wcharCount = 1; // trailing double-null
    for (const auto& f : files) wcharCount += f.size() + 1;
    size_t totalBytes = sizeof(DROPFILES) + wcharCount * sizeof(wchar_t);
    if (!open_clipboard_retry(hwnd)) return false;
    EmptyClipboard();
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, totalBytes);
    if (!hMem) {
        CloseClipboard();
        return false;
    }
    auto* df = static_cast<DROPFILES*>(GlobalLock(hMem));
    if (!df) {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<uint8_t*>(df) + sizeof(DROPFILES));
    for (const auto& f : files) {
        std::memcpy(dst, f.c_str(), (f.size() + 1) * sizeof(wchar_t));
        dst += f.size() + 1;
    }
    *dst = L'\0';
    GlobalUnlock(hMem);
    bool ok = (SetClipboardData(CF_HDROP, hMem) != nullptr);
    if (!ok) GlobalFree(hMem);
    CloseClipboard();
    return ok;
}

static void handle_drop_files(HDROP hDrop) {
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::vector<std::wstring> paths;
    paths.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        if (len == 0) continue;
        std::wstring p(len, L'\0');
        DragQueryFileW(hDrop, i, &p[0], len + 1);
        paths.push_back(std::move(p));
    }
    DragFinish(hDrop);
    if (!paths.empty()) {
        g_sync.queue_send_files(paths);
    }
}

static void drain_sync_events(HWND hwnd) {
    SyncUiEvent ev;
    while (g_sync.pop_ui_event(ev)) {
        switch (ev.kind) {
            case SyncUiEvent::Kind::Toast:
                show_toast(ev.text, ev.toast_ms);
                break;
            case SyncUiEvent::Kind::ApplyText:
                if (write_local_clipboard_text(hwnd, ev.text)) {
                    show_toast(L"已同步被控端文字", 1600);
                }
                break;
            case SyncUiEvent::Kind::ApplyFiles:
                if (write_local_clipboard_files(hwnd, ev.files)) {
                    show_toast(ev.text, ev.toast_ms);
                }
                break;
            case SyncUiEvent::Kind::StateChanged:
                if (g_toolbarHwnd) InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
                break;
        }
    }
}

static void save_screenshot_png() {
    std::thread([]() {
        auto png = g_video.encode_latest_png(0);
        if (png.empty()) {
            show_toast(L"暂无视频帧可截");
            return;
        }
        CreateDirectoryW(L"screenshots", nullptr);
        std::time_t t = std::time(nullptr);
        std::tm tm{};
        localtime_s(&tm, &t);
        wchar_t path[256];
        std::swprintf(path, 256, L"screenshots\\omnikvm_%04d%02d%02d_%02d%02d%02d.png",
                      tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                      tm.tm_hour, tm.tm_min, tm.tm_sec);
        std::ofstream ofs(path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
        ofs.close();
        show_toast(std::wstring(L"已保存 ") + path);
    }).detach();
}

static void layout_children() {
    if (!g_mainHwnd) return;
    RECT rc{};
    GetClientRect(g_mainHwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (g_fullscreen) {
        if (g_toolbarHwnd) ShowWindow(g_toolbarHwnd, SW_HIDE);
        if (g_videoHwnd) {
            SetWindowPos(g_videoHwnd, nullptr, 0, 0, w, h, SWP_NOZORDER);
            g_video.on_resize(w, h);
        }
    } else {
        if (g_toolbarHwnd) {
            ShowWindow(g_toolbarHwnd, SW_SHOW);
            SetWindowPos(g_toolbarHwnd, nullptr, 0, 0, w, g_toolbarHeight, SWP_NOZORDER);
        }
        if (g_videoHwnd) {
            int vh = std::max(16, h - g_toolbarHeight);
            SetWindowPos(g_videoHwnd, nullptr, 0, g_toolbarHeight, w, vh, SWP_NOZORDER);
            g_video.on_resize(w, vh);
        }
    }
}

static void toggle_fullscreen() {
    if (!g_fullscreen) {
        g_savedStyle = static_cast<DWORD>(GetWindowLongPtrW(g_mainHwnd, GWL_STYLE));
        GetWindowPlacement(g_mainHwnd, &g_savedPlacement);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(MonitorFromWindow(g_mainHwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetWindowLongPtrW(g_mainHwnd, GWL_STYLE, g_savedStyle & ~(WS_OVERLAPPEDWINDOW));
        SetWindowPos(g_mainHwnd, HWND_TOP,
                     mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_fullscreen = true;
    } else {
        SetWindowLongPtrW(g_mainHwnd, GWL_STYLE, g_savedStyle);
        SetWindowPlacement(g_mainHwnd, &g_savedPlacement);
        SetWindowPos(g_mainHwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_fullscreen = false;
    }
    layout_children();
}

// Low-level Windows keyboard hook: captures Win, Alt+Tab, Ctrl+Esc, PrintScreen even in windowed mode!
static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_kbdCapture && GetForegroundWindow() == g_mainHwnd) {
        auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        const bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        const bool ext = (kb->flags & LLKHF_EXTENDED) != 0;

        // Local host hotkey: F11 (with no modifiers) toggles Fullscreen
        if (kb->vkCode == VK_F11 && g_activeMod == 0) {
            if (!isUp) PostMessageW(g_mainHwnd, WM_APP + 1, BTN_FULLSCREEN, 0);
            return 1;
        }

        // Emergency release chord: Right Ctrl + Right Alt releases local focus / toggles capture
        uint8_t modBit = scancode_to_hid_mod(kb->scanCode, ext);
        if (modBit != 0) {
            uint8_t prev = g_activeMod;
            if (isUp) g_activeMod &= static_cast<uint8_t>(~modBit);
            else g_activeMod |= modBit;

            if (!isUp && (g_activeMod & 0x50) == 0x50) { // RCtrl + RAlt
                release_all_hid();
                g_kbdCapture = false;
                show_toast(L"已暂停键盘接管（点击画面恢复）", 3000);
                return 1;
            }
            if (g_activeMod != prev) {
                g_serial.post_key_report(g_activeMod, g_activeKeys);
            }
            return 1;
        }

        uint8_t hid = scancode_to_hid_key(kb->scanCode, ext);
        if (hid != 0) {
            bool changed = false;
            if (isUp) {
                for (int i = 0; i < 6; ++i) {
                    if (g_activeKeys[i] == hid) {
                        for (int j = i; j < 5; ++j) g_activeKeys[j] = g_activeKeys[j + 1];
                        g_activeKeys[5] = 0;
                        changed = true;
                        break;
                    }
                }
            } else {
                bool exists = false;
                for (int i = 0; i < 6; ++i) {
                    if (g_activeKeys[i] == hid) { exists = true; break; }
                }
                if (!exists) {
                    for (int i = 0; i < 6; ++i) {
                        if (g_activeKeys[i] == 0) {
                            g_activeKeys[i] = hid;
                            changed = true;
                            break;
                        }
                    }
                }
            }
            if (changed) {
                g_serial.post_key_report(g_activeMod, g_activeKeys);
            }
            return 1; // Swallow locally so Win / Alt+Tab / IME never trigger on Host A!
        }
    }
    return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
}

static void handle_toolbar_command(int id) {
    switch (id) {
        case BTN_FULLSCREEN: toggle_fullscreen(); break;
        case BTN_RES: {
            g_res2k = !g_res2k;
            const uint32_t tw = g_res2k ? 2560 : 1920;
            const uint32_t th = g_res2k ? 1440 : 1080;
            show_toast(g_res2k ? L"正在切换 2K (2560x1440@50)..." : L"正在切换 1K (1920x1080@60)...", 2000);
            InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
            std::thread([tw, th]() {
                bool ok = g_video.switch_resolution(tw, th);
                if (ok) {
                    wchar_t buf[96];
                    std::swprintf(buf, 96, L"已切换 %ux%u YUY2 无损", g_video.video_width(), g_video.video_height());
                    show_toast(buf, 2400);
                } else {
                    g_res2k = (g_video.video_width() >= 2500);
                    show_toast(L"分辨率切换失败（请确认 USB 3.0 已连接）", 3000);
                }
                if (g_toolbarHwnd) InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
            }).detach();
            break;
        }
        case BTN_VKBD:       g_vkbd.toggle(); break;
        case BTN_CURSOR:
            g_hideCursor = !g_hideCursor;
            show_toast(g_hideCursor ? L"单指针模式：画面内仅显示被控端鼠标" : L"双指针模式：同时显示本机与被控端鼠标");
            InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
            break;
        case BTN_AUDIO:
            g_audio.set_muted(!g_audio.is_muted());
            InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
            break;
        case BTN_SYNC:
            g_sync.toggle_enabled();
            InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
            break;
        case BTN_AGENT:
            release_all_hid();
            g_agentDlg.show_or_focus();
            break;
        case BTN_PASTE:      paste_clipboard_to_target(); break;
        case BTN_SHOT:       save_screenshot_png(); break;
        case BTN_F2:         send_combo_async(0x00, 0x3B, 50); break;
        case BTN_DEL:        send_combo_async(0x00, 0x4C, 50); break;
        case BTN_F12:        send_combo_async(0x00, 0x45, 50); break;
        case BTN_CAD:        send_combo_async(0x05, 0x4C, 80); break;
        case BTN_TTY1:       send_combo_async(0x05, 0x3A, 120); show_toast(L"已发送 Ctrl+Alt+F1 (图形桌面)"); break;
        case BTN_TTY3:       send_combo_async(0x05, 0x3C, 120); show_toast(L"已发送 Ctrl+Alt+F3 (命令行终端)"); break;
        case BTN_RESET_HID:  release_all_hid(); g_serial.post_hid_reset(); show_toast(L"已释放全部卡键"); break;
        case BTN_ATX_PWR:    g_serial.post_atx("power"); show_toast(L"已发送 ATX 电源短按 (300ms)"); break;
        case BTN_ATX_RST:    g_serial.post_atx("reset"); show_toast(L"已发送 ATX 复位短按 (300ms)"); break;
        case BTN_ATX_FORCE:
            if (MessageBoxW(g_mainHwnd, L"确定要长按 ATX 电源键 5 秒强制断电被控端吗？",
                            L"OmniKVM 强断确认", MB_YESNO | MB_ICONWARNING) == IDYES) {
                g_serial.post_atx("force_off");
                show_toast(L"已发送 ATX 5秒强断");
            }
            break;
    }
}

static LRESULT CALLBACK ToolbarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_LBUTTONDOWN: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (const auto& b : g_btns) {
                if (PtInRect(&b.rc, pt)) {
                    handle_toolbar_command(b.id);
                    if (b.id != BTN_AGENT) SetFocus(g_mainHwnd);
                    return 0;
                }
            }
            return 0;
        }
        case WM_RBUTTONDOWN: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (const auto& b : g_btns) {
                if (b.id == BTN_SYNC && PtInRect(&b.rc, pt)) {
                    ShellExecuteW(g_mainHwnd, L"open", g_sync.ini_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    show_toast(L"已打开 omnikvm_sync.ini（修改保存后点击【协同】关->开生效）", 3600);
                    return 0;
                }
            }
            return 0;
        }
        case WM_DROPFILES:
            handle_drop_files(reinterpret_cast<HDROP>(wp));
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr{};
            GetClientRect(hwnd, &cr);
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, cr.right, cr.bottom);
            HGDIOBJ obmp = SelectObject(mem, bmp);

            HBRUSH bg = CreateSolidBrush(RGB(17, 24, 39));
            FillRect(mem, &cr, bg);
            DeleteObject(bg);

            HPEN sep = CreatePen(PS_SOLID, 1, RGB(36, 48, 68));
            HGDIOBJ open = SelectObject(mem, sep);
            MoveToEx(mem, 0, cr.bottom - 1, nullptr);
            LineTo(mem, cr.right, cr.bottom - 1);
            SelectObject(mem, open);
            DeleteObject(sep);

            SetBkMode(mem, TRANSPARENT);
            SelectObject(mem, g_uiFont);

            int x = dp(8);
            int btnPadY = dp(6);
            int btnGap = dp(5);
            int radius = dp(6);
            for (auto& b : g_btns) {
                int bw = dp(b.width);
                b.rc = { x, btnPadY, x + bw, g_toolbarHeight - btnPadY };
                x += bw + btnGap;

                bool active = (b.id == BTN_RES && g_res2k) ||
                              (b.id == BTN_VKBD && g_vkbd.is_visible()) ||
                              (b.id == BTN_CURSOR && g_hideCursor) ||
                              (b.id == BTN_AUDIO && g_audio.is_active() && !g_audio.is_muted()) ||
                              (b.id == BTN_SYNC && g_sync.is_connected());
                bool warn = (b.id == BTN_SYNC && g_sync.is_enabled() && !g_sync.is_connected());
                bool accent = (b.id == BTN_AGENT);
                COLORREF fill = b.danger ? RGB(69, 10, 10)
                              : (accent ? (g_agentDlg.is_visible() ? RGB(37, 99, 235) : RGB(29, 78, 216))
                              : (active ? RGB(22, 101, 52)
                              : (warn ? RGB(113, 63, 18) : RGB(30, 41, 59))));
                COLORREF border = b.danger ? RGB(153, 27, 27)
                                : (accent ? RGB(96, 165, 250)
                                : (active ? RGB(34, 197, 94)
                                : (warn ? RGB(234, 179, 8) : RGB(51, 65, 85))));
                COLORREF fg = b.danger ? RGB(252, 165, 165) : RGB(241, 245, 249);

                HBRUSH br = CreateSolidBrush(fill);
                HPEN pen = CreatePen(PS_SOLID, 1, border);
                HGDIOBJ ob = SelectObject(mem, br);
                HGDIOBJ op = SelectObject(mem, pen);
                RoundRect(mem, b.rc.left, b.rc.top, b.rc.right, b.rc.bottom, radius, radius);
                SelectObject(mem, ob);
                SelectObject(mem, op);
                DeleteObject(br);
                DeleteObject(pen);

                const wchar_t* lbl = b.label;
                if (b.id == BTN_RES) lbl = g_res2k ? L"2K 50" : L"1K 60";
                if (b.id == BTN_AUDIO) {
                    if (!g_audio.is_active()) lbl = L"声音:无";
                    else lbl = g_audio.is_muted() ? L"声音:关" : L"声音:开";
                }
                if (b.id == BTN_SYNC) {
                    if (!g_sync.is_enabled()) lbl = L"协同:关";
                    else lbl = g_sync.is_connected() ? L"协同:连" : L"协同:等";
                }
                if (b.id == BTN_CURSOR) lbl = g_hideCursor ? L"单指针" : L"双指针";
                SetTextColor(mem, fg);
                RECT tr = b.rc;
                DrawTextW(mem, lbl, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            // Right-aligned live hardware telemetry
            wchar_t hud[256];
            if (!g_toastMsg.empty() && std::chrono::steady_clock::now() < g_toastUntil) {
                std::swprintf(hud, 256, L"%s", g_toastMsg.c_str());
                SetTextColor(mem, RGB(250, 204, 21));
            } else {
                std::string port = g_serial.port_name();
                std::wstring wport(port.begin(), port.end());
                std::swprintf(hud, 256,
                              L"%ux%u %.0ffps | GPU %.1fms | HID %.1fms | %s",
                              g_video.video_width(), g_video.video_height(),
                              g_video.fps(), g_video.gpu_ms(), g_serial.last_rtt_ms(),
                              wport.empty() ? L"串口未连" : wport.c_str());
                SetTextColor(mem, g_serial.hid_ready() ? RGB(74, 222, 128) : RGB(250, 204, 21));
            }
            RECT hudRc{ x + dp(8), dp(4), cr.right - dp(10), g_toolbarHeight - dp(4) };
            if (hudRc.right > hudRc.left + 40) {
                DrawTextW(mem, hud, -1, &hudRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }

            BitBlt(hdc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, obmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static bool client_pt_to_hid(int x, int y, uint16_t& hx, uint16_t& hy) {
    VideoViewportRect vr = g_video.get_viewport_rect();
    if (vr.width <= 0 || vr.height <= 0) return false;
    double nx = std::clamp(double(x - vr.left) / vr.width, 0.0, 1.0);
    double ny = std::clamp(double(y - vr.top) / vr.height, 0.0, 1.0);
    hx = static_cast<uint16_t>(std::lround(nx * 32767.0));
    hy = static_cast<uint16_t>(std::lround(ny * 32767.0));
    g_lastHidX = hx;
    g_lastHidY = hy;
    return true;
}

static uint8_t wparam_to_hid_buttons(WPARAM wp) {
    uint8_t b = 0;
    if (wp & MK_LBUTTON) b |= 0x01;
    if (wp & MK_RBUTTON) b |= 0x02;
    if (wp & MK_MBUTTON) b |= 0x04;
    return b;
}

static LRESULT CALLBACK VideoWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                bool hideNow = false;
                if (g_hideCursor && g_video.is_streaming()) {
                    POINT pt{};
                    GetCursorPos(&pt);
                    ScreenToClient(hwnd, &pt);
                    VideoViewportRect vr = g_video.get_viewport_rect();
                    RECT vrc{ vr.left, vr.top, vr.left + vr.width, vr.top + vr.height };
                    if (PtInRect(&vrc, pt)) hideNow = true;
                }
                SetCursor(hideNow ? nullptr : LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE: {
            uint16_t hx = 0, hy = 0;
            if (client_pt_to_hid(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), hx, hy)) {
                uint8_t nb = wparam_to_hid_buttons(wp);
                if (nb != g_mouseButtons) {
                    g_mouseButtons = nb;
                    g_serial.post_mouse_event(hx, hy, nb, 0);
                } else {
                    g_serial.post_mouse_move(hx, hy, nb);
                }
            }
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: {
            SetFocus(g_mainHwnd);
            g_kbdCapture = true;
            SetCapture(hwnd);
            uint16_t hx = 0, hy = 0;
            if (client_pt_to_hid(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), hx, hy)) {
                g_mouseButtons = wparam_to_hid_buttons(wp);
                g_serial.post_mouse_event(hx, hy, g_mouseButtons, 0);
            }
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            uint16_t hx = 0, hy = 0;
            if (client_pt_to_hid(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), hx, hy)) {
                g_mouseButtons = wparam_to_hid_buttons(wp);
                g_serial.post_mouse_event(hx, hy, g_mouseButtons, 0);
            }
            if (g_mouseButtons == 0 && GetCapture() == hwnd) ReleaseCapture();
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &pt);
            uint16_t hx = 0, hy = 0;
            if (client_pt_to_hid(pt.x, pt.y, hx, hy)) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                int8_t ticks = static_cast<int8_t>(delta > 0 ? 3 : -3);
                g_serial.post_mouse_event(hx, hy, g_mouseButtons, ticks);
            }
            return 0;
        }
        case WM_DROPFILES:
            handle_drop_files(reinterpret_cast<HDROP>(wp));
            return 0;
        case WM_PAINT: {
            ValidateRect(hwnd, nullptr);
            g_video.repaint();
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE:
            layout_children();
            return 0;
        case WM_DPICHANGED: {
            update_dpi_metrics(hwnd);
            auto* prc = reinterpret_cast<RECT*>(lp);
            if (prc) {
                SetWindowPos(hwnd, nullptr, prc->left, prc->top,
                             prc->right - prc->left, prc->bottom - prc->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            layout_children();
            if (g_toolbarHwnd) InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                release_all_hid();
            } else {
                g_kbdCapture = true;
            }
            if (g_toolbarHwnd) InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 1:
            handle_toolbar_command(static_cast<int>(wp));
            return 0;
        case WM_APP_SYNC_EVENT:
            drain_sync_events(hwnd);
            return 0;
        case WM_CLIPBOARDUPDATE: {
            if (g_sync.is_connected()) {
                std::string utf8 = read_local_clipboard_utf8(hwnd);
                if (!utf8.empty()) g_sync.on_local_text_utf8(utf8);
            }
            return 0;
        }
        case WM_DROPFILES:
            handle_drop_files(reinterpret_cast<HDROP>(wp));
            return 0;
        case WM_TIMER:
            if (wp == kTimerHud) {
                g_vkbd.set_caps_led((g_serial.kb_leds() & 0x02) != 0);
                if (g_toolbarHwnd && IsWindowVisible(g_toolbarHwnd)) {
                    InvalidateRect(g_toolbarHwnd, nullptr, FALSE);
                }
                wchar_t title[256];
                std::string port = g_serial.port_name();
                std::wstring wport(port.begin(), port.end());
                std::wstring syncBadge;
                if (!g_sync.is_enabled()) {
                    syncBadge = L"纯硬件";
                } else if (g_sync.is_connected()) {
                    std::wstring peer = sync_proto::utf8_to_wide(g_sync.peer_label());
                    syncBadge = peer.empty() ? L"协同已连" : (L"协同:" + peer);
                } else {
                    syncBadge = L"协同连接中";
                }
                std::swprintf(title, 256,
                              L"OmniKVM-One Rev 4.0 Native — %ux%u %.0ffps YUY2 | GPU %.1fms | HID %.1fms | %s | %s",
                              g_video.video_width(), g_video.video_height(),
                              g_video.fps(), g_video.gpu_ms(), g_serial.last_rtt_ms(),
                              wport.empty() ? L"Searching COM..." : wport.c_str(),
                              syncBadge.c_str());
                SetWindowTextW(hwnd, title);
            }
            return 0;
        case WM_DESTROY:
            RemoveClipboardFormatListener(hwnd);
            KillTimer(hwnd, kTimerHud);
            release_all_hid();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    timeBeginPeriod(1); // 1ms Windows multimedia timer resolution for ultra-low jitter!
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW wcMain{ sizeof(wcMain) };
    wcMain.lpfnWndProc = MainWndProc;
    wcMain.hInstance = hInst;
    wcMain.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wcMain.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wcMain.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcMain.hbrBackground = CreateSolidBrush(RGB(5, 8, 16));
    wcMain.lpszClassName = L"OmniKVM_Main";
    RegisterClassExW(&wcMain);

    WNDCLASSEXW wcBar{ sizeof(wcBar) };
    wcBar.lpfnWndProc = ToolbarWndProc;
    wcBar.hInstance = hInst;
    wcBar.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wcBar.lpszClassName = L"OmniKVM_Toolbar";
    RegisterClassExW(&wcBar);

    WNDCLASSEXW wcVid{ sizeof(wcVid) };
    wcVid.lpfnWndProc = VideoWndProc;
    wcVid.hInstance = hInst;
    wcVid.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcVid.lpszClassName = L"OmniKVM_Video";
    RegisterClassExW(&wcVid);

    // Size initial window to clean 16:9 video area + DPI-scaled toolbar with zero black bars
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    int waW = workArea.right - workArea.left;
    int waH = workArea.bottom - workArea.top;
    int vidW = std::min(static_cast<int>(waW * 0.80), 1920);
    int vidH = static_cast<int>(std::lround(vidW * 9.0 / 16.0));
    if (vidH > static_cast<int>(waH * 0.80)) {
        vidH = static_cast<int>(waH * 0.80);
        vidW = static_cast<int>(std::lround(vidH * 16.0 / 9.0));
    }

    g_mainHwnd = CreateWindowExW(
        0, L"OmniKVM_Main", L"OmniKVM-One Rev 4.0 Native (D3D11 + YUY2 60fps)",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, vidW, vidH + 60,
        nullptr, nullptr, hInst, nullptr);

    update_dpi_metrics(g_mainHwnd);

    // Adjust outer frame so inner client area matches exact 16:9 video + toolbar height
    RECT adj{ 0, 0, vidW, vidH + g_toolbarHeight };
    AdjustWindowRectExForDpi(&adj, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, FALSE, 0, GetDpiForWindow(g_mainHwnd));
    int outerW = std::min(waW - 16, static_cast<int>(adj.right - adj.left));
    int outerH = std::min(waH - 16, static_cast<int>(adj.bottom - adj.top));
    SetWindowPos(g_mainHwnd, nullptr,
                 workArea.left + (waW - outerW) / 2,
                 workArea.top + (waH - outerH) / 2,
                 outerW, outerH, SWP_NOZORDER);

    g_toolbarHwnd = CreateWindowExW(
        0, L"OmniKVM_Toolbar", L"",
        WS_CHILD | WS_VISIBLE,
        0, 0, vidW, g_toolbarHeight,
        g_mainHwnd, nullptr, hInst, nullptr);

    g_videoHwnd = CreateWindowExW(
        0, L"OmniKVM_Video", L"",
        WS_CHILD | WS_VISIBLE,
        0, g_toolbarHeight, vidW, vidH,
        g_mainHwnd, nullptr, hInst, nullptr);

    // Enable drag-and-drop file transfer onto both main window and video surface (even across UIPI)
    DragAcceptFiles(g_mainHwnd, TRUE);
    DragAcceptFiles(g_videoHwnd, TRUE);
    ChangeWindowMessageFilterEx(g_mainHwnd, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_mainHwnd, 0x0049 /*WM_COPYGLOBALDATA*/, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_videoHwnd, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_videoHwnd, 0x0049 /*WM_COPYGLOBALDATA*/, MSGFLT_ALLOW, nullptr);

    // Seed current Windows clipboard hash before listening so old text doesn't overwrite Target B on startup
    {
        std::string initClip = read_local_clipboard_utf8(g_mainHwnd);
        if (!initClip.empty()) g_sync.record_applied_text_utf8(initClip);
    }
    AddClipboardFormatListener(g_mainHwnd);

    // Start Direct Serial HID, Direct3D11 + MF YUY2 Video, WASAPI Audio, Virtual Keyboard, Sync Bridge & MCP Bridge
    g_serial.start();
    g_video.init(g_videoHwnd, 0, 1920, 1080);
    g_audio.start();
    g_vkbd.init(
        hInst, g_mainHwnd,
        [](uint8_t mod, uint8_t key) {
            uint8_t keys[6] = { key, 0, 0, 0, 0, 0 };
            g_serial.post_key_report(mod, keys);
        },
        []() { g_serial.post_key_release(); });
    g_sync.start(g_mainHwnd);
    g_agentDlg.init(hInst, g_mainHwnd, &g_sync, 8765);
    g_mcp.start(&g_serial, &g_video, &g_audio, &g_sync, 8765);

    g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInst, 0);

    ShowWindow(g_mainHwnd, nCmdShow);
    UpdateWindow(g_mainHwnd);
    layout_children();
    SetTimer(g_mainHwnd, kTimerHud, 500, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_kbHook) UnhookWindowsHookEx(g_kbHook);
    g_mcp.stop();
    g_agentDlg.destroy();
    g_sync.stop();
    g_vkbd.destroy();
    g_audio.stop();
    g_video.shutdown();
    g_serial.stop();
    if (g_uiFont) DeleteObject(g_uiFont);
    CoUninitialize();
    timeEndPeriod(1);
    return 0;
}
