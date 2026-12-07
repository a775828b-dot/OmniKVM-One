# OmniKVM-One Android 平板客户端

专为 Android 平板 / 手机打造的零依赖直连客户端（纯 Kotlin + OpenGL ES 3.0 + 原生 `UsbManager`，无需 Root、无需外置驱动、兼容 Android 9–16 / 16KB 页大小）。

## 预编译安装包
- 直接下载安装：[release/OmniKVM-One-Android.apk](release/OmniKVM-One-Android.apk)

## 核心特性
- **无损 1K60 / 2K50 USB 3.0 视频直连**：
  - 直接通过 `UsbManager` Bulk UVC 读取 `MS2130` 无压缩 `YUY2` 视频流，经由 OpenGL ES 3.0 BT.709 GPU Shader 与无锁三缓冲渲染，零 CPU 转码。
  - 支持 **1K / 2K 及平板专属比例** 实时切换（不含卡顿的 4K 18fps）：
    - `1K 标准` (`1920×1080 @ 60fps · 16:9`)
    - `1K 平板比例` (`1920×1200 @ 60fps · 16:10`)
    - `2K 标准` (`2560×1440 @ 50fps · 16:9`)
    - `2K 平板比例` (`2560×1600 @ 50fps · 16:10`)
  - 内置 **`铺满平板` / `原始比例` / `等比裁切`** 三档画面适配（适配 3:2 / 16:10 / 16:9 各种平板屏）。
- **亚毫秒级硬件键鼠与 ATX 控电**：
  - 直接通过 `UsbManager` CDC-ACM 驱动 `CH32V203C8T6`（实测 RTT **0.3–0.6 ms**）。
  - 支持 **直点模式**（1:1 指哪点哪、拖拽、长按右键、双指滚轮）与 **触控板模式**。
  - 完整支持外接蓝牙/USB 键鼠（扫描码直通绕过中文输入法），在视频区域自动通过全透明自定义 `PointerIcon` 隐藏安卓本地光标消除双指针，并额外提供 **`锁鼠标`** (`PointerCapture`) 硬件级锁定。
  - 内置悬浮 PC 软键盘（`Esc`、`F1–F12`、粘滞 `Ctrl/Shift/Alt/Win`、`Ctrl+Alt+Del`、`Win+R`、`TTY1`）、`键入文本`、`释键` 以及 `ATX 电源`（开机/软关机、硬重启、5 秒强断二次确认）。
- **48kHz USB HDMI 音频直通**：
  - `UvcVideoEngine` 仅声明 Video 接口，不抢占 Audio 接口，由系统 `snd-usb-audio` 原生桥接至低延迟 `AudioRecord -> AudioTrack`。

## 本地构建
```powershell
# 配置 android_app/local.properties 指向你的 Android SDK (API 35)
# sdk.dir=D\:\\tools\\android-sdk
cd android_app
gradle :app:assembleDebug
```
