#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Dark-themed floating WS_EX_NOACTIVATE native Win32 Virtual Keyboard
// Never steals focus from the KVM main window; works over windowed AND fullscreen modes!
class VirtualKeyboardWindow {
public:
    struct KeyDef {
        const wchar_t* label;
        const wchar_t* shift_label;
        int16_t code; // >0: HID usage ID, <0: modifier bitmask (-0x01=LCtrl, -0x02=LShift, -0x04=LAlt, -0x08=LWin)
        float weight;
        RECT rc{};
    };

    using KeySendFn = std::function<void(uint8_t mod, uint8_t key_code)>;
    using ReleaseFn = std::function<void()>;

    void init(HINSTANCE hInst, HWND owner, KeySendFn on_send, ReleaseFn on_release) {
        owner_ = owner;
        on_send_ = std::move(on_send);
        on_release_ = std::move(on_release);

        UINT dpi = GetDpiForWindow(owner);
        if (dpi == 0) dpi = 96;
        scale_ = static_cast<float>(dpi) / 96.0f;
        win_w_ = static_cast<int>(std::lround(960.0f * scale_));
        win_h_ = static_cast<int>(std::lround(300.0f * scale_));

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        wc.lpszClassName = L"OmniKVM_VKBD";
        RegisterClassExW(&wc);

        font_ = CreateFontW(-static_cast<int>(std::lround(15.0f * scale_)), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        font_sm_ = CreateFontW(-static_cast<int>(std::lround(12.5f * scale_)), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

        build_layout();

        hwnd_ = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            L"OmniKVM_VKBD", L"OmniKVM 虚拟键盘",
            WS_POPUP | WS_BORDER,
            100, 500, win_w_, win_h_,
            owner, nullptr, hInst, this);
    }

    void toggle() {
        if (!hwnd_) return;
        if (IsWindowVisible(hwnd_)) {
            ShowWindow(hwnd_, SW_HIDE);
        } else {
            position_near_owner();
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

    bool is_visible() const { return hwnd_ && IsWindowVisible(hwnd_); }

    void set_caps_led(bool on) {
        if (caps_led_ != on) {
            caps_led_ = on;
            if (is_visible()) InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

    void destroy() {
        if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
        if (font_) { DeleteObject(font_); font_ = nullptr; }
        if (font_sm_) { DeleteObject(font_sm_); font_sm_ = nullptr; }
    }

private:
    void position_near_owner() {
        RECT orc{};
        GetWindowRect(owner_, &orc);
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        int w = std::min(win_w_, sw - 24);
        int h = std::min(win_h_, sh - 24);
        layout_rects(w, h);
        int x = orc.left + ((orc.right - orc.left) - w) / 2;
        int y = orc.bottom - h - static_cast<int>(18 * scale_);
        x = std::max(8, std::min(sw - w - 8, x));
        y = std::max(8, std::min(sh - h - 8, y));
        SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
    }

    void build_layout() {
        rows_.clear();
        // Row 0: Function + Nav
        rows_.push_back({
            {L"Esc",nullptr,0x29,1.0f},{L"F1",nullptr,0x3A,1.0f},{L"F2",nullptr,0x3B,1.0f},{L"F3",nullptr,0x3C,1.0f},
            {L"F4",nullptr,0x3D,1.0f},{L"F5",nullptr,0x3E,1.0f},{L"F6",nullptr,0x3F,1.0f},{L"F7",nullptr,0x40,1.0f},
            {L"F8",nullptr,0x41,1.0f},{L"F9",nullptr,0x42,1.0f},{L"F10",nullptr,0x43,1.0f},{L"F11",nullptr,0x44,1.0f},
            {L"F12",nullptr,0x45,1.0f},{L"PrtSc",nullptr,0x46,1.1f},{L"Ins",nullptr,0x49,1.0f},{L"Del",nullptr,0x4C,1.0f},
            {L"Home",nullptr,0x4A,1.1f},{L"End",nullptr,0x4D,1.0f},{L"PgUp",nullptr,0x4B,1.1f},{L"PgDn",nullptr,0x4E,1.1f},
        });
        // Row 1: Numbers
        rows_.push_back({
            {L"`",L"~",0x35,1.0f},{L"1",L"!",0x1E,1.0f},{L"2",L"@",0x1F,1.0f},{L"3",L"#",0x20,1.0f},
            {L"4",L"$",0x21,1.0f},{L"5",L"%",0x22,1.0f},{L"6",L"^",0x23,1.0f},{L"7",L"&",0x24,1.0f},
            {L"8",L"*",0x25,1.0f},{L"9",L"(",0x26,1.0f},{L"0",L")",0x27,1.0f},{L"-",L"_",0x2D,1.0f},
            {L"=",L"+",0x2E,1.0f},{L"Backspace",nullptr,0x2A,2.1f},
        });
        // Row 2: QWERTY
        rows_.push_back({
            {L"Tab",nullptr,0x2B,1.5f},{L"q",L"Q",0x14,1.0f},{L"w",L"W",0x1A,1.0f},{L"e",L"E",0x08,1.0f},
            {L"r",L"R",0x15,1.0f},{L"t",L"T",0x17,1.0f},{L"y",L"Y",0x1C,1.0f},{L"u",L"U",0x18,1.0f},
            {L"i",L"I",0x0C,1.0f},{L"o",L"O",0x12,1.0f},{L"p",L"P",0x13,1.0f},{L"[",L"{",0x2F,1.0f},
            {L"]",L"}",0x30,1.0f},{L"\\",L"|",0x31,1.6f},
        });
        // Row 3: ASDF
        rows_.push_back({
            {L"Caps",nullptr,0x39,1.8f},{L"a",L"A",0x04,1.0f},{L"s",L"S",0x16,1.0f},{L"d",L"D",0x07,1.0f},
            {L"f",L"F",0x09,1.0f},{L"g",L"G",0x0A,1.0f},{L"h",L"H",0x0B,1.0f},{L"j",L"J",0x0D,1.0f},
            {L"k",L"K",0x0E,1.0f},{L"l",L"L",0x0F,1.0f},{L";",L":",0x33,1.0f},{L"'",L"\"",0x34,1.0f},
            {L"Enter",nullptr,0x28,2.3f},
        });
        // Row 4: ZXCV
        rows_.push_back({
            {L"Shift",nullptr,-0x02,2.1f},{L"z",L"Z",0x1D,1.0f},{L"x",L"X",0x1B,1.0f},{L"c",L"C",0x06,1.0f},
            {L"v",L"V",0x19,1.0f},{L"b",L"B",0x05,1.0f},{L"n",L"N",0x11,1.0f},{L"m",L"M",0x10,1.0f},
            {L",",L"<",0x36,1.0f},{L".",L">",0x37,1.0f},{L"/",L"?",0x38,1.0f},{L"\x2191",nullptr,0x52,1.0f},
            {L"Shift",nullptr,-0x20,2.0f},
        });
        // Row 5: Bottom + Arrows
        rows_.push_back({
            {L"Ctrl",nullptr,-0x01,1.4f},{L"Win",nullptr,-0x08,1.4f},{L"Alt",nullptr,-0x04,1.4f},
            {L"Space",nullptr,0x2C,5.6f},{L"Alt",nullptr,-0x40,1.3f},{L"Ctrl",nullptr,-0x10,1.3f},
            {L"\x2190",nullptr,0x50,1.0f},{L"\x2193",nullptr,0x51,1.0f},{L"\x2192",nullptr,0x4F,1.0f},
        });
        layout_rects(win_w_, win_h_);
    }

    void layout_rects(int W, int H) {
        auto sc = [&](int v) { return static_cast<int>(std::lround(v * scale_)); };
        const int pad = sc(8), gap = sc(4);
        header_h_ = sc(30);
        close_rc_ = { W - sc(68), sc(4), W - sc(8), header_h_ - sc(2) };
        clear_rc_ = { W - sc(168), sc(4), W - sc(74), header_h_ - sc(2) };

        int y = header_h_ + sc(4);
        int availH = H - y - pad - gap * static_cast<int>(rows_.size() - 1);
        int row0H = std::max(sc(28), availH / 7);
        int mainRowH = std::max(sc(34), (availH - row0H) / 5);

        for (size_t r = 0; r < rows_.size(); ++r) {
            int rowH = (r == 0) ? row0H : mainRowH;
            float totalW = 0.0f;
            for (auto& k : rows_[r]) totalW += k.weight;
            int avail = W - pad * 2 - gap * static_cast<int>(rows_[r].size() - 1);
            float x = static_cast<float>(pad);
            for (auto& k : rows_[r]) {
                float kw = avail * (k.weight / totalW);
                k.rc = { static_cast<int>(x), y, static_cast<int>(x + kw), y + rowH };
                x += kw + gap;
            }
            y += rowH + gap;
        }
    }

    void paint(HDC hdc) {
        RECT cr{};
        GetClientRect(hwnd_, &cr);
        HDC mem = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, cr.right, cr.bottom);
        HGDIOBJ oldBmp = SelectObject(mem, bmp);

        HBRUSH bgBr = CreateSolidBrush(RGB(14, 20, 34));
        FillRect(mem, &cr, bgBr);
        DeleteObject(bgBr);

        SetBkMode(mem, TRANSPARENT);
        SelectObject(mem, font_sm_);
        SetTextColor(mem, RGB(148, 163, 184));
        RECT titleRc{ static_cast<int>(10 * scale_), static_cast<int>(4 * scale_), clear_rc_.left - static_cast<int>(8 * scale_), header_h_ };
        DrawTextW(mem, L"OmniKVM 原生虚拟键盘（按住标题栏可拖动，修饰键点一下锁定自动组合）", -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        auto draw_btn = [&](const RECT& rc, const wchar_t* text, COLORREF fill, COLORREF border, COLORREF fg, HFONT f) {
            HBRUSH br = CreateSolidBrush(fill);
            HPEN pen = CreatePen(PS_SOLID, 1, border);
            HGDIOBJ ob = SelectObject(mem, br);
            HGDIOBJ op = SelectObject(mem, pen);
            RoundRect(mem, rc.left, rc.top, rc.right, rc.bottom, 6, 6);
            SelectObject(mem, ob);
            SelectObject(mem, op);
            DeleteObject(br);
            DeleteObject(pen);
            SelectObject(mem, f);
            SetTextColor(mem, fg);
            RECT tr = rc;
            DrawTextW(mem, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        };

        draw_btn(clear_rc_, L"清修饰键", RGB(30, 41, 59), RGB(51, 65, 85), RGB(226, 232, 240), font_sm_);
        draw_btn(close_rc_, L"收起", RGB(55, 25, 32), RGB(127, 29, 29), RGB(252, 165, 165), font_sm_);

        const bool shifted = (mods_ & 0x22) != 0;
        for (size_t r = 0; r < rows_.size(); ++r) {
            for (size_t c = 0; c < rows_[r].size(); ++c) {
                const auto& k = rows_[r][c];
                bool latched = (k.code < 0 && (mods_ & static_cast<uint8_t>(-k.code))) ||
                               (k.code == 0x39 && caps_led_);
                bool active = (static_cast<int>(r) == press_r_ && static_cast<int>(c) == press_c_);
                COLORREF fill = active ? RGB(37, 99, 235) : (latched ? RGB(29, 78, 216) : RGB(30, 41, 59));
                COLORREF border = (active || latched) ? RGB(96, 165, 250) : RGB(51, 65, 85);
                const wchar_t* txt = (shifted && k.shift_label) ? k.shift_label : k.label;
                draw_btn(k.rc, txt, fill, border, RGB(241, 245, 249), r == 0 ? font_sm_ : font_);
            }
        }

        BitBlt(hdc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, oldBmp);
        DeleteObject(bmp);
        DeleteDC(mem);
    }

    void handle_click(int x, int y) {
        POINT pt{ x, y };
        if (PtInRect(&close_rc_, pt)) {
            ShowWindow(hwnd_, SW_HIDE);
            return;
        }
        if (PtInRect(&clear_rc_, pt)) {
            mods_ = 0;
            if (on_release_) on_release_();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        for (size_t r = 0; r < rows_.size(); ++r) {
            for (size_t c = 0; c < rows_[r].size(); ++c) {
                const auto& k = rows_[r][c];
                if (PtInRect(&k.rc, pt)) {
                    if (k.code < 0) {
                        mods_ ^= static_cast<uint8_t>(-k.code);
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    } else {
                        press_r_ = static_cast<int>(r);
                        press_c_ = static_cast<int>(c);
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        if (on_send_) on_send_(mods_, static_cast<uint8_t>(k.code));
                        SetTimer(hwnd_, 1, 45, nullptr);
                    }
                    return;
                }
            }
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<VirtualKeyboardWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<VirtualKeyboardWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

        switch (msg) {
            case WM_MOUSEACTIVATE:
                return MA_NOACTIVATE;
            case WM_NCHITTEST: {
                POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
                ScreenToClient(hwnd, &pt);
                if (pt.y < self->header_h_ && pt.x < self->clear_rc_.left) return HTCAPTION;
                return HTCLIENT;
            }
            case WM_LBUTTONDOWN:
                self->handle_click(static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)));
                return 0;
            case WM_TIMER:
                if (wp == 1) {
                    KillTimer(hwnd, 1);
                    self->press_r_ = -1;
                    self->press_c_ = -1;
                    if (self->on_release_) self->on_release_();
                    self->mods_ = 0;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                self->paint(hdc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            default:
                return DefWindowProcW(hwnd, msg, wp, lp);
        }
    }

    HWND owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    HFONT font_sm_ = nullptr;
    float scale_ = 1.0f;
    int win_w_ = 960;
    int win_h_ = 300;
    int header_h_ = 30;
    std::vector<std::vector<KeyDef>> rows_;
    RECT close_rc_{};
    RECT clear_rc_{};
    uint8_t mods_ = 0;
    bool caps_led_ = false;
    int press_r_ = -1, press_c_ = -1;
    KeySendFn on_send_;
    ReleaseFn on_release_;
};
