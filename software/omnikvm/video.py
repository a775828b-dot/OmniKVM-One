"""
Low-latency MS2130 UVC Video Capture Engine for OmniKVM-One Rev 4.0.

Supports:
  - Auto-discovery of MS2130 DirectShow video device on Windows ("C1-1 USB3 Video",
    "USB Video", or any device matching VID 345F / 534D & PID 2130).
  - Persistent zero-reencode MJPEG pipe via FFmpeg (sub-5ms screenshot grab while warm).
  - Automatic MS2130 initial black-frame skip (~200ms on cold start).
  - Automatic idle release (default 15s) so the camera is never locked when you switch
    back to Browser native WebRTC/UVC preview.
"""

from __future__ import annotations

import io
import platform
import re
import shutil
import subprocess
import threading
import time
from typing import List, Optional, Tuple
from PIL import Image


def _list_windows_dshow_video_devices() -> List[Tuple[str, str]]:
    """Return list of (friendly_name, alternative_pnp_name) for DirectShow video devices."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return []
    try:
        res = subprocess.run(
            [ffmpeg, "-hide_banner", "-list_devices", "true", "-f", "dshow", "-i", "dummy"],
            capture_output=True,
            text=True,
            timeout=5,
        )
    except Exception:
        return []

    devices: List[Tuple[str, str]] = []
    lines = res.stderr.splitlines()
    for i, line in enumerate(lines):
        m = re.search(r'"([^"]+)"\s+\(video\)', line)
        if m:
            name = m.group(1)
            alt = ""
            if i + 1 < len(lines):
                m_alt = re.search(r'Alternative name\s+"([^"]+)"', lines[i + 1])
                if m_alt:
                    alt = m_alt.group(1)
            devices.append((name, alt))
    return devices


def find_ms2130_video_device() -> Optional[str]:
    """Auto-detect the onboard MS2130 capture card video device name."""
    if platform.system() != "Windows":
        return None
    devices = _list_windows_dshow_video_devices()
    # Priority 1: Exact MS2130 USB VID:PID in DirectShow PnP Alternative Name
    for name, alt in devices:
        low_alt = alt.lower()
        if ("vid_345f&pid_2130" in low_alt) or ("vid_534d&pid_2130" in low_alt):
            return name
    # Priority 2: Common MS2130 product strings
    for name, _ in devices:
        if re.search(r"C1-1 USB3|MS2130|USB3 Video|OCap|USB Video", name, re.IGNORECASE):
            return name
    return devices[0][0] if devices else None


class FFmpegVideoCapture:
    """On-demand persistent FFmpeg MJPEG grabber with automatic idle release."""

    def __init__(
        self,
        device_name: Optional[str] = None,
        width: int = 1920,
        height: int = 1080,
        fps: int = 60,
        idle_timeout: float = 15.0,
    ):
        self.device_name = device_name
        self.width = width
        self.height = height
        self.fps = fps
        self.idle_timeout = idle_timeout

        self._lock = threading.Lock()
        self._proc: Optional[subprocess.Popen] = None
        self._reader_thread: Optional[threading.Thread] = None
        self._stop_evt = threading.Event()
        self._frame_evt = threading.Event()
        self._latest_jpeg: Optional[bytes] = None
        self._frame_count: int = 0
        self._last_access: float = 0.0
        self._last_error: str = ""

    @property
    def active_device_name(self) -> Optional[str]:
        if not self.device_name:
            self.device_name = find_ms2130_video_device()
        return self.device_name

    @property
    def last_error(self) -> str:
        return self._last_error

    def _start_locked(self) -> bool:
        if self._proc is not None and self._proc.poll() is None:
            return True

        ffmpeg = shutil.which("ffmpeg")
        if not ffmpeg:
            self._last_error = "ffmpeg not found in PATH"
            return False

        dev = self.active_device_name
        if not dev:
            self._last_error = "MS2130 video device not detected"
            return False

        self._stop_evt.clear()
        self._frame_evt.clear()
        self._latest_jpeg = None
        self._frame_count = 0
        self._last_error = ""

        # Zero-reencode MJPEG stream from MS2130 USB3 -> lowest CPU & latency
        cmd = [
            ffmpeg,
            "-hide_banner",
            "-loglevel", "error",
            "-f", "dshow",
            "-rtbufsize", "64M",
            "-vcodec", "mjpeg",
            "-video_size", f"{self.width}x{self.height}",
            "-framerate", str(self.fps),
            "-i", f"video={dev}",
            "-c:v", "copy",
            "-f", "image2pipe",
            "-vcodec", "mjpeg",
            "pipe:1",
        ]
        try:
            self._proc = subprocess.Popen(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                bufsize=0,
            )
        except Exception as e:
            self._last_error = str(e)
            self._proc = None
            return False

        self._reader_thread = threading.Thread(
            target=self._reader_loop,
            args=(self._proc,),
            daemon=True,
            name="ms2130-mjpeg-reader",
        )
        self._reader_thread.start()
        return True

    def _reader_loop(self, proc: subprocess.Popen) -> None:
        buf = bytearray()
        stdout = proc.stdout
        if stdout is None:
            return
        try:
            while not self._stop_evt.is_set():
                if self.idle_timeout > 0 and self._last_access > 0:
                    if (time.monotonic() - self._last_access) > self.idle_timeout:
                        break
                chunk = stdout.read(65536)
                if not chunk:
                    break
                buf.extend(chunk)
                # Extract complete JPEG frames (SOI 0xFFD8 .. EOI 0xFFD9)
                while True:
                    soi = buf.find(b"\xff\xd8")
                    if soi < 0:
                        if len(buf) > 1024 * 1024:
                            buf.clear()
                        break
                    if soi > 0:
                        del buf[:soi]
                    eoi = buf.find(b"\xff\xd9", 2)
                    if eoi < 0:
                        break
                    frame = bytes(buf[: eoi + 2])
                    del buf[: eoi + 2]
                    self._frame_count += 1
                    # Skip initial MS2130 scaler warm-up blank frames (first ~6 frames are solid black)
                    if self._frame_count >= 8 or len(frame) > 25000:
                        self._latest_jpeg = frame
                        self._frame_evt.set()
        except Exception as e:
            self._last_error = str(e)
        finally:
            try:
                if proc.poll() is None:
                    proc.terminate()
                    proc.wait(timeout=1.5)
            except Exception:
                try:
                    proc.kill()
                except Exception:
                    pass
            try:
                if proc.stderr is not None:
                    err = proc.stderr.read().decode("utf-8", errors="ignore").strip()
                    if err:
                        self._last_error = err[-300:]
            except Exception:
                pass
            with self._lock:
                if self._proc is proc:
                    self._proc = None

    def grab_jpeg(self, timeout: float = 2.5) -> Optional[bytes]:
        """Return latest MJPEG frame bytes from MS2130, starting pipe lazily if needed."""
        with self._lock:
            self._last_access = time.monotonic()
            if self._latest_jpeg is not None and self._proc is not None and self._proc.poll() is None:
                return self._latest_jpeg
            if not self._start_locked():
                return None

        self._frame_evt.wait(timeout=timeout)
        with self._lock:
            self._last_access = time.monotonic()
            return self._latest_jpeg

    def grab_image(self, timeout: float = 2.5) -> Optional[Image.Image]:
        """Return latest MS2130 frame as a PIL RGB Image."""
        jpg = self.grab_jpeg(timeout=timeout)
        if not jpg:
            return None
        try:
            img = Image.open(io.BytesIO(jpg))
            img.load()
            return img.convert("RGB")
        except Exception as e:
            self._last_error = str(e)
            return None

    def release(self) -> None:
        """Immediately stop the FFmpeg pipe so another app (e.g. browser UVC) can open the camera."""
        self._stop_evt.set()
        with self._lock:
            proc = self._proc
            self._proc = None
            self._latest_jpeg = None
            self._frame_evt.clear()
        if proc is not None and proc.poll() is None:
            try:
                proc.terminate()
                proc.wait(timeout=1.5)
            except Exception:
                try:
                    proc.kill()
                except Exception:
                    pass
