package com.omnikvm.android

import android.view.KeyEvent

/**
 * Full USB HID Usage Page 0x07 mapping for OmniKVM-One CH32V203C8T6.
 * Mirrors native_app/hid_keymap.h:
 *  - Linux/Android hardware scanCode -> USB HID keycode (100% IME-proof for external keyboards!)
 *  - Android KeyEvent.keyCode fallback -> USB HID keycode
 *  - ASCII character -> (modifier, hidCode) for hardware text typing
 */
object HidKeyMap {
    const val MOD_LCTRL = 0x01
    const val MOD_LSHIFT = 0x02
    const val MOD_LALT = 0x04
    const val MOD_LGUI = 0x08
    const val MOD_RCTRL = 0x10
    const val MOD_RSHIFT = 0x20
    const val MOD_RALT = 0x40
    const val MOD_RGUI = 0x80

    // Linux evdev scanCode (used by Android physical keyboards) -> USB HID Usage ID
    private val linuxScanToHid = mapOf(
        1 to 0x29,   // KEY_ESC
        2 to 0x1E, 3 to 0x1F, 4 to 0x20, 5 to 0x21, 6 to 0x22,
        7 to 0x23, 8 to 0x24, 9 to 0x25, 10 to 0x26, 11 to 0x27,
        12 to 0x2D,  // MINUS
        13 to 0x2E,  // EQUAL
        14 to 0x2A,  // BACKSPACE
        15 to 0x2B,  // TAB
        16 to 0x14, 17 to 0x1A, 18 to 0x08, 19 to 0x15, 20 to 0x17,
        21 to 0x1C, 22 to 0x18, 23 to 0x0C, 24 to 0x12, 25 to 0x13,
        26 to 0x2F, 27 to 0x30,
        28 to 0x28,  // ENTER
        30 to 0x04, 31 to 0x16, 32 to 0x07, 33 to 0x09, 34 to 0x0A,
        35 to 0x0B, 36 to 0x0D, 37 to 0x0E, 38 to 0x0F,
        39 to 0x33, 40 to 0x34, 41 to 0x35,
        43 to 0x31,  // BACKSLASH
        44 to 0x1D, 45 to 0x1B, 46 to 0x06, 47 to 0x19, 48 to 0x05,
        49 to 0x11, 50 to 0x10, 51 to 0x36, 52 to 0x37, 53 to 0x38,
        57 to 0x2C,  // SPACE
        58 to 0x39,  // CAPSLOCK
        59 to 0x3A, 60 to 0x3B, 61 to 0x3C, 62 to 0x3D, 63 to 0x3E, 64 to 0x3F,
        65 to 0x40, 66 to 0x41, 67 to 0x42, 68 to 0x43, 87 to 0x44, 88 to 0x45,
        96 to 0x58,  // KP_ENTER
        99 to 0x46,  // SYSRQ / PRTSC
        102 to 0x4A, // HOME
        103 to 0x52, // UP
        104 to 0x4B, // PAGEUP
        105 to 0x50, // LEFT
        106 to 0x4F, // RIGHT
        107 to 0x4D, // END
        108 to 0x51, // DOWN
        109 to 0x4E, // PAGEDOWN
        110 to 0x49, // INSERT
        111 to 0x4C, // DELETE
    )

    private val linuxScanToMod = mapOf(
        29 to MOD_LCTRL,
        42 to MOD_LSHIFT,
        56 to MOD_LALT,
        125 to MOD_LGUI,
        97 to MOD_RCTRL,
        54 to MOD_RSHIFT,
        100 to MOD_RALT,
        126 to MOD_RGUI,
    )

    private val keyCodeToHid = mapOf(
        KeyEvent.KEYCODE_A to 0x04, KeyEvent.KEYCODE_B to 0x05, KeyEvent.KEYCODE_C to 0x06,
        KeyEvent.KEYCODE_D to 0x07, KeyEvent.KEYCODE_E to 0x08, KeyEvent.KEYCODE_F to 0x09,
        KeyEvent.KEYCODE_G to 0x0A, KeyEvent.KEYCODE_H to 0x0B, KeyEvent.KEYCODE_I to 0x0C,
        KeyEvent.KEYCODE_J to 0x0D, KeyEvent.KEYCODE_K to 0x0E, KeyEvent.KEYCODE_L to 0x0F,
        KeyEvent.KEYCODE_M to 0x10, KeyEvent.KEYCODE_N to 0x11, KeyEvent.KEYCODE_O to 0x12,
        KeyEvent.KEYCODE_P to 0x13, KeyEvent.KEYCODE_Q to 0x14, KeyEvent.KEYCODE_R to 0x15,
        KeyEvent.KEYCODE_S to 0x16, KeyEvent.KEYCODE_T to 0x17, KeyEvent.KEYCODE_U to 0x18,
        KeyEvent.KEYCODE_V to 0x19, KeyEvent.KEYCODE_W to 0x1A, KeyEvent.KEYCODE_X to 0x1B,
        KeyEvent.KEYCODE_Y to 0x1C, KeyEvent.KEYCODE_Z to 0x1D,
        KeyEvent.KEYCODE_1 to 0x1E, KeyEvent.KEYCODE_2 to 0x1F, KeyEvent.KEYCODE_3 to 0x20,
        KeyEvent.KEYCODE_4 to 0x21, KeyEvent.KEYCODE_5 to 0x22, KeyEvent.KEYCODE_6 to 0x23,
        KeyEvent.KEYCODE_7 to 0x24, KeyEvent.KEYCODE_8 to 0x25, KeyEvent.KEYCODE_9 to 0x26,
        KeyEvent.KEYCODE_0 to 0x27,
        KeyEvent.KEYCODE_ENTER to 0x28, KeyEvent.KEYCODE_ESCAPE to 0x29,
        KeyEvent.KEYCODE_DEL to 0x2A, KeyEvent.KEYCODE_TAB to 0x2B,
        KeyEvent.KEYCODE_SPACE to 0x2C, KeyEvent.KEYCODE_MINUS to 0x2D,
        KeyEvent.KEYCODE_EQUALS to 0x2E, KeyEvent.KEYCODE_LEFT_BRACKET to 0x2F,
        KeyEvent.KEYCODE_RIGHT_BRACKET to 0x30, KeyEvent.KEYCODE_BACKSLASH to 0x31,
        KeyEvent.KEYCODE_SEMICOLON to 0x33, KeyEvent.KEYCODE_APOSTROPHE to 0x34,
        KeyEvent.KEYCODE_GRAVE to 0x35, KeyEvent.KEYCODE_COMMA to 0x36,
        KeyEvent.KEYCODE_PERIOD to 0x37, KeyEvent.KEYCODE_SLASH to 0x38,
        KeyEvent.KEYCODE_CAPS_LOCK to 0x39,
        KeyEvent.KEYCODE_F1 to 0x3A, KeyEvent.KEYCODE_F2 to 0x3B, KeyEvent.KEYCODE_F3 to 0x3C,
        KeyEvent.KEYCODE_F4 to 0x3D, KeyEvent.KEYCODE_F5 to 0x3E, KeyEvent.KEYCODE_F6 to 0x3F,
        KeyEvent.KEYCODE_F7 to 0x40, KeyEvent.KEYCODE_F8 to 0x41, KeyEvent.KEYCODE_F9 to 0x42,
        KeyEvent.KEYCODE_F10 to 0x43, KeyEvent.KEYCODE_F11 to 0x44, KeyEvent.KEYCODE_F12 to 0x45,
        KeyEvent.KEYCODE_SYSRQ to 0x46, KeyEvent.KEYCODE_INSERT to 0x49,
        KeyEvent.KEYCODE_MOVE_HOME to 0x4A, KeyEvent.KEYCODE_PAGE_UP to 0x4B,
        KeyEvent.KEYCODE_FORWARD_DEL to 0x4C, KeyEvent.KEYCODE_MOVE_END to 0x4D,
        KeyEvent.KEYCODE_PAGE_DOWN to 0x4E, KeyEvent.KEYCODE_DPAD_RIGHT to 0x4F,
        KeyEvent.KEYCODE_DPAD_LEFT to 0x50, KeyEvent.KEYCODE_DPAD_DOWN to 0x51,
        KeyEvent.KEYCODE_DPAD_UP to 0x52, KeyEvent.KEYCODE_NUMPAD_ENTER to 0x58,
    )

    private val keyCodeToMod = mapOf(
        KeyEvent.KEYCODE_CTRL_LEFT to MOD_LCTRL,
        KeyEvent.KEYCODE_SHIFT_LEFT to MOD_LSHIFT,
        KeyEvent.KEYCODE_ALT_LEFT to MOD_LALT,
        KeyEvent.KEYCODE_META_LEFT to MOD_LGUI,
        KeyEvent.KEYCODE_CTRL_RIGHT to MOD_RCTRL,
        KeyEvent.KEYCODE_SHIFT_RIGHT to MOD_RSHIFT,
        KeyEvent.KEYCODE_ALT_RIGHT to MOD_RALT,
        KeyEvent.KEYCODE_META_RIGHT to MOD_RGUI,
    )

    fun eventToModBit(ev: KeyEvent): Int {
        linuxScanToMod[ev.scanCode]?.let { return it }
        return keyCodeToMod[ev.keyCode] ?: 0
    }

    fun eventToHidCode(ev: KeyEvent): Int {
        linuxScanToHid[ev.scanCode]?.let { return it }
        return keyCodeToHid[ev.keyCode] ?: 0
    }

    fun asciiToHid(ch: Char): Pair<Int, Int>? {
        return when (ch) {
            in 'a'..'z' -> 0 to (0x04 + (ch - 'a'))
            in 'A'..'Z' -> MOD_LSHIFT to (0x04 + (ch - 'A'))
            in '1'..'9' -> 0 to (0x1E + (ch - '1'))
            '0' -> 0 to 0x27
            '\n' -> 0 to 0x28
            '\t' -> 0 to 0x2B
            ' ' -> 0 to 0x2C
            '-' -> 0 to 0x2D; '_' -> MOD_LSHIFT to 0x2D
            '=' -> 0 to 0x2E; '+' -> MOD_LSHIFT to 0x2E
            '[' -> 0 to 0x2F; '{' -> MOD_LSHIFT to 0x2F
            ']' -> 0 to 0x30; '}' -> MOD_LSHIFT to 0x30
            '\\' -> 0 to 0x31; '|' -> MOD_LSHIFT to 0x31
            ';' -> 0 to 0x33; ':' -> MOD_LSHIFT to 0x33
            '\'' -> 0 to 0x34; '"' -> MOD_LSHIFT to 0x34
            '`' -> 0 to 0x35; '~' -> MOD_LSHIFT to 0x35
            ',' -> 0 to 0x36; '<' -> MOD_LSHIFT to 0x36
            '.' -> 0 to 0x37; '>' -> MOD_LSHIFT to 0x37
            '/' -> 0 to 0x38; '?' -> MOD_LSHIFT to 0x38
            '!' -> MOD_LSHIFT to 0x1E; '@' -> MOD_LSHIFT to 0x1F
            '#' -> MOD_LSHIFT to 0x20; '$' -> MOD_LSHIFT to 0x21
            '%' -> MOD_LSHIFT to 0x22; '^' -> MOD_LSHIFT to 0x23
            '&' -> MOD_LSHIFT to 0x24; '*' -> MOD_LSHIFT to 0x25
            '(' -> MOD_LSHIFT to 0x26; ')' -> MOD_LSHIFT to 0x27
            else -> null
        }
    }
}
