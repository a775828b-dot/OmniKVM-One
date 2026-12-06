"""
USB HID Keycode Tables, ESP32-S3 JSON Command Builders, and Binary CH9329 Compatibility Layer.
"""

from __future__ import annotations
import json
from typing import Dict, List, Tuple

# USB HID Modifier Bitmasks
MOD_LCTRL  = 0x01
MOD_LSHIFT = 0x02
MOD_LALT   = 0x04
MOD_LGUI   = 0x08
MOD_RCTRL  = 0x10
MOD_RSHIFT = 0x20
MOD_RALT   = 0x40
MOD_RGUI   = 0x80

MODIFIER_ALIASES: Dict[str, int] = {
    "ctrl": MOD_LCTRL, "control": MOD_LCTRL, "lctrl": MOD_LCTRL, "rctrl": MOD_RCTRL,
    "shift": MOD_LSHIFT, "lshift": MOD_LSHIFT, "rshift": MOD_RSHIFT,
    "alt": MOD_LALT, "option": MOD_LALT, "lalt": MOD_LALT, "ralt": MOD_RALT,
    "win": MOD_LGUI, "gui": MOD_LGUI, "meta": MOD_LGUI, "cmd": MOD_LGUI, "super": MOD_LGUI,
}

# Standard USB HID Usage IDs (Keyboard/Keypad Page 0x07)
SPECIAL_KEYS: Dict[str, int] = {
    "enter": 0x28, "return": 0x28,
    "esc": 0x29, "escape": 0x29,
    "backspace": 0x2A, "bs": 0x2A,
    "tab": 0x2B,
    "space": 0x2C,
    "capslock": 0x39,
    "f1": 0x3A, "f2": 0x3B, "f3": 0x3C, "f4": 0x3D,
    "f5": 0x3E, "f6": 0x3F, "f7": 0x40, "f8": 0x41,
    "f9": 0x42, "f10": 0x43, "f11": 0x44, "f12": 0x45,
    "printscreen": 0x46, "prtsc": 0x46,
    "insert": 0x49, "ins": 0x49,
    "home": 0x4A, "pageup": 0x4B, "pgup": 0x4B,
    "delete": 0x4C, "del": 0x4C,
    "end": 0x4D, "pagedown": 0x4E, "pgdn": 0x4E,
    "right": 0x4F, "arrowright": 0x4F,
    "left": 0x50, "arrowleft": 0x50,
    "down": 0x51, "arrowdown": 0x51,
    "up": 0x52, "arrowup": 0x52,
}

# ASCII character -> (modifier_mask, hid_usage_id) for standard US ANSI keyboard
ASCII_HID_MAP: Dict[str, Tuple[int, int]] = {}
for _i, _ch in enumerate("abcdefghijklmnopqrstuvwxyz"):
    ASCII_HID_MAP[_ch] = (0, 0x04 + _i)
    ASCII_HID_MAP[_ch.upper()] = (MOD_LSHIFT, 0x04 + _i)

_NUM_ROW = [
    ("1", "!", 0x1E), ("2", "@", 0x1F), ("3", "#", 0x20), ("4", "$", 0x21), ("5", "%", 0x22),
    ("6", "^", 0x23), ("7", "&", 0x24), ("8", "*", 0x25), ("9", "(", 0x26), ("0", ")", 0x27),
]
for _n, _s, _code in _NUM_ROW:
    ASCII_HID_MAP[_n] = (0, _code)
    ASCII_HID_MAP[_s] = (MOD_LSHIFT, _code)

_PUNCT = [
    ("\n", None, 0x28), ("\t", None, 0x2B), (" ", None, 0x2C),
    ("-", "_", 0x2D), ("=", "+", 0x2E), ("[", "{", 0x2F), ("]", "}", 0x30),
    ("\\", "|", 0x31), (";", ":", 0x33), ("'", '"', 0x34), ("`", "~", 0x35),
    (",", "<", 0x36), (".", ">", 0x37), ("/", "?", 0x38),
]
for _n, _s, _code in _PUNCT:
    ASCII_HID_MAP[_n] = (0, _code)
    if _s is not None:
        ASCII_HID_MAP[_s] = (MOD_LSHIFT, _code)


def parse_key_combo(combo: str) -> Tuple[int, List[int]]:
    """
    Parse human-readable key combinations like 'Ctrl+Alt+Del', 'Win+R', 'F2', 'Shift+A'.
    Returns (modifier_mask, [hid_usage_ids up to 6]).
    """
    parts = [p.strip() for p in combo.split("+") if p.strip()]
    mod = 0
    keys: List[int] = []
    for part in parts:
        low = part.lower()
        if low in MODIFIER_ALIASES:
            mod |= MODIFIER_ALIASES[low]
        elif low in SPECIAL_KEYS:
            keys.append(SPECIAL_KEYS[low])
        elif len(part) == 1 and low in ASCII_HID_MAP:
            # In shortcut notation (e.g. "Win+R", "Ctrl+C"), single letters mean the base key
            # without implicitly adding Shift; Shift is only added when explicitly written ("Ctrl+Shift+R")
            # or when a shifted symbol is given (e.g. "Ctrl+!").
            lookup_key = low if part.isalpha() else part
            c_mod, c_code = ASCII_HID_MAP[lookup_key]
            mod |= c_mod
            keys.append(c_code)
        else:
            raise ValueError(f"Unknown key token in combo '{combo}': '{part}'")
    return mod, keys[:6]


def text_to_hid_reports(text: str) -> List[Tuple[int, List[int]]]:
    """Convert ASCII string to sequence of (modifier, [6-key report]) tuples."""
    reports: List[Tuple[int, List[int]]] = []
    for ch in text:
        if ch == "\r":
            continue
        if ch not in ASCII_HID_MAP:
            raise ValueError(f"Unsupported non-ASCII/control character for HID typing: {ch!r}")
        mod, code = ASCII_HID_MAP[ch]
        reports.append((mod, [code, 0, 0, 0, 0, 0]))
    return reports


def norm_to_hid_abs(x: float, y: float) -> Tuple[int, int]:
    """Convert normalized [0.0..1.0] coordinates to 15-bit HID absolute [0..32767]."""
    ix = max(0, min(32767, int(round(x * 32767))))
    iy = max(0, min(32767, int(round(y * 32767))))
    return ix, iy


def build_json_line(payload: dict) -> bytes:
    """Serialize an ESP32-S3 Rev 2.0 JSON command line."""
    return (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")


# ---------------------------------------------------------------------------
# Binary CH9329 Packet Encoder (Optional Compatibility for Standard CH9329)
# ---------------------------------------------------------------------------
def _ch9329_frame(cmd: int, data: bytes, addr: int = 0x00) -> bytes:
    body = bytes([0x57, 0xAB, addr & 0xFF, cmd & 0xFF, len(data) & 0xFF]) + data
    checksum = sum(body) & 0xFF
    return body + bytes([checksum])


def encode_ch9329_keyboard(mod: int, keys: List[int]) -> bytes:
    padded = (keys + [0] * 6)[:6]
    data = bytes([mod & 0xFF, 0x00] + [k & 0xFF for k in padded])
    return _ch9329_frame(0x02, data)


def encode_ch9329_abs_mouse(x_norm: float, y_norm: float, buttons: int = 0, wheel: int = 0) -> bytes:
    # CH9329 absolute mouse uses 0..4095 little-endian coordinates
    x12 = max(0, min(4095, int(round(x_norm * 4095))))
    y12 = max(0, min(4095, int(round(y_norm * 4095))))
    w_byte = wheel & 0xFF
    data = bytes([
        0x02,
        buttons & 0x07,
        x12 & 0xFF, (x12 >> 8) & 0xFF,
        y12 & 0xFF, (y12 >> 8) & 0xFF,
        w_byte,
    ])
    return _ch9329_frame(0x04, data)
