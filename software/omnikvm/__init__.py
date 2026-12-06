"""OmniKVM-B Host Control & AI MCP Library."""

from .protocol import (
    MOD_LCTRL,
    MOD_LSHIFT,
    MOD_LALT,
    MOD_LGUI,
    parse_key_combo,
    text_to_hid_reports,
    encode_ch9329_abs_mouse,
    encode_ch9329_keyboard,
)
from .device import OmniKVMDevice, SimulatorBackend, SerialBackend

__all__ = [
    "MOD_LCTRL",
    "MOD_LSHIFT",
    "MOD_LALT",
    "MOD_LGUI",
    "parse_key_combo",
    "text_to_hid_reports",
    "encode_ch9329_abs_mouse",
    "encode_ch9329_keyboard",
    "OmniKVMDevice",
    "SimulatorBackend",
    "SerialBackend",
]
