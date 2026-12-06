"""
OmniKVM-One Rev 4.0 Low-Latency Physical KVM Console (FastAPI + WebSocket)

Features:
  - 1080P60 MS2130 Browser UVC video + 48kHz stereo UAC audio with device selector & mute
  - Sub-2ms coalesced 125Hz absolute mouse (click, drag, select, right/middle click, wheel)
  - Letterbox-aware pixel-exact coordinate mapping (0px drift in windowed/fullscreen/4:3 BIOS)
  - True physical KeyboardEvent.code -> USB HID 6KRO key-down/hold/up (immune to Windows IME!)
  - Fullscreen mode with Keyboard Lock (passes Alt+Tab / Win / Esc straight to Target B)
  - Clipboard text typer + one-click PNG screenshot + live RTT (ms) & video FPS telemetry
  - Browser->MCP frame grab bridge: AI MCP agents can call /api/screenshot.png & /api/cmd
    while you watch the live 60fps stream in your browser with ZERO COM3/camera conflicts!
"""

from __future__ import annotations

import argparse
import asyncio
import io
import sys
import time
import uuid
from pathlib import Path
from typing import Dict, Optional, Set

from fastapi import FastAPI, Query, Request, WebSocket, WebSocketDisconnect
from fastapi.responses import HTMLResponse, JSONResponse, Response, StreamingResponse
from PIL import Image
import uvicorn

sys.path.insert(0, str(Path(__file__).resolve().parent))
from omnikvm.device import OmniKVMDevice
from flash_ms2130 import flash_ms2130_bytes

HTML_CONSOLE = r"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<title>OmniKVM-One Rev 4.0 物理控制台</title>
<style>
  * { box-sizing: border-box; }
  :root {
    --bg: #090d14; --panel: #111827; --border: #243044;
    --text: #e5e7eb; --muted: #94a3b8; --accent: #3b82f6;
    --ok: #4ade80; --warn: #fbbf24; --danger: #f87171;
  }
  body {
    margin: 0; background: var(--bg); color: var(--text);
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", "PingFang SC", "Microsoft YaHei", sans-serif;
    display: flex; flex-direction: column; height: 100vh; overflow: hidden;
  }
  header {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding: 7px 12px; background: var(--panel); border-bottom: 1px solid var(--border); flex-wrap: wrap;
  }
  .brand { font-weight: 800; font-size: 14px; display: flex; align-items: center; gap: 6px; flex-wrap: wrap; }
  .pill {
    font-size: 11px; padding: 2px 8px; border-radius: 999px;
    background: #1e293b; border: 1px solid #334155; color: var(--muted); font-weight: 600;
  }
  .pill.on { color: var(--ok); border-color: #166534; background: #0b2217; }
  .pill.warn { color: var(--warn); border-color: #854d0e; background: #261b08; }
  .pill.info { color: #60a5fa; border-color: #1d4ed8; background: #0c1b36; }
  .toolbar { display: flex; gap: 5px; flex-wrap: wrap; align-items: center; }
  button, select {
    background: #1e293b; color: #f1f5f9; border: 1px solid #334155; border-radius: 6px;
    padding: 4px 9px; font-size: 12px; cursor: pointer; font-weight: 600;
  }
  button:hover, select:hover { border-color: #60a5fa; background: #263449; }
  button.primary { background: #1d4ed8; border-color: #3b82f6; color: #fff; }
  button.primary:hover { background: #2563eb; }
  button.active { background: #16a34a; border-color: #22c55e; color: #fff; }
  button.danger { border-color: #991b1b; color: #fca5a5; }
  button.danger:hover { background: #450a0a; border-color: #ef4444; }
  .subbar {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding: 5px 12px; background: #0d1320; border-bottom: 1px solid var(--border); flex-wrap: wrap;
    font-size: 12px;
  }
  .subbar .group { display: flex; align-items: center; gap: 5px; flex-wrap: wrap; }
  .paste-box {
    background: #111827; color: #f1f5f9; border: 1px solid #334155; border-radius: 6px;
    padding: 4px 8px; font-size: 12px; width: 220px; outline: none;
  }
  .paste-box:focus { border-color: var(--accent); }
  main {
    flex: 1; display: flex; align-items: center; justify-content: center;
    padding: 8px; overflow: hidden; background: #020617;
  }
  .viewport {
    position: relative; width: 100%; height: 100%; max-width: 100%; max-height: 100%;
    background: #000; border: 2px solid var(--border); border-radius: 8px; overflow: hidden;
    display: flex; align-items: center; justify-content: center; outline: none;
  }
  .viewport:focus { border-color: var(--accent); }
  .viewport.hide-cursor { cursor: none; }
  #simImg, #uvcVideo {
    width: 100%; height: 100%; object-fit: contain; display: block; user-select: none;
  }
  #simImg, #uvcVideo { display: none; }
  .overlay-prompt {
    position: absolute; inset: 0; display: flex; flex-direction: column;
    align-items: center; justify-content: center; gap: 14px;
    background: radial-gradient(circle at center, #0f172a 0%, #020617 100%);
    color: #cbd5e1; text-align: center; padding: 20px; z-index: 5;
  }
  .overlay-prompt.hidden { display: none; }
  .overlay-prompt button {
    font-size: 15px; padding: 10px 22px; border-radius: 10px;
  }
  /* Interactive On-Screen Virtual Keyboard */
  .vkbd {
    position: absolute; left: 50%; bottom: 10px; transform: translateX(-50%);
    width: min(940px, calc(100% - 20px)); z-index: 20;
    background: rgba(15, 23, 42, 0.94); backdrop-filter: blur(8px);
    border: 1px solid #334155; border-radius: 10px; padding: 8px;
    box-shadow: 0 14px 40px rgba(0, 0, 0, 0.7);
    display: none; flex-direction: column; gap: 5px; user-select: none;
  }
  .vkbd.open { display: flex; }
  .vkbd-head {
    display: flex; align-items: center; justify-content: space-between;
    font-size: 11px; color: #94a3b8; padding: 0 2px 2px;
  }
  .vkbd-row { display: flex; gap: 4px; width: 100%; }
  .vkey {
    flex: 1; min-width: 0; height: 34px; padding: 0 4px;
    background: #1e293b; color: #f1f5f9; border: 1px solid #334155; border-radius: 5px;
    font-size: 12px; font-weight: 600; cursor: pointer;
    display: flex; align-items: center; justify-content: center;
    transition: background 0.08s, border-color 0.08s;
  }
  .vkey:hover { background: #2c3e57; border-color: #60a5fa; }
  .vkey:active, .vkey.pressed { background: #2563eb; border-color: #93c5fd; color: #fff; }
  .vkey.latched { background: #1d4ed8; border-color: #60a5fa; color: #fff; box-shadow: inset 0 0 0 1px #93c5fd; }
  .vkey.sm { height: 27px; font-size: 11px; }
  .vkey.w15 { flex: 1.5; }
  .vkey.w175 { flex: 1.75; }
  .vkey.w2 { flex: 2.1; }
  .vkey.w25 { flex: 2.5; }
  .vkey.w6 { flex: 6; }
  footer {
    padding: 5px 12px; background: var(--panel); border-top: 1px solid var(--border);
    font-size: 11px; color: var(--muted); display: flex; justify-content: space-between; gap: 10px; flex-wrap: wrap;
  }
</style>
</head>
<body>
<header>
  <div class="brand">
    <span>OmniKVM-One Rev 4.0</span>
    <span id="badgeMode" class="pill">连接中...</span>
    <span id="badgeHid" class="pill">HID: --</span>
    <span id="badgeRtt" class="pill info">RTT: -- ms</span>
    <span id="badgeFps" class="pill">Video: 待开启</span>
    <span id="badgePwr" class="pill">被控端: --</span>
  </div>
  <div class="toolbar">
    <select id="selRes" title="视频分辨率与帧率" onchange="if(uvcStream){toggleLocalUVC().then(()=>toggleLocalUVC());}">
      <option value="1920x1080@60" selected>1080P 60fps</option>
      <option value="1280x720@60">720P 60fps</option>
      <option value="auto">自动</option>
    </select>
    <button id="btnUvc" class="primary" onclick="toggleLocalUVC()">打开 MS2130 画面+音频</button>
    <button id="btnMute" onclick="toggleMute()">静音</button>
    <button id="btnCursor" onclick="toggleCursor()">隐藏本地指针</button>
    <button id="btnVkbd" onclick="toggleVkbd()">虚拟键盘</button>
    <button onclick="enterFullscreen()">全屏接管</button>
    <button onclick="downloadSnapshot()">截图 PNG</button>
  </div>
</header>

<div class="subbar">
  <div class="group">
    <button onclick="sendCombo('F2')">F2</button>
    <button onclick="sendCombo('Del')">DEL</button>
    <button onclick="sendCombo('F12')">F12</button>
    <button onclick="sendCombo('Esc')">Esc</button>
    <button onclick="sendCombo('Win')">Win/Super</button>
    <button onclick="sendCombo('Alt+Tab')">Alt+Tab</button>
    <button onclick="sendCombo('Ctrl+Alt+Del')">Ctrl+Alt+Del</button>
    <button onclick="sendCombo('Ctrl+Alt+F3')">TTY3</button>
    <button onclick="resetHid()">释放卡键</button>
  </div>
  <div class="group">
    <input id="pasteInput" class="paste-box" placeholder="粘贴 ASCII 文本发送到被控端..." />
    <button onclick="sendPaste(false)">输入</button>
    <button onclick="sendPaste(true)">输入+回车</button>
    <span style="color:#334155">|</span>
    <button onclick="atx('power')">ATX 开关机</button>
    <button onclick="atx('reset')">ATX 硬重启</button>
    <button class="danger" onclick="atxConfirmForceOff()">长按 5s 强断</button>
  </div>
</div>

<main>
  <div id="vp" class="viewport" tabindex="0">
    <div id="uvcOverlay" class="overlay-prompt">
      <div style="font-size:18px;font-weight:700;color:#f8fafc;">OmniKVM-One Rev 4.0 · 原生 1080P60 无损直出模式</div>
      <div id="overlayMsg" style="font-size:13px;color:#94a3b8;">正在自动连接 MS2130 USB 3.0 视频流（零转码、零延迟）...</div>
      <button class="primary" onclick="toggleLocalUVC()">点击开启 MS2130 1080P60 画面 + 音频</button>
    </div>
    <img id="simImg" draggable="false" alt="Target B Stream" />
    <video id="uvcVideo" autoplay playsinline></video>
    <div id="vkbd" class="vkbd" aria-label="虚拟键盘">
      <div class="vkbd-head">
        <span>OmniKVM 硬件虚拟键盘（修饰键点击锁定，再点任意键自动组合发送）</span>
        <div style="display:flex;gap:6px;">
          <button class="vkey sm" style="flex:none;padding:0 8px;" onclick="clearVkbdMods()">清除修饰键</button>
          <button class="vkey sm" style="flex:none;padding:0 8px;" onclick="toggleVkbd()">收起</button>
        </div>
      </div>
      <div id="vkbdRows" style="display:flex;flex-direction:column;gap:4px;"></div>
    </div>
  </div>
</main>

<footer>
  <div>提示：点击画面框接管键鼠（支持 125Hz 拖拽、物理键码防中文输入法干扰、全屏支持 Win/Alt+Tab 透传）；AI MCP 可在浏览器预览同时无缝截屏与操控。</div>
  <div id="logLine">就绪</div>
</footer>

<script>
const vp = document.getElementById('vp');
const simImg = document.getElementById('simImg');
const uvcVideo = document.getElementById('uvcVideo');
const uvcOverlay = document.getElementById('uvcOverlay');
const overlayMsg = document.getElementById('overlayMsg');
const logLine = document.getElementById('logLine');
const offCanvas = document.createElement('canvas');
const offCtx = offCanvas.getContext('2d');

let state = { target_power: true, hid_ready: false, mode: 'hardware' };
let uvcStream = null;
let ws = null;
let hideLocalCursor = false;
let autoUvcTried = false;
let lastUserInputAt = 0;

/* ---------------- Physical KeyboardEvent.code -> USB HID Usage ID ---------------- */
const MOD_BITS = {
  ControlLeft: 0x01, ShiftLeft: 0x02, AltLeft: 0x04, MetaLeft: 0x08,
  ControlRight: 0x10, ShiftRight: 0x20, AltRight: 0x40, MetaRight: 0x80,
};
const CODE_TO_HID = {
  KeyA:0x04, KeyB:0x05, KeyC:0x06, KeyD:0x07, KeyE:0x08, KeyF:0x09, KeyG:0x0A, KeyH:0x0B,
  KeyI:0x0C, KeyJ:0x0D, KeyK:0x0E, KeyL:0x0F, KeyM:0x10, KeyN:0x11, KeyO:0x12, KeyP:0x13,
  KeyQ:0x14, KeyR:0x15, KeyS:0x16, KeyT:0x17, KeyU:0x18, KeyV:0x19, KeyW:0x1A, KeyX:0x1B,
  KeyY:0x1C, KeyZ:0x1D,
  Digit1:0x1E, Digit2:0x1F, Digit3:0x20, Digit4:0x21, Digit5:0x22,
  Digit6:0x23, Digit7:0x24, Digit8:0x25, Digit9:0x26, Digit0:0x27,
  Enter:0x28, Escape:0x29, Backspace:0x2A, Tab:0x2B, Space:0x2C,
  Minus:0x2D, Equal:0x2E, BracketLeft:0x2F, BracketRight:0x30, Backslash:0x31,
  Semicolon:0x33, Quote:0x34, Backquote:0x35, Comma:0x36, Period:0x37, Slash:0x38,
  CapsLock:0x39,
  F1:0x3A, F2:0x3B, F3:0x3C, F4:0x3D, F5:0x3E, F6:0x3F,
  F7:0x40, F8:0x41, F9:0x42, F10:0x43, F11:0x44, F12:0x45,
  PrintScreen:0x46, ScrollLock:0x47, Pause:0x48, Insert:0x49, Home:0x4A, PageUp:0x4B,
  Delete:0x4C, End:0x4D, PageDown:0x4E, ArrowRight:0x4F, ArrowLeft:0x50, ArrowDown:0x51, ArrowUp:0x52,
  NumLock:0x53, NumpadDivide:0x54, NumpadMultiply:0x55, NumpadSubtract:0x56, NumpadAdd:0x57,
  NumpadEnter:0x58, Numpad1:0x59, Numpad2:0x5A, Numpad3:0x5B, Numpad4:0x5C, Numpad5:0x5D,
  Numpad6:0x5E, Numpad7:0x5F, Numpad8:0x60, Numpad9:0x61, Numpad0:0x62, NumpadDecimal:0x63,
  ContextMenu:0x65,
};

let activeModMask = 0;
let activeKeys = []; // Up to 6 pressed HID usage IDs
let activeMouseButtons = 0;
let lastMouseX = 0.5, lastMouseY = 0.5;
let lastMoveSentAt = 0;
let pendingMoveTimer = null;

function sendWS(obj) {
  if (ws && ws.readyState === 1) ws.send(JSON.stringify(obj));
}

function connectWS() {
  const proto = location.protocol === 'https:' ? 'wss' : 'ws';
  ws = new WebSocket(`${proto}://${location.host}/ws`);
  ws.onopen = () => {
    logLine.textContent = 'WebSocket 已连接 (低延迟模式)';
    sendWS({ type: 'uvc_state', active: Boolean(uvcStream) });
    sendRttPing();
  };
  ws.onmessage = (e) => {
    const data = JSON.parse(e.data);
    if (data.status) applyStatus(data.status);
    if (data.type === 'rtt_pong') {
      const rtt = (performance.now() - data.ts).toFixed(1);
      const b = document.getElementById('badgeRtt');
      b.textContent = `RTT: ${rtt} ms`;
      b.className = 'pill ' + (parseFloat(rtt) < 12 ? 'on' : 'warn');
    }
    if (data.type === 'grab_frame') {
      uploadCanvasFrame(data.id, data.max_width || 0);
    }
  };
  ws.onclose = () => {
    logLine.textContent = 'WebSocket 断开，正在重连...';
    setTimeout(connectWS, 1000);
  };
}

function sendRttPing() {
  if (ws && ws.readyState === 1) {
    sendWS({ type: 'rtt_ping', ts: performance.now() });
  }
}

async function uploadCanvasFrame(reqId, maxWidth) {
  if (!uvcStream || uvcVideo.videoWidth === 0) return;
  let w = uvcVideo.videoWidth, h = uvcVideo.videoHeight;
  if (maxWidth > 0 && w > maxWidth) {
    h = Math.max(1, Math.round(h * (maxWidth / w)));
    w = maxWidth;
  }
  offCanvas.width = w;
  offCanvas.height = h;
  offCtx.drawImage(uvcVideo, 0, 0, w, h);
  offCanvas.toBlob(async (blob) => {
    if (!blob) return;
    try {
      await fetch(`/api/browser_frame/${reqId}`, { method: 'POST', body: blob });
    } catch (_) {}
  }, 'image/jpeg', 0.90);
}

function applyStatus(st) {
  state = Object.assign(state, st);
  const bm = document.getElementById('badgeMode');
  bm.textContent = st.mode === 'demo' ? '仿真模式' : (`CH32V203: ${st.serial_port || 'USB'}`);
  bm.className = 'pill ' + (st.mode === 'hardware' ? 'on' : '');

  const bh = document.getElementById('badgeHid');
  bh.textContent = 'HID: ' + (st.hid_ready ? '已就绪' : '未连接');
  bh.className = 'pill ' + (st.hid_ready ? 'on' : 'warn');

  const bp = document.getElementById('badgePwr');
  bp.textContent = '被控端: ' + (st.target_power ? '已开机' : '已关机');
  bp.className = 'pill ' + (st.target_power ? 'on' : '');
  if (typeof st.kb_leds === 'number') updateVkbdCapsLed(Boolean(st.kb_leds & 0x02));

  if (st.mode === 'demo') {
    uvcOverlay.classList.add('hidden');
    if (!uvcStream) {
      if (!simImg.getAttribute('src')) simImg.src = '/stream.mjpg';
      simImg.style.display = 'block';
    }
  } else {
    // Hardware mode: NEVER run backend /stream.mjpg (avoids 10fps double-JPEG blur & camera lock!)
    if (simImg.getAttribute('src')) simImg.removeAttribute('src');
    simImg.style.display = 'none';
    if (!uvcStream && !autoUvcTried) {
      autoUvcTried = true;
      toggleLocalUVC(true);
    }
  }

  if (st.last_action && !st.last_action.startsWith('mouse_abs')) {
    logLine.textContent = st.last_action;
  }
}

async function refreshStatus() {
  if (performance.now() - lastUserInputAt < 1200) return; // Don't contend with active mouse/kb
  try {
    const r = await fetch('/api/status');
    applyStatus(await r.json());
  } catch (_) {}
}

/* ---------------- Pixel-Exact Letterbox-Aware Coordinate Mapping ---------------- */
function getContentRect() {
  const el = uvcStream ? uvcVideo : simImg;
  const rect = el.getBoundingClientRect();
  const natW = uvcStream ? (uvcVideo.videoWidth || 1920) : (simImg.naturalWidth || 1280);
  const natH = uvcStream ? (uvcVideo.videoHeight || 1080) : (simImg.naturalHeight || 720);
  if (!rect.width || !rect.height || !natW || !natH) return rect;

  const boxRatio = rect.width / rect.height;
  const vidRatio = natW / natH;
  let drawW = rect.width, drawH = rect.height, offX = 0, offY = 0;
  if (boxRatio > vidRatio) {
    drawW = rect.height * vidRatio;
    offX = (rect.width - drawW) / 2;
  } else {
    drawH = rect.width / vidRatio;
    offY = (rect.height - drawH) / 2;
  }
  return { left: rect.left + offX, top: rect.top + offY, width: drawW, height: drawH };
}

function normCoords(e) {
  const r = getContentRect();
  return {
    x: Math.max(0, Math.min(1, (e.clientX - r.left) / r.width)),
    y: Math.max(0, Math.min(1, (e.clientY - r.top) / r.height)),
  };
}

function domButtonsToHidMask(eButtons) {
  // DOM MouseEvent.buttons: 1=left, 2=right, 4=middle -> EXACT same bitmask as HID!
  return eButtons & 0x07;
}

function flushMouseState(force = false) {
  lastUserInputAt = performance.now();
  const now = lastUserInputAt;
  if (!force && now - lastMoveSentAt < 6) {
    if (!pendingMoveTimer) {
      pendingMoveTimer = requestAnimationFrame(() => {
        pendingMoveTimer = null;
        flushMouseState(true);
      });
    }
    return;
  }
  if (pendingMoveTimer) { cancelAnimationFrame(pendingMoveTimer); pendingMoveTimer = null; }
  lastMoveSentAt = now;
  sendWS({ type: 'mouse_state', x: lastMouseX, y: lastMouseY, buttons: activeMouseButtons, wheel: 0 });
}

vp.addEventListener('mousemove', (e) => {
  const c = normCoords(e);
  lastMouseX = c.x; lastMouseY = c.y;
  const nextButtons = domButtonsToHidMask(e.buttons);
  const changed = nextButtons !== activeMouseButtons;
  activeMouseButtons = nextButtons;
  flushMouseState(changed);
});

vp.addEventListener('mousedown', (e) => {
  e.preventDefault();
  vp.focus();
  const c = normCoords(e);
  lastMouseX = c.x; lastMouseY = c.y;
  activeMouseButtons = domButtonsToHidMask(e.buttons);
  flushMouseState(true);
});

vp.addEventListener('mouseup', (e) => {
  e.preventDefault();
  const c = normCoords(e);
  lastMouseX = c.x; lastMouseY = c.y;
  activeMouseButtons = domButtonsToHidMask(e.buttons);
  flushMouseState(true);
});

vp.addEventListener('contextmenu', (e) => e.preventDefault());

vp.addEventListener('wheel', (e) => {
  e.preventDefault();
  const c = normCoords(e);
  lastMouseX = c.x; lastMouseY = c.y;
  const step = e.deltaY < 0 ? 3 : -3;
  sendWS({ type: 'mouse_state', x: c.x, y: c.y, buttons: activeMouseButtons, wheel: step });
}, { passive: false });

/* ---------------- True Hardware 6KRO Keyboard (Physical e.code) ---------------- */
function pushKeyboardReport() {
  sendWS({ type: 'key_report', mod: activeModMask, keys: activeKeys.slice(0, 6) });
}

vp.addEventListener('keydown', (e) => {
  e.preventDefault();
  e.stopPropagation();
  if (e.repeat) return; // Target OS handles hardware key repeat natively!
  if (MOD_BITS[e.code]) {
    activeModMask |= MOD_BITS[e.code];
    pushKeyboardReport();
    return;
  }
  const hid = CODE_TO_HID[e.code];
  if (hid) {
    if (!activeKeys.includes(hid) && activeKeys.length < 6) {
      activeKeys.push(hid);
    }
    pushKeyboardReport();
  }
});

vp.addEventListener('keyup', (e) => {
  e.preventDefault();
  e.stopPropagation();
  if (MOD_BITS[e.code]) {
    activeModMask &= ~MOD_BITS[e.code];
    pushKeyboardReport();
    return;
  }
  const hid = CODE_TO_HID[e.code];
  if (hid) {
    activeKeys = activeKeys.filter(k => k !== hid);
    pushKeyboardReport();
  }
});

function releaseAllInputs() {
  if (activeModMask || activeKeys.length) {
    activeModMask = 0;
    activeKeys = [];
    sendWS({ type: 'key_release' });
  }
  if (activeMouseButtons) {
    activeMouseButtons = 0;
    sendWS({ type: 'mouse_state', x: lastMouseX, y: lastMouseY, buttons: 0, wheel: 0 });
  }
}

window.addEventListener('blur', releaseAllInputs);
document.addEventListener('visibilitychange', () => { if (document.hidden) releaseAllInputs(); });

/* ---------------- Video FPS Counter ---------------- */
let fpsFrames = 0, fpsLastTime = performance.now();
function trackVideoFps() {
  if (!uvcStream) return;
  fpsFrames++;
  const now = performance.now();
  if (now - fpsLastTime >= 1000) {
    const fps = Math.round((fpsFrames * 1000) / (now - fpsLastTime));
    const bf = document.getElementById('badgeFps');
    bf.textContent = `${uvcVideo.videoWidth}×${uvcVideo.videoHeight} ${fps}fps`;
    bf.className = 'pill on';
    fpsFrames = 0;
    fpsLastTime = now;
  }
  if ('requestVideoFrameCallback' in uvcVideo) {
    uvcVideo.requestVideoFrameCallback(trackVideoFps);
  } else {
    requestAnimationFrame(trackVideoFps);
  }
}

/* ---------------- Controls ---------------- */
async function toggleLocalUVC(isAuto = false) {
  const btn = document.getElementById('btnUvc');
  if (uvcStream) {
    if (isAuto) return;
    uvcStream.getTracks().forEach(t => t.stop());
    uvcStream = null;
    uvcVideo.srcObject = null;
    uvcVideo.style.display = 'none';
    if (state.mode === 'demo') {
      simImg.src = '/stream.mjpg';
      simImg.style.display = 'block';
    } else {
      uvcOverlay.classList.remove('hidden');
      overlayMsg.textContent = '已停止本地预览，点击下方按钮重新开启 MS2130 1080P60 原生画面。';
    }
    btn.classList.remove('active');
    btn.classList.add('primary');
    btn.textContent = '打开 MS2130 画面+音频';
    document.getElementById('badgeFps').textContent = 'Video: 待开启';
    document.getElementById('badgeFps').className = 'pill';
    sendWS({ type: 'uvc_state', active: false });
    return;
  }

  // Ensure /stream.mjpg is completely detached and backend releases DirectShow camera first!
  if (simImg.getAttribute('src')) simImg.removeAttribute('src');
  simImg.style.display = 'none';
  try { await fetch('/api/release_video', { method: 'POST' }); } catch (_) {}

  try {
    const resVal = document.getElementById('selRes').value;
    let exactConstraint = { width: { exact: 1920 }, height: { exact: 1080 }, frameRate: { ideal: 60 } };
    let idealConstraint = { width: { ideal: 1920 }, height: { ideal: 1080 }, frameRate: { ideal: 60 } };
    if (resVal === '1280x720@60') {
      exactConstraint = { width: { exact: 1280 }, height: { exact: 720 }, frameRate: { ideal: 60 } };
      idealConstraint = { width: { ideal: 1280 }, height: { ideal: 720 }, frameRate: { ideal: 60 } };
    } else if (resVal === 'auto') {
      exactConstraint = idealConstraint;
    }
    let audioConstraint = { echoCancellation: false, noiseSuppression: false, autoGainControl: false };

    try {
      const devs = await navigator.mediaDevices.enumerateDevices();
      const msVid = devs.find(d => d.kind === 'videoinput' && /C1-1 USB3|USB3 Video|USB Video|MS2130|345f|534d|HDMI/i.test(d.label));
      const msAud = devs.find(d => d.kind === 'audioinput' && /C1-1 USB3|USB3 Audio|USB Digital Audio|MS2130|HDMI/i.test(d.label));
      if (msVid && msVid.deviceId) {
        exactConstraint.deviceId = { exact: msVid.deviceId };
        idealConstraint.deviceId = { exact: msVid.deviceId };
      }
      if (msAud && msAud.deviceId) audioConstraint.deviceId = { exact: msAud.deviceId };
    } catch (_) {}

    const attempts = [
      { video: exactConstraint, audio: audioConstraint },
      { video: exactConstraint, audio: false },
      { video: idealConstraint, audio: audioConstraint },
      { video: idealConstraint, audio: false },
    ];
    let lastErr = null;
    for (const c of attempts) {
      try {
        uvcStream = await navigator.mediaDevices.getUserMedia(c);
        break;
      } catch (e) {
        lastErr = e;
      }
    }
    if (!uvcStream) throw lastErr || new Error('无法打开摄像头');

    const vTrack = uvcStream.getVideoTracks()[0];
    const vSet = vTrack && vTrack.getSettings ? vTrack.getSettings() : {};
    uvcVideo.srcObject = uvcStream;
    uvcVideo.muted = false;
    uvcOverlay.classList.add('hidden');
    uvcVideo.style.display = 'block';
    btn.classList.remove('primary');
    btn.classList.add('active');
    btn.textContent = '关闭画面';
    const resStr = vSet.width ? `${vSet.width}×${vSet.height} @${Math.round(vSet.frameRate || 60)}fps` : '1080P60';
    logLine.textContent = `MS2130 原生 GPU 直出已开启 (${resStr}，零转码)`;
    sendWS({ type: 'uvc_state', active: true });
    fpsFrames = 0; fpsLastTime = performance.now();
    trackVideoFps();
    vp.focus();
  } catch (err) {
    overlayMsg.textContent = isAuto
      ? '请点击下方按钮并允许浏览器摄像头权限，即可开启 1080P60 原生无损画面。'
      : ('打开失败: ' + err.message);
    if (!isAuto) alert('无法打开本地 MS2130 设备: ' + err.message);
  }
}

function toggleMute() {
  uvcVideo.muted = !uvcVideo.muted;
  document.getElementById('btnMute').textContent = uvcVideo.muted ? '取消静音' : '静音';
}

function toggleCursor() {
  hideLocalCursor = !hideLocalCursor;
  vp.classList.toggle('hide-cursor', hideLocalCursor);
  document.getElementById('btnCursor').classList.toggle('active', hideLocalCursor);
}

async function enterFullscreen() {
  try {
    await vp.requestFullscreen();
    vp.focus();
    if (navigator.keyboard && navigator.keyboard.lock) {
      await navigator.keyboard.lock(['Escape', 'Tab', 'MetaLeft', 'MetaRight', 'AltLeft', 'AltRight']);
    }
  } catch (_) {}
}

function downloadSnapshot() {
  if (uvcStream && uvcVideo.videoWidth > 0) {
    offCanvas.width = uvcVideo.videoWidth;
    offCanvas.height = uvcVideo.videoHeight;
    offCtx.drawImage(uvcVideo, 0, 0);
    const a = document.createElement('a');
    a.href = offCanvas.toDataURL('image/png');
    a.download = `omnikvm_${Date.now()}.png`;
    a.click();
  } else {
    window.open('/api/screenshot.png', '_blank');
  }
}

async function sendCombo(combo) {
  await fetch('/api/key', { method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({ combo }) });
  logLine.textContent = '已发送组合键: ' + combo;
  vp.focus();
}

async function resetHid() {
  releaseAllInputs();
  await fetch('/api/cmd', { method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({ cmd: 'hid_reset' }) });
  logLine.textContent = '已释放所有按键与鼠标状态';
  vp.focus();
}

async function sendPaste(enter) {
  const el = document.getElementById('pasteInput');
  const text = el.value;
  if (!text) return;
  await fetch('/api/type', { method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({ text, enter }) });
  el.value = '';
  logLine.textContent = `已输入 ${text.length} 个字符`;
  vp.focus();
}

async function atx(action) {
  await fetch('/api/atx', { method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({ action }) });
  refreshStatus();
}

function atxConfirmForceOff() {
  if (confirm('确定要长按 ATX 电源键 5 秒强制断电被控端吗？')) {
    atx('force_off');
  }
}

/* ---------------- Interactive On-Screen Virtual Keyboard ---------------- */
const vkbdEl = document.getElementById('vkbd');
const vkbdRowsEl = document.getElementById('vkbdRows');
let vkbdMods = 0;

// Prevent clicks/scrolls inside virtual keyboard from triggering remote mouse events on #vp
['mousedown', 'mouseup', 'mousemove', 'click', 'contextmenu', 'wheel'].forEach(evt => {
  vkbdEl.addEventListener(evt, (e) => e.stopPropagation());
});

const VKBD_LAYOUT = [
  { sm: true, keys: [
    ['Esc', 0x29], ['F1', 0x3A], ['F2', 0x3B], ['F3', 0x3C], ['F4', 0x3D],
    ['F5', 0x3E], ['F6', 0x3F], ['F7', 0x40], ['F8', 0x41], ['F9', 0x42],
    ['F10', 0x43], ['F11', 0x44], ['F12', 0x45], ['PrtSc', 0x46],
    ['Ins', 0x49], ['Del', 0x4C], ['Home', 0x4A], ['End', 0x4D], ['PgUp', 0x4B], ['PgDn', 0x4E],
  ]},
  { keys: [
    ['`', 0x35, '~'], ['1', 0x1E, '!'], ['2', 0x1F, '@'], ['3', 0x20, '#'], ['4', 0x21, '$'],
    ['5', 0x22, '%'], ['6', 0x23, '^'], ['7', 0x24, '&'], ['8', 0x25, '*'], ['9', 0x26, '('],
    ['0', 0x27, ')'], ['-', 0x2D, '_'], ['=', 0x2E, '+'], ['Backspace', 0x2A, null, 'w2'],
  ]},
  { keys: [
    ['Tab', 0x2B, null, 'w15'], ['q', 0x14, 'Q'], ['w', 0x1A, 'W'], ['e', 0x08, 'E'], ['r', 0x15, 'R'],
    ['t', 0x17, 'T'], ['y', 0x1C, 'Y'], ['u', 0x18, 'U'], ['i', 0x0C, 'I'], ['o', 0x12, 'O'],
    ['p', 0x13, 'P'], ['[', 0x2F, '{'], [']', 0x30, '}'], ['\\', 0x31, '|', 'w15'],
  ]},
  { keys: [
    ['Caps', 0x39, null, 'w175'], ['a', 0x04, 'A'], ['s', 0x16, 'S'], ['d', 0x07, 'D'], ['f', 0x09, 'F'],
    ['g', 0x0A, 'G'], ['h', 0x0B, 'H'], ['j', 0x0D, 'J'], ['k', 0x0E, 'K'], ['l', 0x0F, 'L'],
    [';', 0x33, ':'], ["'", 0x34, '"'], ['Enter', 0x28, null, 'w25'],
  ]},
  { keys: [
    ['Shift', -0x02, null, 'w2'], ['z', 0x1D, 'Z'], ['x', 0x1B, 'X'], ['c', 0x06, 'C'], ['v', 0x19, 'V'],
    ['b', 0x05, 'B'], ['n', 0x11, 'N'], ['m', 0x10, 'M'], [',', 0x36, '<'], ['.', 0x37, '>'],
    ['/', 0x38, '?'], ['↑', 0x52], ['Shift', -0x20, null, 'w175'],
  ]},
  { keys: [
    ['Ctrl', -0x01, null, 'w15'], ['Win', -0x08, null, 'w15'], ['Alt', -0x04, null, 'w15'],
    ['Space', 0x2C, null, 'w6'], ['Alt', -0x40, null, 'w15'], ['Ctrl', -0x10, null, 'w15'],
    ['←', 0x50], ['↓', 0x51], ['→', 0x4F],
  ]},
];

function renderVkbd() {
  vkbdRowsEl.innerHTML = '';
  for (const row of VKBD_LAYOUT) {
    const rEl = document.createElement('div');
    rEl.className = 'vkbd-row';
    for (const spec of row.keys) {
      const [label, code, shiftLabel, cls] = spec;
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'vkey' + (row.sm ? ' sm' : '') + (cls ? (' ' + cls) : '');
      btn.dataset.label = label;
      btn.dataset.shift = shiftLabel || '';
      btn.dataset.code = String(code);
      btn.textContent = label;
      btn.addEventListener('click', (e) => {
        e.preventDefault();
        onVkbdPress(code, btn);
      });
      rEl.appendChild(btn);
    }
    vkbdRowsEl.appendChild(rEl);
  }
}

function syncVkbdUI() {
  const shifted = Boolean(vkbdMods & 0x22);
  vkbdRowsEl.querySelectorAll('.vkey').forEach(btn => {
    const code = Number(btn.dataset.code);
    if (code < 0) {
      const bit = -code;
      btn.classList.toggle('latched', Boolean(vkbdMods & bit));
    } else if (btn.dataset.shift) {
      btn.textContent = shifted ? btn.dataset.shift : btn.dataset.label;
    }
  });
}

function updateVkbdCapsLed(capsOn) {
  const btn = vkbdRowsEl.querySelector('.vkey[data-code="57"]');
  if (btn) btn.classList.toggle('latched', capsOn);
}

function clearVkbdMods() {
  vkbdMods = 0;
  syncVkbdUI();
  sendWS({ type: 'key_release' });
}

function onVkbdPress(code, btn) {
  lastUserInputAt = performance.now();
  if (code < 0) {
    const bit = -code;
    vkbdMods ^= bit;
    syncVkbdUI();
    return;
  }
  btn.classList.add('pressed');
  const mod = vkbdMods;
  sendWS({ type: 'key_report', mod, keys: [code] });
  setTimeout(() => {
    sendWS({ type: 'key_release' });
    btn.classList.remove('pressed');
    if (vkbdMods) {
      vkbdMods = 0;
      syncVkbdUI();
    }
  }, 40);
}

function toggleVkbd() {
  const open = vkbdEl.classList.toggle('open');
  document.getElementById('btnVkbd').classList.toggle('active', open);
  if (!open) vp.focus();
}

renderVkbd();

connectWS();
refreshStatus();
setInterval(refreshStatus, 5000);
setInterval(() => { if (performance.now() - lastUserInputAt > 1500) sendRttPing(); }, 3000);
</script>
</body>
</html>
"""


def create_app(device: OmniKVMDevice) -> FastAPI:
    app = FastAPI(title="OmniKVM-One Rev 4.0 Console", version="4.0.0")
    app.state.device = device

    uvc_clients: Set[WebSocket] = set()
    pending_frames: Dict[str, asyncio.Future] = {}

    @app.get("/", response_class=HTMLResponse)
    def index():
        return HTML_CONSOLE

    @app.get("/api/status")
    def api_status():
        st = device.get_status()
        st["browser_uvc_active"] = len(uvc_clients) > 0
        return JSONResponse(st)

    @app.post("/api/release_video")
    def api_release_video():
        device.release_video()
        return JSONResponse({"ok": True})

    @app.post("/api/cmd")
    async def api_cmd(body: dict):
        res = await asyncio.to_thread(device.raw_command, body)
        return JSONResponse(res)

    @app.post("/api/browser_frame/{req_id}")
    async def api_browser_frame(req_id: str, request: Request):
        raw = await request.body()
        fut = pending_frames.pop(req_id, None)
        if fut is not None and not fut.done():
            fut.set_result(raw)
        return JSONResponse({"ok": True, "bytes": len(raw)})

    @app.get("/api/screenshot.png")
    async def api_screenshot(max_width: Optional[int] = Query(default=None)):
        # If a browser tab is currently streaming MS2130 UVC, grab directly from its live <video>
        # canvas (~15ms) to avoid DirectShow single-owner lock conflicts!
        if uvc_clients:
            ws_target = next(iter(uvc_clients))
            req_id = uuid.uuid4().hex[:10]
            loop = asyncio.get_running_loop()
            fut: asyncio.Future = loop.create_future()
            pending_frames[req_id] = fut
            try:
                await ws_target.send_json({"type": "grab_frame", "id": req_id, "max_width": max_width or 0})
                jpg_bytes = await asyncio.wait_for(fut, timeout=1.2)
                img = Image.open(io.BytesIO(jpg_bytes)).convert("RGB")
                buf = io.BytesIO()
                img.save(buf, format="PNG")
                return Response(content=buf.getvalue(), media_type="image/png")
            except Exception:
                pending_frames.pop(req_id, None)

        png_bytes = await asyncio.to_thread(device.screenshot_bytes, "PNG", max_width)
        return Response(content=png_bytes, media_type="image/png")

    @app.get("/stream.mjpg")
    async def stream_mjpg():
        async def gen():
            while True:
                if uvc_clients:
                    # Browser native UVC owns the camera; do not spawn backend ffmpeg!
                    await asyncio.sleep(0.5)
                    continue
                if hasattr(device.backend, "_ff_cap"):
                    raw_jpg = await asyncio.to_thread(device.backend._ff_cap.grab_jpeg, 1.5)
                    if raw_jpg:
                        yield b"--frame\r\nContent-Type: image/jpeg\r\n\r\n" + raw_jpg + b"\r\n"
                        await asyncio.sleep(0.016)
                        continue
                frame = await asyncio.to_thread(device.screenshot_bytes, "JPEG")
                yield b"--frame\r\nContent-Type: image/jpeg\r\n\r\n" + frame + b"\r\n"
                await asyncio.sleep(0.08)
        return StreamingResponse(gen(), media_type="multipart/x-mixed-replace; boundary=frame")

    @app.post("/api/key")
    async def api_key(body: dict):
        res = await asyncio.to_thread(device.key_press, body["combo"])
        return JSONResponse(res)

    @app.post("/api/type")
    async def api_type(body: dict):
        res = await asyncio.to_thread(device.type_text, body["text"], bool(body.get("enter", False)))
        return JSONResponse(res)

    @app.post("/api/atx")
    async def api_atx(body: dict):
        res = await asyncio.to_thread(device.atx_power, body["action"], body.get("ms"))
        return JSONResponse(res)

    @app.post("/api/net")
    async def api_net(body: dict):
        res = await asyncio.to_thread(device.net_share, bool(body["enabled"]))
        return JSONResponse(res)

    @app.post("/api/ms_power")
    async def api_ms_power(body: dict):
        res = await asyncio.to_thread(device.ms2130_power, bool(body["enabled"]))
        return JSONResponse(res)

    @app.post("/api/flash_ms2130")
    async def api_flash_ms2130(request: Request):
        fw_bytes = await request.body()
        try:
            res = await asyncio.to_thread(flash_ms2130_bytes, device, fw_bytes)
            return JSONResponse(res)
        except Exception as e:
            return JSONResponse({"ok": False, "error": str(e)}, status_code=400)

    @app.websocket("/ws")
    async def ws_control(ws: WebSocket):
        await ws.accept()
        # Latest-value coalescing queue for zero-backlog high-rate mouse movement
        mouse_evt = asyncio.Event()
        latest_mouse: Optional[tuple] = None
        last_buttons = 0
        stop_worker = False

        async def mouse_worker():
            nonlocal latest_mouse
            while not stop_worker:
                await mouse_evt.wait()
                mouse_evt.clear()
                item = latest_mouse
                latest_mouse = None
                if item is not None:
                    mx, my, mbtn, mwhl = item
                    await asyncio.to_thread(device.mouse_state, mx, my, mbtn, mwhl)

        worker_task = asyncio.create_task(mouse_worker())
        try:
            while True:
                msg = await ws.receive_json()
                t = msg.get("type")

                if t == "mouse_state":
                    mx = float(msg["x"])
                    my = float(msg["y"])
                    mbtn = int(msg.get("buttons", 0))
                    mwhl = int(msg.get("wheel", 0))
                    if mwhl != 0 or mbtn != last_buttons:
                        # Button transition or scroll: never coalesce, deliver immediately in order
                        latest_mouse = None
                        last_buttons = mbtn
                        await asyncio.to_thread(device.mouse_state, mx, my, mbtn, mwhl)
                    else:
                        latest_mouse = (mx, my, mbtn, 0)
                        mouse_evt.set()
                elif t == "mouse_move":
                    latest_mouse = (float(msg["x"]), float(msg["y"]), 0, 0)
                    mouse_evt.set()
                elif t == "key_report":
                    await asyncio.to_thread(
                        device.key_report,
                        int(msg.get("mod", 0)),
                        list(msg.get("keys", [])),
                    )
                elif t == "key_release":
                    await asyncio.to_thread(device.key_release)
                elif t == "rtt_ping":
                    await asyncio.to_thread(device.ping)
                    await ws.send_json({"type": "rtt_pong", "ts": msg.get("ts", 0)})
                elif t == "uvc_state":
                    if msg.get("active"):
                        uvc_clients.add(ws)
                    else:
                        uvc_clients.discard(ws)
                elif t == "mouse_click":
                    await asyncio.to_thread(
                        device.mouse_click,
                        float(msg["x"]),
                        float(msg["y"]),
                        msg.get("button", "left"),
                        bool(msg.get("double", False)),
                    )
                    await ws.send_json({"ok": True, "status": device.get_status()})
                elif t == "mouse_scroll":
                    await asyncio.to_thread(
                        device.mouse_scroll,
                        float(msg["x"]),
                        float(msg["y"]),
                        int(msg.get("delta", 0)),
                    )
                    await ws.send_json({"ok": True, "status": device.get_status()})
                elif t == "key_press":
                    await asyncio.to_thread(device.key_press, msg["combo"])
                    await ws.send_json({"ok": True, "status": device.get_status()})
                elif t == "type_text":
                    await asyncio.to_thread(device.type_text, msg["text"])
                    await ws.send_json({"ok": True, "status": device.get_status()})
        except WebSocketDisconnect:
            pass
        finally:
            stop_worker = True
            mouse_evt.set()
            worker_task.cancel()
            uvc_clients.discard(ws)

    return app


def main():
    parser = argparse.ArgumentParser(description="OmniKVM-One Rev 4.0 Local KVM Console")
    parser.add_argument("--demo", action="store_true", help="Run with built-in Target B simulator")
    parser.add_argument("--port", type=str, default="auto", help="CH32V203 CDC serial port (default: auto-detect)")
    parser.add_argument("--video", type=int, default=None, help="Optional OpenCV UVC device index")
    parser.add_argument("--host", type=str, default="127.0.0.1")
    parser.add_argument("--http-port", type=int, default=8765)
    args = parser.parse_args()

    dev = OmniKVMDevice.create(demo=args.demo, port=args.port, video_index=args.video)
    print(f"[OmniKVM] Mode={dev.backend.status.mode}, Board={dev.backend.status.board}, Port={dev.backend.status.serial_port}, Video={dev.backend.status.video_device}")
    uvicorn.run(create_app(dev), host=args.host, port=args.http_port)


if __name__ == "__main__":
    main()
