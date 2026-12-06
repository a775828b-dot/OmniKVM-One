"""
Unified OmniKVM-One Rev 4.0 Device Abstraction:
  - SerialBackend: Real CH32V203C8T6 Rev 4.0 USB CDC control (sub-2ms HID + ATX)
    with auto-reconnect and lazy FFmpeg MS2130 UVC screenshot capture.
  - RemoteBackend: Transparent HTTP bridge to a running local web_app.py instance so
    AI MCP agents and the Browser 60fps UVC console share COM3 + MS2130 simultaneously
    with zero port/camera lock conflicts.
  - SimulatorBackend: Interactive virtual Target B desktop (1280x720) for offline tests.
"""

from __future__ import annotations

import io
import json
import threading
import time
import urllib.error
import urllib.request
import zlib
from dataclasses import dataclass
from typing import Any, Dict, List, Optional, Tuple
from PIL import Image, ImageDraw, ImageFont

from .protocol import (
    build_json_line,
    norm_to_hid_abs,
    parse_key_combo,
    text_to_hid_reports,
)
from .video import FFmpegVideoCapture, find_ms2130_video_device


@dataclass
class DeviceStatus:
    mode: str = "demo"
    board: str = "OmniKVM-One-Rev3"
    fw: str = "3.0.0-sim"
    serial_port: Optional[str] = None
    video_device: Optional[str] = None
    video_width: int = 1280
    video_height: int = 720
    target_power: bool = True
    vbus_b: bool = True
    hid_ready: bool = True
    kb_leds: int = 0
    ms2130_powered: bool = True
    ms_flash_mode: bool = False
    net_enabled: bool = False
    audio_enabled: bool = True
    last_rtt_ms: float = 0.0
    last_action: str = "Ready (Rev 3.0 All-in-One)"

    def to_dict(self) -> Dict[str, Any]:
        return {
            "mode": self.mode,
            "board": self.board,
            "fw": self.fw,
            "serial_port": self.serial_port,
            "video_device": self.video_device,
            "video_resolution": f"{self.video_width}x{self.video_height}",
            "target_power": self.target_power,
            "vbus_b": self.vbus_b,
            "hid_ready": self.hid_ready,
            "kb_leds": self.kb_leds,
            "ms2130_powered": self.ms2130_powered,
            "ms_flash_mode": self.ms_flash_mode,
            "net_enabled": self.net_enabled,
            "audio_enabled": self.audio_enabled,
            "last_rtt_ms": round(self.last_rtt_ms, 2),
            "last_action": self.last_action,
        }


def find_omnikvm_port() -> Optional[str]:
    """Auto-detect OmniKVM-One Rev 4.0 CH32V203 USB CDC port (VID=1A86, PID=FE0C / OMNIKVM)."""
    try:
        import serial.tools.list_ports
        ports = list(serial.tools.list_ports.comports())
    except Exception:
        return None
    for p in ports:
        blob = f"{p.description} {p.hwid} {p.serial_number or ''}".upper()
        if "1A86:FE0C" in blob or "OMNIKVM" in blob:
            return p.device
    return None


def _probe_local_web_console(base_url: str = "http://127.0.0.1:8765", timeout: float = 0.6) -> bool:
    try:
        with urllib.request.urlopen(f"{base_url.rstrip('/')}/api/status", timeout=timeout) as resp:
            if resp.status == 200:
                data = json.loads(resp.read().decode("utf-8", errors="ignore"))
                return bool(data.get("ok"))
    except Exception:
        return False
    return False


class SimulatorBackend:
    """Rich interactive virtual Target B desktop + simulated W25Q16 SPI Flash for zero-hardware testing."""

    def __init__(self, width: int = 1280, height: int = 720):
        self.width = width
        self.height = height
        self.status = DeviceStatus(mode="demo", fw="3.0.0-sim", video_width=width, video_height=height)
        self.cursor_x = 0.5
        self.cursor_y = 0.5
        self.mouse_buttons = 0
        self.typed_lines: List[str] = [
            "C:\\Users\\TargetB> echo OmniKVM-One Rev4 Ready",
            "OmniKVM-One Rev4 Ready",
            "C:\\Users\\TargetB> ",
        ]
        self.clicks: List[Tuple[int, int, str]] = []
        self.boot_screen_until = 0.0
        self._sim_flash = bytearray(b"\xFF" * (128 * 1024))
        self._lock = threading.Lock()

    def send_command(self, payload: dict) -> dict:
        with self._lock:
            cmd = payload.get("cmd")
            if cmd == "ping":
                return {"ok": True, "pong": True, "fw": self.status.fw, "clk": "sim"}
            if cmd == "status":
                return {"ok": True, **self.status.to_dict()}
            if cmd == "mouse_abs":
                self.cursor_x = max(0.0, min(1.0, payload.get("x", 16384) / 32767.0))
                self.cursor_y = max(0.0, min(1.0, payload.get("y", 16384) / 32767.0))
                btn = int(payload.get("buttons", 0))
                whl = int(payload.get("wheel", 0))
                px, py = int(self.cursor_x * self.width), int(self.cursor_y * self.height)
                if btn and not self.mouse_buttons:
                    bname = "L" if (btn & 1) else ("R" if (btn & 2) else "M")
                    self.clicks = (self.clicks + [(px, py, bname)])[-8:]
                self.mouse_buttons = btn
                action = f"scroll({whl})" if whl else (f"drag({btn})" if btn else "move")
                self.status.last_action = f"{action} @ ({px},{py})"
                return {"ok": True, "hid_sent": True}
            if cmd == "mouse_click":
                self.cursor_x = max(0.0, min(1.0, payload.get("x", 16384) / 32767.0))
                self.cursor_y = max(0.0, min(1.0, payload.get("y", 16384) / 32767.0))
                px, py = int(self.cursor_x * self.width), int(self.cursor_y * self.height)
                btn_name = {1: "L", 2: "R", 3: "M"}.get(payload.get("button", 1), "L")
                self.clicks = (self.clicks + [(px, py, btn_name)])[-8:]
                self.status.last_action = f"click({btn_name}) @ ({px},{py})"
                return {"ok": True, "hid_sent": True}
            if cmd == "key_report":
                mod = payload.get("mod", 0)
                keys = payload.get("keys", [])
                ch = self._decode_key(mod, keys[0] if keys else 0)
                if ch == "\n":
                    self.typed_lines.append("C:\\Users\\TargetB> ")
                elif ch == "\b":
                    if len(self.typed_lines[-1]) > len("C:\\Users\\TargetB> "):
                        self.typed_lines[-1] = self.typed_lines[-1][:-1]
                elif ch:
                    self.typed_lines[-1] += ch
                self.typed_lines = self.typed_lines[-10:]
                self.status.last_action = f"key(mod={mod}, k={keys[0] if keys else 0})"
                return {"ok": True, "hid_sent": True}
            if cmd == "key_release":
                return {"ok": True, "hid_sent": True}
            if cmd == "hid_reset":
                self.mouse_buttons = 0
                self.status.last_action = "hid_reset"
                return {"ok": True}
            if cmd == "atx":
                act = payload.get("action")
                if act == "power":
                    self.status.target_power = not self.status.target_power
                    if self.status.target_power:
                        self.boot_screen_until = time.time() + 2.5
                elif act == "force_off":
                    self.status.target_power = False
                elif act == "reset":
                    self.status.target_power = True
                    self.boot_screen_until = time.time() + 2.5
                self.status.last_action = f"atx({act}) -> power={self.status.target_power}"
                return {"ok": True, "atx": act, "target_power": self.status.target_power}
            if cmd == "net":
                self.status.net_enabled = bool(payload.get("enabled", False))
                self.status.last_action = f"net_enabled -> {self.status.net_enabled}"
                return {"ok": True, **self.status.to_dict()}
            if cmd == "ms_power":
                self.status.ms2130_powered = bool(payload.get("enabled", True))
                self.status.ms_flash_mode = False
                self.status.last_action = f"ms2130_powered -> {self.status.ms2130_powered}"
                return {"ok": True, **self.status.to_dict()}
            if cmd == "ms_flash_begin":
                self.status.ms2130_powered = False
                self.status.ms_flash_mode = True
                self.status.last_action = "ms_flash_begin (W25Q16 muxed)"
                return {"ok": True, "jedec_id": "0xEF4015"}
            if cmd == "ms_flash_erase":
                if not self.status.ms_flash_mode:
                    return {"ok": False, "error": "not in flash mode"}
                addr = int(payload.get("addr", 0))
                self._sim_flash[addr:addr + 4096] = b"\xFF" * 4096
                return {"ok": True, "erased": addr}
            if cmd == "ms_flash_write":
                if not self.status.ms_flash_mode:
                    return {"ok": False, "error": "not in flash mode"}
                addr = int(payload.get("addr", 0))
                raw = bytes.fromhex(payload.get("hex", ""))
                self._sim_flash[addr:addr + len(raw)] = raw
                return {"ok": True, "written": len(raw)}
            if cmd == "ms_flash_verify":
                if not self.status.ms_flash_mode:
                    return {"ok": False, "error": "not in flash mode"}
                length = int(payload.get("len", 0))
                crc = zlib.crc32(self._sim_flash[:length]) & 0xFFFFFFFF
                return {"ok": True, "crc32": f"0x{crc:08X}"}
            if cmd == "ms_flash_end":
                self.status.ms_flash_mode = False
                self.status.ms2130_powered = True
                self.status.last_action = "MS2130 Flash verified & booted!"
                return {"ok": True, **self.status.to_dict()}
            return {"ok": False, "error": f"unknown cmd {cmd}"}

    @staticmethod
    def _decode_key(mod: int, code: int) -> str:
        shift = bool(mod & 0x22)
        if 0x04 <= code <= 0x1D:
            c = chr(ord("a") + (code - 0x04))
            return c.upper() if shift else c
        nums, snums = "1234567890", "!@#$%^&*()"
        if 0x1E <= code <= 0x27:
            return (snums if shift else nums)[code - 0x1E]
        mapping = {
            0x28: "\n", 0x2A: "\b", 0x2C: " ",
            0x2D: "_" if shift else "-", 0x2E: "+" if shift else "=",
            0x36: "<" if shift else ",", 0x37: ">" if shift else ".",
            0x38: "?" if shift else "/", 0x33: ":" if shift else ";",
        }
        return mapping.get(code, "")

    def capture_frame(self) -> Image.Image:
        with self._lock:
            img = Image.new("RGB", (self.width, self.height), (15, 20, 30))
            d = ImageDraw.Draw(img)
            try:
                font_lg = ImageFont.truetype("C:/Windows/Fonts/consolab.ttf", 26)
                font_md = ImageFont.truetype("C:/Windows/Fonts/consola.ttf", 20)
                font_sm = ImageFont.truetype("C:/Windows/Fonts/consola.ttf", 15)
            except Exception:
                font_lg = font_md = font_sm = ImageFont.load_default()

            if not self.status.ms2130_powered or self.status.ms_flash_mode:
                d.text((self.width // 2 - 260, self.height // 2 - 16), "MS2130 VIDEO PAUSED", fill=(250, 204, 21), font=font_md)
                return img

            if not self.status.target_power:
                d.text((self.width // 2 - 210, self.height // 2 - 24), "NO HDMI SIGNAL (Target B Powered OFF)", fill=(148, 163, 184), font=font_md)
                return img

            if time.time() < self.boot_screen_until:
                d.rectangle([0, 0, self.width, self.height], fill=(8, 12, 24))
                d.text((70, 70), "AMERICAN MEGATRENDS UEFI BIOS  [OmniKVM-One]", fill=(96, 165, 250), font=font_lg)
                d.text((70, 130), "USB Devices: Direct CH32V203 Boot HID Keyboard & Mouse", fill=(226, 232, 240), font=font_md)
                return img

            d.rectangle([0, 0, self.width, 44], fill=(22, 30, 46))
            d.text((20, 12), "TARGET B DESKTOP  [OmniKVM-One Simulation]", fill=(226, 232, 240), font=font_md)
            d.rounded_rectangle([70, 90, 920, 560], radius=12, fill=(10, 14, 22), outline=(59, 130, 246), width=2)
            for idx, line in enumerate(self.typed_lines):
                d.text((92, 145 + idx * 36), line, fill=(74, 222, 128), font=font_md)

            for cx, cy, bname in self.clicks[-3:]:
                d.ellipse([cx - 10, cy - 10, cx + 10, cy + 10], outline=(251, 146, 60), width=2)
                d.text((cx + 12, cy - 8), bname, fill=(251, 146, 60), font=font_sm)

            mx, my = int(self.cursor_x * self.width), int(self.cursor_y * self.height)
            poly = [(mx, my), (mx, my + 24), (mx + 7, my + 18), (mx + 14, my + 27), (mx + 18, my + 24), (mx + 11, my + 15), (mx + 19, my + 14)]
            d.polygon(poly, fill=(255, 255, 255), outline=(15, 23, 42))
            return img

    def release_video(self) -> None:
        pass

    def close(self) -> None:
        pass


class SerialBackend:
    """Real Hardware Backend communicating with OmniKVM-One Rev 4.0 CH32V203C8T6 USB CDC."""

    def __init__(
        self,
        port: str,
        baudrate: int = 115200,
        video_index: Optional[int] = None,
        video_device: Optional[str] = None,
    ):
        self.port_name = port
        self.baudrate = baudrate
        self._lock = threading.Lock()
        self._ser = None
        self.video_index = video_index
        self._cv_cap = None
        detected_vid = video_device or find_ms2130_video_device()
        self._ff_cap = FFmpegVideoCapture(device_name=detected_vid, width=1920, height=1080, fps=60, idle_timeout=15.0)
        self.status = DeviceStatus(
            mode="hardware",
            board="OmniKVM-One-Rev4",
            fw="4.0.0-ch32v203",
            serial_port=port,
            video_device=detected_vid,
            video_width=1920,
            video_height=1080,
            last_action=f"Connected to {port}",
        )
        self._open_serial()
        self._try_open_cv_video()
        try:
            self.send_command({"cmd": "status"})
        except Exception:
            pass

    def _open_serial(self) -> None:
        import serial
        if self._ser is not None:
            try:
                self._ser.close()
            except Exception:
                pass
        self._ser = serial.Serial(self.port_name, baudrate=self.baudrate, timeout=1.5, write_timeout=1.0)
        self._ser.reset_input_buffer()

    def _try_open_cv_video(self) -> None:
        if self.video_index is None:
            return
        try:
            import cv2
            backend = getattr(cv2, "CAP_MSMF", 0)
            cap = cv2.VideoCapture(self.video_index, backend) if backend else cv2.VideoCapture(self.video_index)
            cap.set(cv2.CAP_PROP_FRAME_WIDTH, 1920)
            cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 1080)
            cap.set(cv2.CAP_PROP_FPS, 60)
            if cap.isOpened():
                self._cv_cap = cap
                self.status.video_width = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH) or 1920)
                self.status.video_height = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT) or 1080)
        except Exception:
            self._cv_cap = None

    def _reconnect_locked(self) -> bool:
        try:
            new_port = find_omnikvm_port() or self.port_name
            self.port_name = new_port
            self.status.serial_port = new_port
            self._open_serial()
            return True
        except Exception:
            return False

    def send_command(self, payload: dict) -> dict:
        line = build_json_line(payload)
        with self._lock:
            last_err = ""
            for attempt in range(2):
                try:
                    if self._ser is None or not self._ser.is_open:
                        if not self._reconnect_locked():
                            return {"ok": False, "error": f"serial disconnected ({self.port_name})"}
                    t0 = time.perf_counter()
                    self._ser.write(line)
                    raw = self._ser.readline().decode("utf-8", errors="ignore").strip()
                    self.status.last_rtt_ms = (time.perf_counter() - t0) * 1000.0
                    if not raw:
                        return {"ok": False, "error": "serial timeout"}
                    resp = json.loads(raw)
                    for k in ("board", "target_power", "vbus_b", "hid_ready", "kb_leds", "net_enabled", "ms2130_powered", "ms_flash_mode", "fw"):
                        if k in resp:
                            setattr(self.status, k, resp[k])
                    cmd_name = payload.get("cmd", "")
                    if cmd_name not in ("status", "ping"):
                        self.status.last_action = f"{cmd_name} -> {'OK' if resp.get('ok') else 'ERR'}"
                    if cmd_name == "status":
                        merged = self.status.to_dict()
                        merged.update(resp)
                        return merged
                    return resp
                except json.JSONDecodeError:
                    return {"ok": False, "raw": raw}
                except Exception as e:
                    last_err = str(e)
                    if attempt == 0:
                        time.sleep(0.05)
                        self._reconnect_locked()
            return {"ok": False, "error": f"serial error: {last_err}"}

    def capture_frame(self) -> Image.Image:
        if self._cv_cap is not None:
            ok, frame = self._cv_cap.read()
            if ok:
                import cv2
                return Image.fromarray(cv2.cvtColor(frame, cv2.COLOR_BGR2RGB))

        img = self._ff_cap.grab_image(timeout=2.5)
        if img is not None:
            self.status.video_width, self.status.video_height = img.size
            return img

        # Informative fallback if browser UVC currently holds the camera
        img = Image.new("RGB", (1280, 720), (15, 20, 30))
        d = ImageDraw.Draw(img)
        d.text((60, 300), f"OmniKVM-One Rev 4.0 Hardware Online ({self.port_name})", fill=(74, 222, 128))
        d.text((60, 340), f"MS2130 Device: {self._ff_cap.active_device_name or 'Not detected'}", fill=(226, 232, 240))
        if self._ff_cap.last_error:
            d.text((60, 380), f"Camera note: {self._ff_cap.last_error[:90]}", fill=(250, 204, 21))
        return img

    def release_video(self) -> None:
        self._ff_cap.release()

    def close(self) -> None:
        self._ff_cap.release()
        if self._cv_cap is not None:
            self._cv_cap.release()
        if self._ser is not None:
            try:
                self._ser.close()
            except Exception:
                pass


class RemoteBackend:
    """HTTP bridge to a running local OmniKVM Web Console (avoids COM3/UVC lock conflicts)."""

    def __init__(self, base_url: str = "http://127.0.0.1:8765"):
        self.base_url = base_url.rstrip("/")
        self.status = DeviceStatus(mode="remote", board="OmniKVM-One-Rev4", last_action=f"Bridged via {self.base_url}")
        try:
            self.send_command({"cmd": "status"})
        except Exception:
            pass

    def _http_json(self, path: str, body: Optional[dict] = None, timeout: float = 4.0) -> dict:
        url = f"{self.base_url}{path}"
        if body is None:
            req = urllib.request.Request(url, method="GET")
        else:
            req = urllib.request.Request(
                url,
                data=json.dumps(body).encode("utf-8"),
                headers={"Content-Type": "application/json"},
                method="POST",
            )
        t0 = time.perf_counter()
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            data = json.loads(resp.read().decode("utf-8", errors="ignore"))
            self.status.last_rtt_ms = (time.perf_counter() - t0) * 1000.0
            return data

    def send_command(self, payload: dict) -> dict:
        cmd = payload.get("cmd")
        try:
            if cmd == "status":
                resp = self._http_json("/api/status")
            else:
                resp = self._http_json("/api/cmd", payload)
            for k in ("board", "fw", "serial_port", "target_power", "vbus_b", "hid_ready", "kb_leds"):
                if k in resp:
                    setattr(self.status, k, resp[k])
            return resp
        except Exception as e:
            return {"ok": False, "error": f"remote bridge error: {e}"}

    def capture_frame(self) -> Image.Image:
        url = f"{self.base_url}/api/screenshot.png"
        with urllib.request.urlopen(url, timeout=5.0) as resp:
            raw = resp.read()
        img = Image.open(io.BytesIO(raw))
        img.load()
        return img.convert("RGB")

    def release_video(self) -> None:
        pass

    def close(self) -> None:
        pass


class OmniKVMDevice:
    """High-level API used by Web Console, AI MCP Server, and CLI utilities."""

    def __init__(self, backend: Any):
        self.backend = backend

    @classmethod
    def create(
        cls,
        demo: bool = True,
        port: Optional[str] = None,
        video_index: Optional[int] = None,
        remote_url: Optional[str] = None,
    ) -> "OmniKVMDevice":
        if demo:
            return cls(SimulatorBackend())

        if remote_url and remote_url != "auto":
            return cls(RemoteBackend(remote_url))

        resolved_port = find_omnikvm_port() if (port in (None, "", "auto")) else port
        if resolved_port:
            try:
                return cls(SerialBackend(port=resolved_port, video_index=video_index))
            except Exception:
                # If COMx is already held by a running local web_app.py, bridge seamlessly!
                if remote_url in (None, "auto") and _probe_local_web_console("http://127.0.0.1:8765"):
                    return cls(RemoteBackend("http://127.0.0.1:8765"))
                raise

        if remote_url in (None, "auto") and _probe_local_web_console("http://127.0.0.1:8765"):
            return cls(RemoteBackend("http://127.0.0.1:8765"))
        return cls(SimulatorBackend())

    def ping(self) -> dict:
        return self.backend.send_command({"cmd": "ping"})

    def get_status(self) -> dict:
        return self.backend.send_command({"cmd": "status"})

    def raw_command(self, payload: dict) -> dict:
        return self.backend.send_command(payload)

    def release_video(self) -> None:
        if hasattr(self.backend, "release_video"):
            self.backend.release_video()

    def screenshot_bytes(self, fmt: str = "PNG", max_width: Optional[int] = None) -> bytes:
        img = self.backend.capture_frame()
        if max_width and img.width > max_width:
            ratio = max_width / float(img.width)
            new_h = max(1, int(round(img.height * ratio)))
            img = img.resize((max_width, new_h), Image.Resampling.LANCZOS)
        buf = io.BytesIO()
        if fmt.upper() == "JPEG":
            img.save(buf, format="JPEG", quality=85)
        else:
            img.save(buf, format="PNG")
        return buf.getvalue()

    def mouse_state(self, x_norm: float, y_norm: float, buttons: int = 0, wheel: int = 0) -> dict:
        ix, iy = norm_to_hid_abs(x_norm, y_norm)
        return self.backend.send_command({
            "cmd": "mouse_abs",
            "x": ix,
            "y": iy,
            "buttons": int(buttons) & 0x07,
            "wheel": max(-127, min(127, int(wheel))),
        })

    def mouse_move(self, x_norm: float, y_norm: float) -> dict:
        return self.mouse_state(x_norm, y_norm, buttons=0, wheel=0)

    def mouse_click(self, x_norm: float, y_norm: float, button: str = "left", double: bool = False) -> dict:
        btn_id = {"left": 1, "right": 2, "middle": 3}.get(button.lower(), 1)
        ix, iy = norm_to_hid_abs(x_norm, y_norm)
        return self.backend.send_command({"cmd": "mouse_click", "x": ix, "y": iy, "button": btn_id, "double": double})

    def mouse_drag(
        self,
        x1: float,
        y1: float,
        x2: float,
        y2: float,
        button: str = "left",
        steps: int = 12,
        step_delay_ms: int = 12,
    ) -> dict:
        mask = {"left": 1, "right": 2, "middle": 4}.get(button.lower(), 1)
        steps = max(2, min(60, int(steps)))
        self.mouse_state(x1, y1, buttons=0)
        time.sleep(0.015)
        self.mouse_state(x1, y1, buttons=mask)
        time.sleep(0.025)
        for i in range(1, steps + 1):
            t = i / float(steps)
            self.mouse_state(x1 + (x2 - x1) * t, y1 + (y2 - y1) * t, buttons=mask)
            if step_delay_ms > 0:
                time.sleep(step_delay_ms / 1000.0)
        res = self.mouse_state(x2, y2, buttons=0)
        return {"ok": bool(res.get("ok", True)), "dragged": True}

    def mouse_scroll(self, x_norm: float, y_norm: float, delta: int) -> dict:
        return self.mouse_state(x_norm, y_norm, buttons=0, wheel=delta)

    def key_report(self, mod: int, keys: List[int]) -> dict:
        padded = [int(k) & 0xFF for k in (keys + [0] * 6)[:6]]
        return self.backend.send_command({"cmd": "key_report", "mod": int(mod) & 0xFF, "keys": padded})

    def key_release(self) -> dict:
        return self.backend.send_command({"cmd": "key_release"})

    def hid_reset(self) -> dict:
        return self.backend.send_command({"cmd": "hid_reset"})

    def key_press(self, combo: str, hold_ms: int = 30) -> dict:
        mod, keys = parse_key_combo(combo)
        padded = (keys + [0] * 6)[:6]
        res = self.backend.send_command({"cmd": "key_report", "mod": mod, "keys": padded})
        if hold_ms > 0 and getattr(self.backend, "status", None) and self.backend.status.mode != "demo":
            time.sleep(hold_ms / 1000.0)
        self.backend.send_command({"cmd": "key_release"})
        return res

    def type_text(self, text: str, press_enter: bool = False, delay_ms: int = 10) -> dict:
        reports = text_to_hid_reports(text + ("\n" if press_enter else ""))
        is_hw = getattr(self.backend, "status", None) and self.backend.status.mode != "demo"
        for mod, keys in reports:
            self.backend.send_command({"cmd": "key_report", "mod": mod, "keys": keys})
            if is_hw and delay_ms > 0:
                time.sleep(delay_ms / 1000.0)
            self.backend.send_command({"cmd": "key_release"})
            if is_hw and delay_ms > 0:
                time.sleep(delay_ms / 1000.0)
        return {"ok": True, "typed_chars": len(reports)}

    def atx_power(self, action: str, ms: Optional[int] = None) -> dict:
        if action not in ("power", "force_off", "reset"):
            raise ValueError("action must be 'power', 'force_off', or 'reset'")
        payload: Dict[str, Any] = {"cmd": "atx", "action": action}
        if ms is not None:
            payload["ms"] = int(ms)
        return self.backend.send_command(payload)

    def net_share(self, enabled: bool) -> dict:
        return self.backend.send_command({"cmd": "net", "enabled": bool(enabled)})

    def ms2130_power(self, enabled: bool) -> dict:
        return self.backend.send_command({"cmd": "ms_power", "enabled": bool(enabled)})

    def ms_flash_begin(self) -> dict:
        return self.backend.send_command({"cmd": "ms_flash_begin"})

    def ms_flash_end(self) -> dict:
        return self.backend.send_command({"cmd": "ms_flash_end"})
