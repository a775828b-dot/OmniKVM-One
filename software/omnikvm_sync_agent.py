#!/usr/bin/env python3
"""
OmniKVM-One Rev 4.0 — Universal Bidirectional Clipboard & File Transfer Agent

Runs on Target B (Linux Wayland/X11, macOS, or Windows) using Python 3 stdlib only.
Supports two transports over the exact same length-prefixed binary protocol:
  1. --stdio                  : Spawned over passwordless SSH by OmniKVMNative.exe
                                (zero open ports, SSH encrypted; default for Bazzite/Linux)
  2. --listen 0.0.0.0:8766    : Lightweight LAN TCP server with shared --token
                                (for Windows / macOS / Linux targets without SSH)

Protocol framing (little-endian):
  Header  : <II  (uint32 msg_type, uint32 payload_len)
  Payload : bytes[payload_len]

Message types:
  0x4F4B0001 MSG_TEXT_UTF8      : raw UTF-8 clipboard text (max 2 MiB)
  0x4F4B0002 MSG_FILE_BEGIN     : <H name_len + name_utf8 + <Q total_size + <I batch_id + <H idx + <H count
  0x4F4B0003 MSG_FILE_CHUNK     : raw bytes (64 KiB chunks)
  0x4F4B0004 MSG_FILE_END       : empty
  0x4F4B0005 MSG_FILE_OFFER     : <I batch_id + <H idx + <H count + <Q size + <H path_len + path_utf8 + <H name_len + name_utf8
  0x4F4B0006 MSG_FILE_PULL_REQ  : <I batch_id + <H idx + <H count + <H path_len + path_utf8
  0x4F4B0007 MSG_PING           : optional bytes
  0x4F4B0008 MSG_PONG           : UTF-8 target identity ("linux:hostname", "windows:hostname", ...)
  0x4F4B0009 MSG_AUTH           : UTF-8 token (required as first frame in --listen TCP mode)
  0x4F4B000A MSG_STATUS_NOTE    : UTF-8 status notification
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import os
import platform
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
from pathlib import Path
from typing import BinaryIO, List, Optional, Tuple

MSG_TEXT_UTF8 = 0x4F4B0001
MSG_FILE_BEGIN = 0x4F4B0002
MSG_FILE_CHUNK = 0x4F4B0003
MSG_FILE_END = 0x4F4B0004
MSG_FILE_OFFER = 0x4F4B0005
MSG_FILE_PULL_REQ = 0x4F4B0006
MSG_PING = 0x4F4B0007
MSG_PONG = 0x4F4B0008
MSG_AUTH = 0x4F4B0009
MSG_STATUS_NOTE = 0x4F4B000A

MAX_FRAME_LEN = 16 * 1024 * 1024
MAX_TEXT_LEN = 2 * 1024 * 1024
CHUNK_SIZE = 65536


def log_debug(enabled: bool, msg: str) -> None:
    if enabled:
        sys.stderr.write(f"[omnikvm-agent] {msg}\n")
        sys.stderr.flush()


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def safe_filename(name: str) -> str:
    # Normalize slashes and keep only basename
    name = name.replace("\\", "/").split("/")[-1].strip()
    # Replace control / illegal filename chars across OSes
    bad = '<>:"/\\|?*\x00'
    cleaned = "".join("_" if (ch in bad or ord(ch) < 32) else ch for ch in name).strip(" .")
    if not cleaned or cleaned in (".", ".."):
        cleaned = f"omnikvm_file_{int(time.time())}"
    return cleaned


def default_save_dir() -> Path:
    home = Path.home()
    for cand in (home / "Desktop", home / "桌面", home / "Downloads", home):
        if cand.exists() and cand.is_dir():
            return cand
    desktop = home / "Desktop"
    desktop.mkdir(parents=True, exist_ok=True)
    return desktop


def target_identity() -> bytes:
    sys_name = platform.system().lower()
    host = socket.gethostname() or "target"
    return f"{sys_name}:{host}".encode("utf-8", errors="replace")


# ---------------------------------------------------------------------------
# OS Clipboard Backends
# ---------------------------------------------------------------------------

class ClipboardBackend:
    def read_state(self) -> Tuple[Optional[str], Optional[bytes], Optional[List[str]]]:
        """Returns (kind, text_utf8, file_paths) where kind in {'text', 'files', None}."""
        return (None, None, None)

    def write_text(self, text_utf8: bytes) -> bool:
        return False

    def write_files(self, paths: List[str]) -> bool:
        return False


class LinuxWaylandClipboard(ClipboardBackend):
    def __init__(self, debug: bool = False) -> None:
        self.debug = debug
        self.env = self._build_env()
        self._has_wl = bool(shutil.which("wl-paste") and shutil.which("wl-copy"))
        self._has_xclip = bool(shutil.which("xclip"))

    def _build_env(self) -> dict:
        env = os.environ.copy()
        uid = os.getuid()
        runtime = env.get("XDG_RUNTIME_DIR") or f"/run/user/{uid}"
        env["XDG_RUNTIME_DIR"] = runtime
        if not env.get("DBUS_SESSION_BUS_ADDRESS"):
            bus = os.path.join(runtime, "bus")
            if os.path.exists(bus):
                env["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={bus}"
        # Always verify WAYLAND_DISPLAY socket actually exists
        wd = env.get("WAYLAND_DISPLAY", "")
        if not wd or not os.path.exists(os.path.join(runtime, wd)):
            found = ""
            try:
                for entry in sorted(os.listdir(runtime)):
                    if entry.startswith("wayland-") and not entry.endswith(".lock"):
                        found = entry
                        break
            except OSError:
                pass
            if found:
                env["WAYLAND_DISPLAY"] = found
        if not env.get("DISPLAY") and os.path.exists("/tmp/.X11-unix/X0"):
            env["DISPLAY"] = ":0"
        return env

    def _refresh_env_if_needed(self) -> None:
        runtime = self.env.get("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}")
        wd = self.env.get("WAYLAND_DISPLAY", "")
        if not wd or not os.path.exists(os.path.join(runtime, wd)):
            self.env = self._build_env()

    def _run_capture(self, cmd: List[str], timeout: float = 1.0) -> Optional[bytes]:
        try:
            r = subprocess.run(
                cmd,
                env=self.env,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                timeout=timeout,
                close_fds=True,
            )
            if r.returncode == 0:
                return r.stdout
        except Exception as exc:
            log_debug(self.debug, f"cmd {cmd} failed: {exc}")
        return None

    @staticmethod
    def _parse_uri_list(raw: bytes) -> List[str]:
        out: List[str] = []
        for line in raw.decode("utf-8", errors="replace").splitlines():
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            if line.lower().startswith("file://"):
                parsed = urllib.parse.urlparse(line)
                path = urllib.parse.unquote(parsed.path)
                if path and os.path.isfile(path):
                    out.append(path)
        return out

    def read_state(self) -> Tuple[Optional[str], Optional[bytes], Optional[List[str]]]:
        self._refresh_env_if_needed()
        if self._has_wl and self.env.get("WAYLAND_DISPLAY"):
            raw_types = self._run_capture(["wl-paste", "--list-types"], timeout=1.0)
            if raw_types is None:
                self.env = self._build_env()
                return (None, None, None)
            types = [t.strip() for t in raw_types.decode("utf-8", errors="replace").splitlines() if t.strip()]
            if not types:
                return (None, None, None)
            if "text/uri-list" in types:
                uris = self._run_capture(["wl-paste", "-n", "-t", "text/uri-list"], timeout=1.2)
                if uris:
                    paths = self._parse_uri_list(uris)
                    if paths:
                        return ("files", None, paths)
            text_mime = None
            for cand in ("text/plain;charset=utf-8", "UTF8_STRING", "text/plain"):
                if cand in types:
                    text_mime = cand
                    break
            if text_mime:
                data = self._run_capture(["wl-paste", "-n", "-t", text_mime], timeout=1.2)
                if data is not None and 0 < len(data) <= MAX_TEXT_LEN:
                    return ("text", data, None)
            return (None, None, None)

        if self._has_xclip and self.env.get("DISPLAY"):
            targets = self._run_capture(["xclip", "-selection", "clipboard", "-o", "-t", "TARGETS"], timeout=1.0)
            if targets and b"text/uri-list" in targets:
                uris = self._run_capture(["xclip", "-selection", "clipboard", "-o", "-t", "text/uri-list"], timeout=1.2)
                if uris:
                    paths = self._parse_uri_list(uris)
                    if paths:
                        return ("files", None, paths)
            data = self._run_capture(["xclip", "-selection", "clipboard", "-o"], timeout=1.0)
            if data is not None and 0 < len(data) <= MAX_TEXT_LEN:
                return ("text", data, None)
        return (None, None, None)

    def _spawn_copy(self, cmd: List[str], data: bytes) -> bool:
        self._refresh_env_if_needed()
        try:
            # CRITICAL: Redirect stdout/stderr to DEVNULL so wl-copy's forked daemon
            # NEVER inherits our SSH stdio pipe and never hangs the session!
            p = subprocess.Popen(
                cmd,
                env=self.env,
                stdin=subprocess.PIPE,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                close_fds=True,
                start_new_session=True,
            )
            assert p.stdin is not None
            p.stdin.write(data)
            p.stdin.close()
            try:
                p.wait(timeout=1.5)
            except subprocess.TimeoutExpired:
                pass
            return True
        except Exception as exc:
            log_debug(self.debug, f"copy {cmd} failed: {exc}")
            return False

    def write_text(self, text_utf8: bytes) -> bool:
        if self._has_wl and self.env.get("WAYLAND_DISPLAY"):
            return self._spawn_copy(["wl-copy", "--type", "text/plain;charset=utf-8"], text_utf8)
        if self._has_xclip and self.env.get("DISPLAY"):
            return self._spawn_copy(["xclip", "-selection", "clipboard", "-i"], text_utf8)
        return False

    def write_files(self, paths: List[str]) -> bool:
        if not paths:
            return False
        lines = []
        for p in paths:
            ap = os.path.abspath(p)
            lines.append("file://" + urllib.parse.quote(ap, safe="/"))
        payload = ("\r\n".join(lines) + "\r\n").encode("utf-8")
        if self._has_wl and self.env.get("WAYLAND_DISPLAY"):
            return self._spawn_copy(["wl-copy", "--type", "text/uri-list"], payload)
        if self._has_xclip and self.env.get("DISPLAY"):
            return self._spawn_copy(["xclip", "-selection", "clipboard", "-i", "-t", "text/uri-list"], payload)
        return False


class MacClipboard(ClipboardBackend):
    def read_state(self) -> Tuple[Optional[str], Optional[bytes], Optional[List[str]]]:
        try:
            r = subprocess.run(["pbpaste"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=1.0)
            if r.returncode == 0 and 0 < len(r.stdout) <= MAX_TEXT_LEN:
                return ("text", r.stdout, None)
        except Exception:
            pass
        return (None, None, None)

    def write_text(self, text_utf8: bytes) -> bool:
        try:
            subprocess.run(["pbcopy"], input=text_utf8, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=1.5)
            return True
        except Exception:
            return False


class WindowsClipboard(ClipboardBackend):
    """Pure stdlib ctypes Win32 clipboard (supports UTF-8 text + Explorer CF_HDROP files)."""

    CF_UNICODETEXT = 13
    CF_HDROP = 15
    GMEM_MOVEABLE = 0x0002
    GMEM_ZEROINIT = 0x0040

    def __init__(self) -> None:
        import ctypes
        from ctypes import wintypes

        self.ctypes = ctypes
        self.user32 = ctypes.windll.user32
        self.kernel32 = ctypes.windll.kernel32
        self.shell32 = ctypes.windll.shell32

        self.user32.OpenClipboard.argtypes = [wintypes.HWND]
        self.user32.OpenClipboard.restype = wintypes.BOOL
        self.user32.CloseClipboard.argtypes = []
        self.user32.CloseClipboard.restype = wintypes.BOOL
        self.user32.EmptyClipboard.argtypes = []
        self.user32.EmptyClipboard.restype = wintypes.BOOL
        self.user32.GetClipboardData.argtypes = [wintypes.UINT]
        self.user32.GetClipboardData.restype = wintypes.HANDLE
        self.user32.SetClipboardData.argtypes = [wintypes.UINT, wintypes.HANDLE]
        self.user32.SetClipboardData.restype = wintypes.HANDLE
        self.user32.IsClipboardFormatAvailable.argtypes = [wintypes.UINT]
        self.user32.IsClipboardFormatAvailable.restype = wintypes.BOOL

        self.kernel32.GlobalAlloc.argtypes = [wintypes.UINT, ctypes.c_size_t]
        self.kernel32.GlobalAlloc.restype = wintypes.HGLOBAL
        self.kernel32.GlobalLock.argtypes = [wintypes.HGLOBAL]
        self.kernel32.GlobalLock.restype = ctypes.c_void_p
        self.kernel32.GlobalUnlock.argtypes = [wintypes.HGLOBAL]
        self.kernel32.GlobalUnlock.restype = wintypes.BOOL
        self.kernel32.GlobalFree.argtypes = [wintypes.HGLOBAL]
        self.kernel32.GlobalFree.restype = wintypes.HGLOBAL

        self.shell32.DragQueryFileW.argtypes = [wintypes.HANDLE, wintypes.UINT, wintypes.LPWSTR, wintypes.UINT]
        self.shell32.DragQueryFileW.restype = wintypes.UINT

    def _open(self) -> bool:
        for _ in range(5):
            if self.user32.OpenClipboard(None):
                return True
            time.sleep(0.015)
        return False

    def read_state(self) -> Tuple[Optional[str], Optional[bytes], Optional[List[str]]]:
        if not self._open():
            return (None, None, None)
        try:
            if self.user32.IsClipboardFormatAvailable(self.CF_HDROP):
                hdrop = self.user32.GetClipboardData(self.CF_HDROP)
                if hdrop:
                    cnt = self.shell32.DragQueryFileW(hdrop, 0xFFFFFFFF, None, 0)
                    paths: List[str] = []
                    for i in range(cnt):
                        ln = self.shell32.DragQueryFileW(hdrop, i, None, 0)
                        buf = self.ctypes.create_unicode_buffer(ln + 1)
                        self.shell32.DragQueryFileW(hdrop, i, buf, ln + 1)
                        if os.path.isfile(buf.value):
                            paths.append(buf.value)
                    if paths:
                        return ("files", None, paths)
            if self.user32.IsClipboardFormatAvailable(self.CF_UNICODETEXT):
                hmem = self.user32.GetClipboardData(self.CF_UNICODETEXT)
                if hmem:
                    ptr = self.kernel32.GlobalLock(hmem)
                    if ptr:
                        try:
                            text = self.ctypes.wstring_at(ptr)
                        finally:
                            self.kernel32.GlobalUnlock(hmem)
                        if text:
                            data = text.encode("utf-8", errors="replace")
                            if len(data) <= MAX_TEXT_LEN:
                                return ("text", data, None)
        finally:
            self.user32.CloseClipboard()
        return (None, None, None)

    def write_text(self, text_utf8: bytes) -> bool:
        raw = text_utf8.decode("utf-8", errors="replace").encode("utf-16-le") + b"\x00\x00"
        if not self._open():
            return False
        try:
            self.user32.EmptyClipboard()
            hmem = self.kernel32.GlobalAlloc(self.GMEM_MOVEABLE, len(raw))
            if not hmem:
                return False
            ptr = self.kernel32.GlobalLock(hmem)
            if not ptr:
                self.kernel32.GlobalFree(hmem)
                return False
            self.ctypes.memmove(ptr, raw, len(raw))
            self.kernel32.GlobalUnlock(hmem)
            if not self.user32.SetClipboardData(self.CF_UNICODETEXT, hmem):
                self.kernel32.GlobalFree(hmem)
                return False
            return True
        finally:
            self.user32.CloseClipboard()

    def write_files(self, paths: List[str]) -> bool:
        if not paths:
            return False
        # DROPFILES struct (20 bytes): pFiles=20, pt=(0,0), fNC=0, fWide=1
        header = struct.pack("<IiiII", 20, 0, 0, 0, 1)
        body = b"".join(os.path.abspath(p).encode("utf-16-le") + b"\x00\x00" for p in paths) + b"\x00\x00"
        blob = header + body
        if not self._open():
            return False
        try:
            self.user32.EmptyClipboard()
            hmem = self.kernel32.GlobalAlloc(self.GMEM_MOVEABLE | self.GMEM_ZEROINIT, len(blob))
            if not hmem:
                return False
            ptr = self.kernel32.GlobalLock(hmem)
            if not ptr:
                self.kernel32.GlobalFree(hmem)
                return False
            self.ctypes.memmove(ptr, blob, len(blob))
            self.kernel32.GlobalUnlock(hmem)
            if not self.user32.SetClipboardData(self.CF_HDROP, hmem):
                self.kernel32.GlobalFree(hmem)
                return False
            return True
        finally:
            self.user32.CloseClipboard()


def make_clipboard(debug: bool = False) -> ClipboardBackend:
    sys_name = platform.system().lower()
    if sys_name == "linux":
        return LinuxWaylandClipboard(debug=debug)
    if sys_name == "windows":
        return WindowsClipboard()
    if sys_name == "darwin":
        return MacClipboard()
    return ClipboardBackend()


# ---------------------------------------------------------------------------
# Framed Transport Session
# ---------------------------------------------------------------------------

class FramedStream:
    def read_exact(self, n: int) -> Optional[bytes]:
        raise NotImplementedError

    def write_all(self, data: bytes) -> bool:
        raise NotImplementedError

    def close(self) -> None:
        pass


class StdioStream(FramedStream):
    def __init__(self) -> None:
        self.r: BinaryIO = sys.stdin.buffer
        self.w: BinaryIO = sys.stdout.buffer
        self._wlock = threading.Lock()

    def read_exact(self, n: int) -> Optional[bytes]:
        buf = bytearray()
        while len(buf) < n:
            chunk = self.r.read(n - len(buf))
            if not chunk:
                return None
            buf.extend(chunk)
        return bytes(buf)

    def write_all(self, data: bytes) -> bool:
        with self._wlock:
            try:
                self.w.write(data)
                self.w.flush()
                return True
            except OSError:
                return False


class SocketStream(FramedStream):
    def __init__(self, sock: socket.socket) -> None:
        self.sock = sock
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self._wlock = threading.Lock()

    def read_exact(self, n: int) -> Optional[bytes]:
        buf = bytearray()
        while len(buf) < n:
            try:
                chunk = self.sock.recv(n - len(buf))
            except OSError:
                return None
            if not chunk:
                return None
            buf.extend(chunk)
        return bytes(buf)

    def write_all(self, data: bytes) -> bool:
        with self._wlock:
            try:
                self.sock.sendall(data)
                return True
            except OSError:
                return False

    def close(self) -> None:
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


def send_frame(stream: FramedStream, msg_type: int, payload: bytes = b"") -> bool:
    hdr = struct.pack("<II", msg_type, len(payload))
    return stream.write_all(hdr + payload)


def recv_frame(stream: FramedStream) -> Optional[Tuple[int, bytes]]:
    hdr = stream.read_exact(8)
    if hdr is None:
        return None
    msg_type, length = struct.unpack("<II", hdr)
    if length > MAX_FRAME_LEN:
        return None
    payload = stream.read_exact(length) if length > 0 else b""
    if payload is None:
        return None
    return (msg_type, payload)


class SyncSession:
    def __init__(self, stream: FramedStream, clip: ClipboardBackend, save_dir: Path, debug: bool = False) -> None:
        self.stream = stream
        self.clip = clip
        self.save_dir = save_dir
        self.debug = debug
        self.stop_evt = threading.Event()
        self.state_lock = threading.Lock()

        # Loop prevention hashes (also seeded at startup so old stale clipboard isn't spammed on reconnect)
        self.last_text_hash: str = ""
        self.last_files_sig: str = ""
        self.batch_counter: int = 1

        # Incoming file state
        self._rx_fp: Optional[BinaryIO] = None
        self._rx_tmp_path: Optional[Path] = None
        self._rx_final_path: Optional[Path] = None
        self._rx_batch_id: int = 0
        self._rx_batch_count: int = 1
        self._rx_batch_paths: List[str] = []

    @staticmethod
    def _files_signature(paths: List[str]) -> str:
        parts = []
        for p in paths:
            try:
                st = os.stat(p)
                parts.append(f"{os.path.abspath(p)}|{st.st_size}|{st.st_mtime_ns}")
            except OSError:
                parts.append(os.path.abspath(p))
        return sha256_bytes("\n".join(parts).encode("utf-8", errors="replace"))

    def _seed_initial_clipboard(self) -> None:
        kind, text, files = self.clip.read_state()
        with self.state_lock:
            if kind == "text" and text:
                self.last_text_hash = sha256_bytes(text)
            elif kind == "files" and files:
                self.last_files_sig = self._files_signature(files)

    def _poll_loop(self) -> None:
        while not self.stop_evt.is_set():
            try:
                kind, text, files = self.clip.read_state()
                if kind == "text" and text:
                    h = sha256_bytes(text)
                    emit = False
                    with self.state_lock:
                        if h != self.last_text_hash:
                            self.last_text_hash = h
                            emit = True
                    if emit:
                        log_debug(self.debug, f"Sending TEXT_UTF8 len={len(text)}")
                        if not send_frame(self.stream, MSG_TEXT_UTF8, text):
                            self.stop_evt.set()
                            return
                elif kind == "files" and files:
                    sig = self._files_signature(files)
                    emit = False
                    batch_id = 0
                    with self.state_lock:
                        if sig != self.last_files_sig:
                            self.last_files_sig = sig
                            self.batch_counter += 1
                            batch_id = self.batch_counter
                            emit = True
                    if emit:
                        count = len(files)
                        for idx, fpath in enumerate(files):
                            try:
                                size = os.path.getsize(fpath)
                            except OSError:
                                continue
                            pb = fpath.encode("utf-8", errors="replace")
                            nb = os.path.basename(fpath).encode("utf-8", errors="replace")
                            if len(pb) > 65000 or len(nb) > 65000:
                                continue
                            payload = (
                                struct.pack("<IHHQH", batch_id, idx, count, size, len(pb))
                                + pb
                                + struct.pack("<H", len(nb))
                                + nb
                            )
                            log_debug(self.debug, f"Offering file [{idx+1}/{count}] {fpath} ({size} B)")
                            if not send_frame(self.stream, MSG_FILE_OFFER, payload):
                                self.stop_evt.set()
                                return
            except Exception as exc:
                log_debug(self.debug, f"poll error: {exc}")
            self.stop_evt.wait(0.25)

    def _abort_rx(self) -> None:
        if self._rx_fp is not None:
            try:
                self._rx_fp.close()
            except OSError:
                pass
            self._rx_fp = None
        if self._rx_tmp_path and self._rx_tmp_path.exists():
            try:
                self._rx_tmp_path.unlink()
            except OSError:
                pass
        self._rx_tmp_path = None
        self._rx_final_path = None

    def _handle_file_begin(self, payload: bytes) -> None:
        self._abort_rx()
        if len(payload) < 2:
            return
        name_len = struct.unpack_from("<H", payload, 0)[0]
        if len(payload) < 2 + name_len + 8:
            return
        raw_name = payload[2 : 2 + name_len].decode("utf-8", errors="replace")
        off = 2 + name_len
        _total_size = struct.unpack_from("<Q", payload, off)[0]
        off += 8
        batch_id, idx, count = 0, 0, 1
        if len(payload) >= off + 8:
            batch_id, idx, count = struct.unpack_from("<IHH", payload, off)

        if batch_id != self._rx_batch_id or idx == 0:
            self._rx_batch_id = batch_id
            self._rx_batch_count = max(1, count)
            self._rx_batch_paths = []

        self.save_dir.mkdir(parents=True, exist_ok=True)
        fname = safe_filename(raw_name)
        final_path = self.save_dir / fname
        tmp_path = self.save_dir / f".omnikvm_{os.getpid()}_{fname}.part"
        try:
            self._rx_fp = open(tmp_path, "wb")
            self._rx_tmp_path = tmp_path
            self._rx_final_path = final_path
            log_debug(self.debug, f"Receiving file -> {final_path}")
        except OSError as exc:
            log_debug(self.debug, f"Cannot open {tmp_path}: {exc}")
            self._abort_rx()

    def _handle_file_chunk(self, payload: bytes) -> None:
        if self._rx_fp is not None and payload:
            try:
                self._rx_fp.write(payload)
            except OSError:
                self._abort_rx()

    def _handle_file_end(self) -> None:
        if self._rx_fp is None or self._rx_tmp_path is None or self._rx_final_path is None:
            return
        try:
            self._rx_fp.flush()
            self._rx_fp.close()
            self._rx_fp = None
            os.replace(self._rx_tmp_path, self._rx_final_path)
            saved = str(self._rx_final_path)
            self._rx_batch_paths.append(saved)
            log_debug(self.debug, f"Saved file: {saved}")
            send_frame(self.stream, MSG_STATUS_NOTE, saved.encode("utf-8", errors="replace"))

            if len(self._rx_batch_paths) >= self._rx_batch_count:
                # Place received file(s) on target clipboard too so user can Ctrl+V anywhere,
                # while marking signature first so we never echo back to Host A!
                paths = list(self._rx_batch_paths)
                with self.state_lock:
                    self.last_files_sig = self._files_signature(paths)
                self.clip.write_files(paths)
        except OSError as exc:
            log_debug(self.debug, f"Finalize file failed: {exc}")
            self._abort_rx()
        finally:
            self._rx_tmp_path = None
            self._rx_final_path = None

    def _handle_file_pull_req(self, payload: bytes) -> None:
        if len(payload) < 10:
            return
        batch_id, idx, count, plen = struct.unpack_from("<IHHH", payload, 0)
        if len(payload) < 10 + plen:
            return
        fpath = payload[10 : 10 + plen].decode("utf-8", errors="replace")
        if not os.path.isfile(fpath):
            return
        try:
            total = os.path.getsize(fpath)
            nb = os.path.basename(fpath).encode("utf-8", errors="replace")
            begin_payload = struct.pack("<H", len(nb)) + nb + struct.pack("<QIHH", total, batch_id, idx, count)
            if not send_frame(self.stream, MSG_FILE_BEGIN, begin_payload):
                return
            with open(fpath, "rb") as fp:
                while True:
                    chunk = fp.read(CHUNK_SIZE)
                    if not chunk:
                        break
                    if not send_frame(self.stream, MSG_FILE_CHUNK, chunk):
                        return
            send_frame(self.stream, MSG_FILE_END, b"")
            log_debug(self.debug, f"Pushed requested file {fpath} ({total} B)")
        except OSError as exc:
            log_debug(self.debug, f"Pull read failed for {fpath}: {exc}")

    def run(self) -> None:
        self._seed_initial_clipboard()
        # Greet host immediately with identity
        send_frame(self.stream, MSG_PONG, target_identity())

        poller = threading.Thread(target=self._poll_loop, daemon=True)
        poller.start()

        try:
            while not self.stop_evt.is_set():
                frame = recv_frame(self.stream)
                if frame is None:
                    break
                msg_type, payload = frame
                if msg_type == MSG_PING:
                    if not send_frame(self.stream, MSG_PONG, target_identity()):
                        break
                elif msg_type == MSG_TEXT_UTF8:
                    if 0 < len(payload) <= MAX_TEXT_LEN:
                        h = sha256_bytes(payload)
                        with self.state_lock:
                            self.last_text_hash = h
                        self.clip.write_text(payload)
                        log_debug(self.debug, f"Applied TEXT_UTF8 len={len(payload)}")
                elif msg_type == MSG_FILE_BEGIN:
                    self._handle_file_begin(payload)
                elif msg_type == MSG_FILE_CHUNK:
                    self._handle_file_chunk(payload)
                elif msg_type == MSG_FILE_END:
                    self._handle_file_end()
                elif msg_type == MSG_FILE_PULL_REQ:
                    self._handle_file_pull_req(payload)
        finally:
            self.stop_evt.set()
            self._abort_rx()
            poller.join(timeout=1.0)


def run_tcp_server(bind_spec: str, token: str, save_dir: Path, debug: bool) -> int:
    if ":" in bind_spec:
        host, port_s = bind_spec.rsplit(":", 1)
        port = int(port_s)
    else:
        host, port = "0.0.0.0", int(bind_spec)

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, port))
    srv.listen(4)

    # Display local IPv4 addresses for convenience
    ips = []
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ip = info[4][0]
            if not ip.startswith("127.") and ip not in ips:
                ips.append(ip)
    except OSError:
        pass
    print(f"[OmniKVM Target Agent] Listening on {host}:{port} (save -> {save_dir})", flush=True)
    if ips:
        print(f"[OmniKVM Target Agent] Local IP(s): {', '.join(ips)}", flush=True)
    print(f"[OmniKVM Target Agent] Token: {token}", flush=True)

    clip = make_clipboard(debug=debug)
    while True:
        conn, addr = srv.accept()
        print(f"[OmniKVM Target Agent] Client connected from {addr[0]}:{addr[1]}", flush=True)
        stream = SocketStream(conn)
        try:
            conn.settimeout(5.0)
            first = recv_frame(stream)
            if first is None or first[0] != MSG_AUTH:
                print(f"[OmniKVM Target Agent] Rejected {addr[0]} (missing AUTH)", flush=True)
                stream.close()
                continue
            provided = first[1].decode("utf-8", errors="replace")
            if not hmac.compare_digest(provided, token):
                print(f"[OmniKVM Target Agent] Rejected {addr[0]} (bad token)", flush=True)
                stream.close()
                continue
            conn.settimeout(None)
            sess = SyncSession(stream, clip, save_dir, debug=debug)
            sess.run()
        except Exception as exc:
            log_debug(debug, f"TCP session error: {exc}")
        finally:
            stream.close()
            print(f"[OmniKVM Target Agent] Client {addr[0]} disconnected", flush=True)


def main() -> int:
    ap = argparse.ArgumentParser(description="OmniKVM-One Rev 4.0 Bidirectional Clipboard & File Agent")
    ap.add_argument("--stdio", action="store_true", help="Run framed binary protocol over stdin/stdout (SSH mode)")
    ap.add_argument("--listen", default="", help="Run TCP server on HOST:PORT (e.g. 0.0.0.0:8766)")
    ap.add_argument("--token", default="omnikvm", help="Shared auth token for --listen TCP mode")
    ap.add_argument("--save-dir", default="", help="Directory for received files (default: ~/Desktop)")
    ap.add_argument("--debug", action="store_true", help="Log debug messages to stderr")
    args = ap.parse_args()

    save_dir = Path(args.save_dir) if args.save_dir else default_save_dir()

    if args.stdio:
        clip = make_clipboard(debug=args.debug)
        sess = SyncSession(StdioStream(), clip, save_dir, debug=args.debug)
        sess.run()
        return 0

    if args.listen:
        return run_tcp_server(args.listen, args.token, save_dir, debug=args.debug)

    ap.print_help()
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
