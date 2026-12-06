"""
OmniKVM-One Rev 4.0 Official AI MCP Server (stdio transport)

Exposes hardware-level HDMI vision (MS2130 1080p60) + BIOS-grade USB HID keyboard/mouse
(CH32V203C8T6) + isolated ATX power/reset control + bidirectional clipboard/file sync
configuration & SSH discovery to any MCP-compatible AI Agent on Host A!

Dual-Mode Operation:
  - Direct Hardware Mode: Automatically opens CH32V203 CDC COM port + MS2130 FFmpeg video.
  - Live Co-Pilot Bridge Mode: If `OmniKVMNative.exe` (or `web_app.py`) is already running
    on http://127.0.0.1:8765, automatically bridges through it with ZERO COM/camera conflicts!
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import urllib.error
import urllib.request
from pathlib import Path
from typing import Literal, Optional

try:
    from mcp.server.mcpserver import MCPServer, Image as MCPImage
except ImportError:
    from mcp.server.fastmcp import FastMCP as MCPServer, Image as MCPImage

sys.path.insert(0, str(Path(__file__).resolve().parent))
from omnikvm.device import OmniKVMDevice


def _bridge_base_url(device: OmniKVMDevice) -> str:
    base = getattr(device.backend, "base_url", None)
    return base.rstrip("/") if isinstance(base, str) and base else "http://127.0.0.1:8765"


def _discover_local_ssh_fallback() -> dict:
    """Safely inspect ~/.ssh/config aliases, known_hosts LAN IPs, and *.pub filenames (never private keys)."""
    ssh_dir = Path.home() / ".ssh"
    config_hosts = []
    cfg_path = ssh_dir / "config"
    if cfg_path.is_file():
        active = []
        for raw in cfg_path.read_text(encoding="utf-8", errors="replace").splitlines():
            line = raw.split("#", 1)[0].strip()
            if not line:
                continue
            parts = line.split(None, 1)
            key = parts[0].lower()
            val = parts[1].strip() if len(parts) > 1 else ""
            if key == "host":
                for e in active:
                    if e["alias"] and "*" not in e["alias"] and "?" not in e["alias"]:
                        config_hosts.append(e)
                active = [{"alias": a, "hostname": "", "user": "", "port": ""} for a in val.split()]
            elif active and key in ("hostname", "user", "port"):
                for e in active:
                    e[key] = val
        for e in active:
            if e["alias"] and "*" not in e["alias"] and "?" not in e["alias"]:
                config_hosts.append(e)

    known_lan = []
    kh_path = ssh_dir / "known_hosts"
    if kh_path.is_file():
        seen = set()
        for raw in kh_path.read_text(encoding="utf-8", errors="replace").splitlines():
            s = raw.strip()
            if not s or s.startswith("#") or s.startswith("|"):
                continue
            field = s.split()[0]
            for item in field.split(","):
                if item.startswith("[") and "]" in item:
                    item = item[1 : item.index("]")]
                is_lan = item.startswith(("192.168.", "10.")) or item.endswith(".local")
                if not is_lan and item.startswith("172."):
                    try:
                        oct2 = int(item.split(".")[1])
                        is_lan = 16 <= oct2 <= 31
                    except Exception:
                        pass
                if is_lan and item not in seen and len(known_lan) < 24:
                    seen.add(item)
                    known_lan.append(item)

    pub_keys = sorted(p.name for p in ssh_dir.glob("*.pub")) if ssh_dir.is_dir() else []
    return {
        "config_hosts": config_hosts,
        "known_lan_hosts": known_lan,
        "pub_keys": pub_keys,
    }


def _http_json(method: str, url: str, body: Optional[bytes] = None, timeout: float = 3.0) -> Optional[dict]:
    req = urllib.request.Request(url, data=body, method=method)
    if body is not None:
        req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode("utf-8", errors="replace"))
    except Exception:
        return None


def build_mcp_server(device: OmniKVMDevice) -> MCPServer:
    mcp = MCPServer("omnikvm-one")

    @mcp.tool()
    def kvm_screenshot(max_width: int = 1280) -> MCPImage:
        """
        Capture Target B's live HDMI screen (MS2130 USB 3.0) as a PNG image.
        All mouse coordinates (0.0..1.0) remain normalized regardless of max_width.
        Pass max_width=1920 for native 1080p or 1280 (default) for faster AI vision.
        """
        w = max_width if (max_width and max_width > 0) else None
        return MCPImage(data=device.screenshot_bytes("PNG", max_width=w), format="png")

    @mcp.tool()
    def kvm_status() -> dict:
        """Read OmniKVM-One Rev 4.0 live state: mode, COM port, Target B VBUS/power, HID readiness, KB LEDs, sync status, and RTT latency."""
        return device.get_status()

    @mcp.tool()
    def kvm_mouse_move(x: float, y: float) -> dict:
        """Move Target B's hardware mouse cursor to normalized coordinates (x in 0.0..1.0, y in 0.0..1.0)."""
        return device.mouse_move(x, y)

    @mcp.tool()
    def kvm_mouse_click(
        x: float,
        y: float,
        button: Literal["left", "right", "middle"] = "left",
        double: bool = False,
    ) -> dict:
        """Click Target B's screen at normalized coordinates (0.0..1.0). Works in BIOS, login screens, Linux, Windows, macOS."""
        return device.mouse_click(x, y, button=button, double=double)

    @mcp.tool()
    def kvm_mouse_drag(
        x1: float,
        y1: float,
        x2: float,
        y2: float,
        button: Literal["left", "right", "middle"] = "left",
        steps: int = 12,
    ) -> dict:
        """Click and drag from (x1, y1) to (x2, y2) in normalized coordinates (0.0..1.0) for moving windows, sliders, or selecting text."""
        return device.mouse_drag(x1, y1, x2, y2, button=button, steps=steps)

    @mcp.tool()
    def kvm_mouse_scroll(x: float, y: float, delta: int) -> dict:
        """Scroll the mouse wheel at normalized coordinates (positive=up, negative=down, typical +/-3)."""
        return device.mouse_scroll(x, y, delta)

    @mcp.tool()
    def kvm_type_text(text: str, press_enter: bool = False, delay_ms: int = 12) -> dict:
        """Type ASCII text on Target B via hardware USB HID keyboard (driverless, zero software on Target B)."""
        return device.type_text(text, press_enter=press_enter, delay_ms=delay_ms)

    @mcp.tool()
    def kvm_key_press(combo: str, hold_ms: int = 35) -> dict:
        """Press a single key or shortcut combo on Target B (e.g. 'Enter', 'F2', 'F12', 'Del', 'Win', 'Alt+Tab', 'Ctrl+Alt+Del', 'Win+R')."""
        return device.key_press(combo, hold_ms=hold_ms)

    @mcp.tool()
    def kvm_hid_reset() -> dict:
        """Emergency release all pressed keyboard keys and mouse buttons on Target B."""
        return device.hid_reset()

    @mcp.tool()
    def kvm_atx_power(
        action: Literal["power", "force_off", "reset"],
        ms: Optional[int] = None,
    ) -> dict:
        """Control Target B's physical motherboard power/reset header via isolated EL357N optocouplers ('power'=300ms, 'reset'=300ms, 'force_off'=5000ms)."""
        return device.atx_power(action, ms=ms)

    @mcp.tool()
    def kvm_sync_get_config() -> dict:
        """
        Inspect OmniKVM bidirectional clipboard/file sync configuration, live connection state,
        paths to sync agent binaries/scripts, AND auto-discovered existing ~/.ssh/config aliases,
        known_hosts LAN IPs, and *.pub keys (so you can reuse existing SSH without breaking it).
        """
        base = _bridge_base_url(device)
        res = _http_json("GET", f"{base}/api/sync_config")
        if res and res.get("ok"):
            return res
        sw_dir = Path(__file__).resolve().parent
        build_dir = sw_dir.parent / "native_app" / "build"
        return {
            "ok": True,
            "native_bridge_running": False,
            "paths": {
                "sync_agent_py": str(sw_dir / "omnikvm_sync_agent.py"),
                "target_agent_exe": str(build_dir / "OmniKVMTargetAgent.exe") if (build_dir / "OmniKVMTargetAgent.exe").exists() else "",
                "ini_path": str(build_dir / "omnikvm_sync.ini"),
            },
            "ssh_discovery": _discover_local_ssh_fallback(),
        }

    @mcp.tool()
    def kvm_sync_set_config(
        enabled: bool = True,
        mode: Literal["ssh", "tcp", "off"] = "ssh",
        ssh_target: str = "",
        remote_agent: str = "~/.local/bin/omnikvm_sync_agent.py",
        tcp_host: str = "",
        tcp_port: int = 8766,
        token: str = "omnikvm",
        max_auto_pull_mb: int = 100,
    ) -> dict:
        """
        Hot-update OmniKVMNative.exe bidirectional clipboard & file sync configuration and persist
        to omnikvm_sync.ini (no restart needed). Use mode='ssh' (ssh_target can be an existing
        ~/.ssh/config alias or user@ip), mode='tcp' (for Windows OmniKVMTargetAgent.exe), or mode='off'.
        """
        base = _bridge_base_url(device)
        payload = json.dumps({
            "enabled": enabled,
            "mode": mode,
            "ssh_target": ssh_target,
            "remote_agent": remote_agent,
            "tcp_host": tcp_host,
            "tcp_port": tcp_port,
            "token": token,
            "max_auto_pull_mb": max_auto_pull_mb,
        }).encode("utf-8")
        res = _http_json("POST", f"{base}/api/sync_config", body=payload)
        if res is not None:
            return res
        return {"ok": False, "error": "OmniKVMNative.exe bridge (127.0.0.1:8765) is not running"}

    @mcp.tool()
    def kvm_sync_push_file(local_path: str) -> dict:
        """Push a local file on Host A directly to Target B's Desktop over the active OmniKVM sync channel."""
        if not os.path.isfile(local_path):
            return {"ok": False, "error": f"File not found: {local_path}"}
        base = _bridge_base_url(device)
        res = _http_json("POST", f"{base}/api/sync_push_file", body=local_path.encode("utf-8"))
        if res is not None:
            return res
        return {"ok": False, "error": "OmniKVMNative.exe bridge (127.0.0.1:8765) is not running"}

    @mcp.tool()
    def kvm_net_share(enabled: bool) -> dict:
        """Legacy Rev 3.0 tool (no-op on Rev 4.0 Pocket hardware; kept for compatibility)."""
        return device.net_share(enabled)

    @mcp.tool()
    def kvm_ms2130_power(enabled: bool) -> dict:
        """Legacy Rev 3.0 tool (no-op on Rev 4.0 Pocket hardware; kept for compatibility)."""
        return device.ms2130_power(enabled)

    return mcp


def main():
    parser = argparse.ArgumentParser(description="OmniKVM-One Rev 4.0 Standard MCP Server")
    parser.add_argument("--demo", action="store_true", help="Use virtual Target B simulator")
    parser.add_argument("--port", type=str, default="auto", help="CH32V203 CDC serial port (default: auto-detect)")
    parser.add_argument("--url", type=str, default="auto", help="Optional local native/web bridge URL (default: auto fallback to http://127.0.0.1:8765 if COM port busy)")
    parser.add_argument("--video", type=int, default=None, help="Optional OpenCV UVC camera index")
    args = parser.parse_args()

    dev = OmniKVMDevice.create(demo=args.demo, port=args.port, video_index=args.video, remote_url=args.url)
    build_mcp_server(dev).run(transport="stdio")


if __name__ == "__main__":
    main()
