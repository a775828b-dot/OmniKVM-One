#pragma once
#include <cstdint>
#include <cstring>

// Win32 PS/2 Set-1 Hardware Scan Code (+ LLKHF_EXTENDED) -> USB HID Usage ID (Page 0x07)
// Completely immune to Windows IME (Chinese/Japanese/Korean) and keyboard layout quirks!
inline uint8_t scancode_to_hid_mod(uint32_t sc, bool ext) {
    if (!ext) {
        switch (sc) {
            case 0x1D: return 0x01; // Left Ctrl
            case 0x2A: return 0x02; // Left Shift
            case 0x36: return 0x20; // Right Shift
            case 0x38: return 0x04; // Left Alt
            default:   return 0x00;
        }
    } else {
        switch (sc) {
            case 0x1D: return 0x10; // Right Ctrl
            case 0x38: return 0x40; // Right Alt
            case 0x5B: return 0x08; // Left Win/GUI
            case 0x5C: return 0x80; // Right Win/GUI
            default:   return 0x00;
        }
    }
}

inline uint8_t scancode_to_hid_key(uint32_t sc, bool ext) {
    if (ext) {
        switch (sc) {
            case 0x1C: return 0x58; // Numpad Enter
            case 0x35: return 0x54; // Numpad /
            case 0x37: return 0x46; // PrintScreen
            case 0x47: return 0x4A; // Home
            case 0x48: return 0x52; // Up Arrow
            case 0x49: return 0x4B; // PageUp
            case 0x4B: return 0x50; // Left Arrow
            case 0x4D: return 0x4F; // Right Arrow
            case 0x4F: return 0x4D; // End
            case 0x50: return 0x51; // Down Arrow
            case 0x51: return 0x4E; // PageDown
            case 0x52: return 0x49; // Insert
            case 0x53: return 0x4C; // Delete
            case 0x5D: return 0x65; // Context Menu (Apps)
            default:   return 0x00;
        }
    }
    switch (sc) {
        case 0x01: return 0x29; // Esc
        case 0x02: return 0x1E; // 1
        case 0x03: return 0x1F; // 2
        case 0x04: return 0x20; // 3
        case 0x05: return 0x21; // 4
        case 0x06: return 0x22; // 5
        case 0x07: return 0x23; // 6
        case 0x08: return 0x24; // 7
        case 0x09: return 0x25; // 8
        case 0x0A: return 0x26; // 9
        case 0x0B: return 0x27; // 0
        case 0x0C: return 0x2D; // -
        case 0x0D: return 0x2E; // =
        case 0x0E: return 0x2A; // Backspace
        case 0x0F: return 0x2B; // Tab
        case 0x10: return 0x14; // Q
        case 0x11: return 0x1A; // W
        case 0x12: return 0x08; // E
        case 0x13: return 0x15; // R
        case 0x14: return 0x17; // T
        case 0x15: return 0x1C; // Y
        case 0x16: return 0x18; // U
        case 0x17: return 0x0C; // I
        case 0x18: return 0x12; // O
        case 0x19: return 0x13; // P
        case 0x1A: return 0x2F; // [
        case 0x1B: return 0x30; // ]
        case 0x1C: return 0x28; // Enter
        case 0x1E: return 0x04; // A
        case 0x1F: return 0x16; // S
        case 0x20: return 0x07; // D
        case 0x21: return 0x09; // F
        case 0x22: return 0x0A; // G
        case 0x23: return 0x0B; // H
        case 0x24: return 0x0D; // J
        case 0x25: return 0x0E; // K
        case 0x26: return 0x0F; // L
        case 0x27: return 0x33; // ;
        case 0x28: return 0x34; // '
        case 0x29: return 0x35; // `
        case 0x2B: return 0x31; // Backslash
        case 0x2C: return 0x1D; // Z
        case 0x2D: return 0x1B; // X
        case 0x2E: return 0x06; // C
        case 0x2F: return 0x19; // V
        case 0x30: return 0x05; // B
        case 0x31: return 0x11; // N
        case 0x32: return 0x10; // M
        case 0x33: return 0x36; // ,
        case 0x34: return 0x37; // .
        case 0x35: return 0x38; // /
        case 0x37: return 0x55; // Numpad *
        case 0x39: return 0x2C; // Space
        case 0x3A: return 0x39; // CapsLock
        case 0x3B: return 0x3A; // F1
        case 0x3C: return 0x3B; // F2
        case 0x3D: return 0x3C; // F3
        case 0x3E: return 0x3D; // F4
        case 0x3F: return 0x3E; // F5
        case 0x40: return 0x3F; // F6
        case 0x41: return 0x40; // F7
        case 0x42: return 0x41; // F8
        case 0x43: return 0x42; // F9
        case 0x44: return 0x43; // F10
        case 0x45: return 0x53; // NumLock
        case 0x46: return 0x47; // ScrollLock
        case 0x47: return 0x5F; // Numpad 7
        case 0x48: return 0x60; // Numpad 8
        case 0x49: return 0x61; // Numpad 9
        case 0x4A: return 0x56; // Numpad -
        case 0x4B: return 0x5C; // Numpad 4
        case 0x4C: return 0x5D; // Numpad 5
        case 0x4D: return 0x5E; // Numpad 6
        case 0x4E: return 0x57; // Numpad +
        case 0x4F: return 0x59; // Numpad 1
        case 0x50: return 0x5A; // Numpad 2
        case 0x51: return 0x5B; // Numpad 3
        case 0x52: return 0x62; // Numpad 0
        case 0x53: return 0x63; // Numpad .
        case 0x57: return 0x44; // F11
        case 0x58: return 0x45; // F12
        default:   return 0x00;
    }
}

inline bool ascii_to_hid(char ch, uint8_t& mod, uint8_t& code) {
    mod = 0; code = 0;
    if (ch >= 'a' && ch <= 'z') { code = static_cast<uint8_t>(0x04 + (ch - 'a')); return true; }
    if (ch >= 'A' && ch <= 'Z') { mod = 0x02; code = static_cast<uint8_t>(0x04 + (ch - 'A')); return true; }
    if (ch >= '1' && ch <= '9') { code = static_cast<uint8_t>(0x1E + (ch - '1')); return true; }
    if (ch == '0') { code = 0x27; return true; }
    const char* shifted_nums = "!@#$%^&*()";
    for (int i = 0; i < 10; ++i) {
        if (ch == shifted_nums[i]) {
            mod = 0x02;
            code = static_cast<uint8_t>(i == 9 ? 0x27 : (0x1E + i));
            return true;
        }
    }
    switch (ch) {
        case '\n': code = 0x28; return true;
        case '\t': code = 0x2B; return true;
        case ' ':  code = 0x2C; return true;
        case '-':  code = 0x2D; return true;
        case '_':  mod = 0x02; code = 0x2D; return true;
        case '=':  code = 0x2E; return true;
        case '+':  mod = 0x02; code = 0x2E; return true;
        case '[':  code = 0x2F; return true;
        case '{':  mod = 0x02; code = 0x2F; return true;
        case ']':  code = 0x30; return true;
        case '}':  mod = 0x02; code = 0x30; return true;
        case '\\': code = 0x31; return true;
        case '|':  mod = 0x02; code = 0x31; return true;
        case ';':  code = 0x33; return true;
        case ':':  mod = 0x02; code = 0x33; return true;
        case '\'': code = 0x34; return true;
        case '"':  mod = 0x02; code = 0x34; return true;
        case '`':  code = 0x35; return true;
        case '~':  mod = 0x02; code = 0x35; return true;
        case ',':  code = 0x36; return true;
        case '<':  mod = 0x02; code = 0x36; return true;
        case '.':  code = 0x37; return true;
        case '>':  mod = 0x02; code = 0x37; return true;
        case '/':  code = 0x38; return true;
        case '?':  mod = 0x02; code = 0x38; return true;
        default:   return false;
    }
}
