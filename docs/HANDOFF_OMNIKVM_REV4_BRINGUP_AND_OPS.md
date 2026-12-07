# OmniKVM-One Rev 4.0 / 4.1 实板调试、一线双刷与双端（Windows / Android）/ MCP 运维交接文档

> **项目状态（2026-12-08）**：
> - **硬件实板**：首板 + 二号板（CH32V203 UID `CD-AB-CC-9B-BF-BE-58-06`）均 **100% 一次点亮、零飞线**，完成单根 Type-C 一线双刷与实机验收。
> - **外壳结构**：完成 **Rev 4.1 紧配 3D 打印外壳**（`64.4×48.4mm` 紧配腔体、`12.2mm` 超薄总高、加宽倒角 USB-C/HDMI 开口、上盖 Ø2.42mm 穿板定位柱直抵下盖 + 底面直拧 NVMe `M2` 螺丝孔位）。
> - **软件生态**：Windows 纯原生 C++ 客户端（`1K60` / `2K50` 无损热切换 + 新版 `AI接入` 中心 + 双向剪贴板/传文件 + MCP 桥接）+ **全新 Android 平板原生 App**（联想 TB522FU / Android 16 实测 `1080P 61fps YUY2` + `2K50` + 平板比例满屏 + 隐藏本地光标单指针 + `HID 0.3–0.6ms` + `48kHz` HDMI 音频直通）。
> - **关联制板文档**：[HANDOFF_JLCPCB_PCB_SMT_3DP_PLAYBOOK.md](./HANDOFF_JLCPCB_PCB_SMT_3DP_PLAYBOOK.md)（嘉立创 4 层板打样 / SMT / Rev 4.1 3D 外壳避坑全流程）

---

## 1. 硬件架构与实板验证清单

### 1.1 板上 3 颗主芯片 + 实测枚举结果

| 模块 / 芯片 | 料号 | 正常状态 USB VID:PID | 刷机/出厂空片 VID:PID | 实板实测结果 |
|---|---|---|---|---|
| **USB 3.0 Hub** `GL3510-OSY52` | `C7501408` | `05E3:0626` (5Gbps SS) + `05E3:0610` (USB 2.0) | — | ✅ 5Gbps 正常枚举（**注意主控 Type-C 正反面，见 §6.1**） |
| **HDMI 采集卡** `MS2130` + `GD25Q16ESIG` | `C5905137` + `C2693492` | `345F:2130` (`C1-1 USB3 Video` + `C1-1 USB3 Audio` + `HID MI_04`) | `534D:2130` (`MS213x-ROM`，空 Flash 仅枚举刷机口、不出视频流) | ✅ 刷入 `2025-02-26` 固件后支持 **1K60 / 2K50 / 2.5K50 无损 YUY2** + 48kHz 立体声音频；Bulk 端点 `EP 0x83` (`1024B`, payload `15360B`) |
| **双 USB 主控** `CH32V203C8T6` | `C3001172` | **Host A (`USBD`)**: `1A86:FE0C` (`COMx`, `OMNIKVM-R4-001`)<br>**Target B (`USBFS`)**: `1A86:FE01` (`OmniKVM HID KBM`) | `4348:55E0` (WCH 出厂 USB ISP Bootloader) | ✅ 24MHz 外部晶振锁相 `96MHz/48MHz` (`clk:"hse24"`)；Win/Android 实测 RTT **`0.29–1.0ms`**；鼠标 15-bit 绝对坐标 1:1 精准命中 |
| **电源与孤岛隔离** | `SY8089A` + `AMS1117` + 2×`EL357N` | — | — | ✅ `D1` 电源灯常亮；`D2` 上电闪 3 次 + 2s 心跳；`PB0/PB1` 上电强制低电平防误触发 ATX |

### 1.2 MS2130 固件实测分辨率与 EDID 能力（`ms2130_20250226.bin`）

- **被控端 HDMI EDID 声明**：原生首选 `1920×1080@60Hz`，扩展块内置 `2560×1440@60Hz` / `2560×1440@50Hz`（HDMI 1.4 硬件最高接收 4K@30Hz）。
- **USB 3.0 采集输出（YUY2 无损 / MJPEG）**：
  - `1920×1080 @ 60fps`（1K 16:9，默认，延迟最低）
  - `1920×1200 @ 60fps`（1K 16:10，平板比例）
  - `2560×1440 @ 50fps`（2K 16:9，清晰流畅）
  - `2560×1600 @ 50fps`（2.5K 16:10，最贴合 3:2 平板屏幕）
  - *（注：芯片 UVC 描述符虽含 `3840×2160@18fps`，但 18fps 过卡，Windows 与 Android 客户端均主动屏蔽 4K，专注 1K60 / 2K50 高帧体验）*

### 1.3 CH32V203C8T6 完整引脚与时钟映射（已实板验证）

| 引脚 | 网络名 | 功能 | 固件配置说明 |
|---|---|---|---|
| `Pin 5 / 6` | `OSC_IN / OSC_OUT` | 外部 `24.000 MHz` 晶振 (`Y_MCU`, `C70590`) | `HSE/2 × 8 = 96.000 MHz` SYSCLK，`PLL/2 = 48.000 MHz` USBCLK（含 HSI 96MHz 自动回退） |
| `PA11 / PA12` (Pin 32/33) | `MCU_USB_N / P` | **`USBD`** → GL3510 Port 4 → Host A | USB CDC 虚拟串口（Win10/11 免驱 `usbser.sys`，Android `UsbManager` 直连），同时也是 WCH 原厂 USB ISP 口 |
| `PB6 / PB7` (Pin 42/43) | `TGT_USB_D_N / P` | **`USBFS`** → `J_TGT_USBC` → Target B | 原生复合 HID：IF0 Boot 键盘 (`EP1`, 4ms, 63B) + IF1 15-bit 绝对鼠标+滚轮 (`EP2`, 2ms, 72B) |
| `PA0` (Pin 10) | `VBUS_TGT_SENSE` | 被控端 USB 5V 供电检测 | 外置 `8.2k / 10k` 分压（`2.75V`），软件配置 `GPIO_Mode_IN_FLOATING` |
| `PA1` (Pin 11) | `MCU_LED_ACT` | `D2` 红色活动指示灯 (`1kΩ → GND`) | **高电平点亮**：上电闪 3 次，运行中 2s 心跳，收到指令快闪 50ms |
| `PB0` (Pin 18) | `ATX_PWR_CTRL` | `U_ISO_PWR` (`EL357N`) → `J_ATX_4P` PWR | **高电平闭合**，上电 `GPIO_Init` 前先 `ResetBits` 强制拉低防误开机 |
| `PB1` (Pin 19) | `ATX_RST_CTRL` | `U_ISO_RST` (`EL357N`) → `J_ATX_4P` RST | **高电平闭合**，上电 `GPIO_Init` 前先 `ResetBits` 强制拉低 |
| `Pin 44 / 20` | `BOOT0 / BOOT1` | USB ISP 刷机模式选择 | `BOOT1` 固定下拉；按住 `SW_BOOT` + 点按 `SW_RST` 即进入 `4348:55E0` USB ISP |

---

## 2. 新板 / 重刷固件：单线 Type-C 一键双刷 SOP

**全流程无需任何外部烧录器（无需 WCH-Link、无需 CH341A 夹子），仅需主控端一根 5Gbps Type-C 数据线即可刷完 2 颗芯片（实测首板与二号板均 100% 一次通过）！**

### 2.1 刷写 CH32V203C8T6 双 USB 固件（约 10 秒）

1. **进刷机模式**：插上主控端 Type-C 线（确保插在 **5Gbps 正面**，设备管理器能看到 `05E3:0626`），**按住 `SW_BOOT` 不放 → 点按一下 `SW_RST` → 松开 `SW_BOOT`**。
2. **首次装驱动（每台 Windows 电脑仅需 1 次）**：
   - 运行 `.tools\zadig-2.9.exe` → `Options → List All Devices` → 选中 **`4348 55E0`** → 安装 **`WinUSB`** 驱动。
3. **编译（如需改代码）并烧录**：
   ```powershell
   # 如修改了 firmware\ch32v203_omnikvm 源码，先重新编译：
   .\.venv\Scripts\python.exe .\firmware\ch32v203_omnikvm\build.py

   # 烧录并自动重启（使用 wchisp v0.3.0 原生 WinUSB 版）：
   .\.tools\wchisp-v030\wchisp-win-x64\wchisp.exe flash .\firmware\ch32v203_omnikvm\build\omnikvm_ch32v203.bin
   ```
4. **验收**：2 秒刷完显示 `Verify OK`，`D2` 红灯快闪 3 下，Windows 出现 **`USB 串行设备 (COMx)`**（`VID_1A86&PID_FE0C\OMNIKVM-R4-001`），发 `{"cmd":"ping"}\n` 应返回 `{"ok":true,"pong":true,"fw":"4.0.0-ch32v203","clk":"hse24"}`。

> **CH32V203 工具链两大关键避坑（已固化在源码中）**：
> 1. **开源 GCC 中断栈坑**：`startup_ch32v20x_D6.S` 已将 `INTSYSCR (0x804)` 设为 `0x0`、`mstatus` 设为 `0x1888`，并在所有 ISR 上使用标准 `__attribute__((interrupt("machine")))`，完美适配开源 `xpack-riscv-none-elf-gcc`。
> 2. **`wchisp` 版本坑**：务必用 `.tools\wchisp-v030\` 的 `wchisp v0.3.0`（原生 WinUSB，不依赖闭源 `CH375DLL64.dll`）。

### 2.2 刷写 MS2130 板载 `GD25Q16ESIG` 固件（约 30 秒）

全新焊接的板子 `GD25Q16ESIG` 为空白 `0xFF`，MS2130 启动在内置 ROM 模式（`534D:2130`）。

1. **免拆刷入官方 USB3 固件**（走 MS2130 自带 USB HID `MI_04`，无需驱动）：
   ```powershell
   .\.tools\ms2130\bin\ms213x_flash.exe -w .\.tools\ms2130\ms2130_20250226.bin
   ```
2. 等进度条走完显示 `Successfully written and verified flash` 后，**拔掉再原方向重插一次主控端 Type-C 线**（冷启动 MS2130）。
3. **验收**：枚举为 **`C1-1 USB3 Video`** + **`C1-1 USB3 Audio`**（`VID_345F&PID_2130`）。

---

## 3. Windows 纯原生 C++ 客户端与 AI 协同架构

### 3.1 核心交付目录结构

| 文件 | 作用 |
|---|---|
| **[native_app/build/OmniKVMNative.exe](../native_app/build/OmniKVMNative.exe)** | **Windows 主力纯原生 C++ 客户端（~610 KB，零依赖、零个人硬编码）**：Direct3D 11 + MediaFoundation 无损 `YUY2`（支持 **`1K 60` ↔ `2K 50`** 无闪烁热切换）、Win32 直连串口（`RTT ~0.3–0.5ms`）、`WH_KEYBOARD_LL` 窗口态系统键接管、WASAPI 48kHz 音频直通、单/双指针、悬浮虚拟键盘、**工具栏蓝色 `AI接入`（全能力+MCP+HTTP 完整引导提示词 & 本机自适应 MCP JSON）**、**双向中英文剪贴板 + 拖拽传文件**、内置 `127.0.0.1:8765` 本地桥接 |
| **[native_app/build/OmniKVMTargetAgent.exe](../native_app/build/OmniKVMTargetAgent.exe)** | **Windows 被控端同步代理（~352 KB，`/MT` 静态编译）**：支持 OpenSSH `--stdio` 零开放端口模式与免 SSH 局域网 TCP 模式 |
| **[android_app/release/OmniKVM-One-Android.apk](../android_app/release/OmniKVM-One-Android.apk)** | **全新 Android 平板原生客户端（~8.3 MB，零 NDK 依赖）**：纯 Kotlin 直连 MS2130 Bulk UVC + CH32V203 CDC + 48kHz USB 音频（详见 §4） |
| [native_app/build_native.bat](../native_app/build_native.bat) | 一键 MSVC 2022 编译并打包 `native_app/build/` |
| [firmware/ch32v203_omnikvm/](../firmware/ch32v203_omnikvm/) | CH32V203C8T6 双 USB 开源 GCC 固件源码与预编译 `.bin` |
| [software/mcp_server.py](../software/mcp_server.py) | 标准 stdio **AI MCP Server**（15 个硬件操控与同步配置工具，与 `OmniKVMNative.exe` 并行零冲突） |
| [software/omnikvm_sync_agent.py](../software/omnikvm_sync_agent.py) | 跨平台标准库双向同步代理（Linux Wayland/X11、macOS、Windows） |
| [software/web_app.py](../software/web_app.py) | 跨平台备用 Web 控制台（FastAPI + WebSocket） |
| [software/tests/test_omnikvm.py](../software/tests/test_omnikvm.py) | 自动化验证套件（`pytest` 6/6 全通过） |

### 3.2 Windows 端日常操控与 1K / 2K 切换
- **启动**：直接双击 [OmniKVMNative.exe](../native_app/build/OmniKVMNative.exe)（无需 Python，无需安装）。
- **工具栏**：
  - **`全屏F11`**：进入/退出全屏；**`右Ctrl + 右Alt`** 随时释放键盘接管。
  - **`1K 60` ↔ `2K 50`**：在 `1920×1080 @ 60fps` 与 `2560×1440 @ 50fps` 无损 `YUY2` 间一键热切换（不重建 D3D11 交换链，后台线程零卡顿）。
  - **`虚拟键盘` / `单指针` / `声音:开` / `协同:连` / `AI接入` / `硬件键入` / `截图` / `F2` / `DEL` / `F12` / `Ctrl+Alt+Del` / `桌面TTY1` / `终端TTY3` / `清卡键` / `ATX开关` / `重启` / `5s强断`**。
- **新版 `AI接入` 按钮（`agent_kit.h` / `agent_dialog.h` / `GET /api/agent_kit`）**：
  - 点击 **`AI接入`** 可一键复制「完整 AI 接入提示词」或「本机自适应 MCP 配置 JSON」。
  - 提示词会向任意 AI Agent 清晰介绍 OmniKVM-One 的全部软硬件能力、15 个 MCP 工具、8 个本地 HTTP 接口、协同同步配置与安全守则，粘贴后用户直接提出想让 AI 完成的任务即可。

### 3.3 双向中文剪贴板与拖拽传文件（`omnikvm_sync.ini`，本地不入库）

| 被控电脑类型 | 传输模式 (`omnikvm_sync.ini`) | 说明 |
|---|---|---|
| **Linux / Bazzite / macOS** | `mode=ssh` | 隐藏 SSH 管道拉起 `~/.local/bin/omnikvm_sync_agent.py --stdio`（零开放端口、不动只读根目录 `/`；支持 `~/.ssh/config` 别名） |
| **Windows 被控机** | `mode=ssh` 或 `mode=tcp` | 已开 OpenSSH 走 `OmniKVMTargetAgent.exe --stdio`；无 SSH 时双击 `OmniKVMTargetAgent.exe` 走 `mode=tcp` + Token |
| **无网 / BIOS / 陌生机** | `mode=off` | 纯硬件模式，用 **`硬件键入`** 走 CH32V203 USB HID 模拟物理敲键盘 |

---

## 4. Android 平板原生客户端（`android_app/`）架构与运维 SOP

已在 **联想 TB522FU 平板（骁龙 8 Elite · `3840×2560` 3:2 屏 · Android 16 / API 36）** 实机验证 **1080P 61fps YUY2 + HID 0.3–0.6ms + 48kHz USB 音频** 全部跑通。

### 4.1 模块清单与核心技术设计

| 源码文件 | 职责与核心设计 |
|---|---|
| [UvcVideoEngine.kt](../android_app/app/src/main/java/com/omnikvm/android/UvcVideoEngine.kt) | **纯 Kotlin 零 NDK UVC 1.1 Bulk 视频引擎**：解析 `MS2130` 原始 USB 描述符，**只 claim Video 接口（IF0 VC + IF1 VS），绝不占用 Audio 接口（IF2/IF3）**；`VS_PROBE/COMMIT` 协商后以 **24 深度直接 `ByteBuffer` `UsbRequest` 队列** 读 `Bulk EP 0x83`（精确匹配 `dwMaxPayloadTransferSize=15360`）；内置 `1K 16:9` / `1K 平板 (1920×1200)` / `2K 16:9 (2560×1440)` / `2K 平板 (2560×1600)` 4 档（自动屏蔽 4K18），USB 2.0 自动回退 MJPEG |
| [KvmGlRenderer.kt](../android_app/app/src/main/java/com/omnikvm/android/KvmGlRenderer.kt) | **OpenGL ES 3.0 BT.709 GPU 渲染器**：`GL_RGBA8 (W/2 × H)` 直接上传原始 YUY2 零 CPU 转码 + 双线性亚像素插值；**无锁三缓冲**（`writeBuf / readyBuf / drawBuf`）保障 2K 400MB/s 采集零撕裂零阻塞；支持 **`铺满平板` / `原始比例` / `等比裁切`** 三档画面适配与 1:1 坐标反算 |
| [Ch32HidController.kt](../android_app/app/src/main/java/com/omnikvm/android/Ch32HidController.kt) | **零依赖 USB CDC-ACM 驱动**：直连 `1A86:FE0C`（`115200 8N1` + DTR/RTS），支持鼠标移动合并队列防堆积、6KRO 键盘、ASCII 键入、ATX 控电与 1.8s 状态/RTT 心跳 |
| [HidKeyMap.kt](../android_app/app/src/main/java/com/omnikvm/android/HidKeyMap.kt) | Linux evdev 物理 `scanCode` + Android `KeyCode` + ASCII → USB HID Usage ID 全量映射（绕过安卓中文输入法） |
| [UsbAudioEngine.kt](../android_app/app/src/main/java/com/omnikvm/android/UsbAudioEngine.kt) | 自动识别系统 `TYPE_USB_DEVICE` (`C1-1 USB3 Video`) 音频输入，48kHz 立体声 PCM16 `AudioRecord → 低延迟 AudioTrack` 直通输出 |
| [VirtualKeyboardView.kt](../android_app/app/src/main/java/com/omnikvm/android/VirtualKeyboardView.kt) | 深色悬浮全功能 PC 软键盘（`Esc`、`F1–F12`、粘滞 `Ctrl/Shift/Alt/Win`、方向键、`Ctrl+Alt+Del`、`Win+R`、`Alt+F4`、`TTY1`） |
| [MainActivity.kt](../android_app/app/src/main/java/com/omnikvm/android/MainActivity.kt) | 横屏沉浸式主控：串行 USB 权限申请、可收起顶部暗黑工具栏、`直点模式/触控板`、分辨率与比例记忆、外接键鼠全透传、**`2×2` 全透明自定义 `PointerIcon` 消除双鼠标光标** + **`锁鼠标` (`PointerCapture`)** |

### 4.2 Android 10–16 开发实机三大避坑记录
1. **UVC 设备必须有 `CAMERA` 权限**：Android 10+（含 Android 16）对包含 `USB_CLASS_VIDEO (class 14)` 的 USB 设备强制校验 `android.permission.CAMERA` 运行时权限；若未声明或未授权，`UsbManager.requestPermission()` 会在 ~80ms 内直接静默返回 `granted=false` 且不弹窗！本工程已在 `AndroidManifest.xml` 与 `MainActivity.kt` 中自动申请。
2. **自定义透明 `PointerIcon` 消除双鼠标**：在联想 ZUI 等国产平板系统上，`PointerIcon.TYPE_NULL` 可能回退成系统默认箭头；改用 `2×2` 全透明 `ARGB_8888 Bitmap` 创建自定义 `PointerIcon` 并在 `onResolvePointerIcon` 返回即可彻底隐藏视频区本地光标（滑回顶部工具栏自动恢复箭头），同时保留 **`锁鼠标`** (`requestPointerCapture()`) 供游戏/无边界拖拽使用。
3. **本机编译与无线 ADB 推送速查**：
   ```powershell
   # 环境路径（本机已配齐）：JDK 21 / Android SDK 35 (D:\tools\android-sdk) / Gradle 8.11.1 / ADB (D:\tools\platform-tools\adb.exe)
   $env:JAVA_HOME = 'C:\Users\xuyang\Tools\jdk-21.0.9+10'
   $env:ANDROID_HOME = 'D:\tools\android-sdk'
   cd D:\project\jia_li_chuang\android_app
   D:\tools\gradle-8.11.1\bin\gradle.bat :app:assembleDebug --no-daemon

   # 同步更新预编译发行包（用于 GitHub 分发）：
   Copy-Item -Force app\build\outputs\apk\debug\app-debug.apk release\OmniKVM-One-Android.apk

   # 无线 ADB 安装与查看日志：
   D:\tools\platform-tools\adb.exe connect <平板IP>:<端口>
   D:\tools\platform-tools\adb.exe install -r -t release\OmniKVM-One-Android.apk
   D:\tools\platform-tools\adb.exe logcat -s OmniKVM-App:V OmniKVM-UVC:V OmniKVM-CH32:V OmniKVM-Audio:V
   ```

---

## 5. AI MCP Server 接入与串口协议速查

### 5.1 暴露的 MCP 工具清单（共 15 个）

| 工具名 | 参数 | 说明 |
|---|---|---|
| `kvm_screenshot` | `max_width=1280` | 抓取被控端真实 HDMI 画面（PNG），坐标统一为 `0.0~1.0` 归一化 |
| `kvm_status` | 无 | 查询硬件模式、`COM` 口、`VBUS_B`、`HID` 就绪、键盘 LED、协同状态及 `RTT` |
| `kvm_mouse_move` | `x, y` (`0.0~1.0`) | 移动硬件绝对坐标鼠标 |
| `kvm_mouse_click` | `x, y, button="left"\|"right"\|"middle", double=False` | 单击 / 双击 / 右键 / 中键 |
| `kvm_mouse_drag` | `x1, y1, x2, y2, button="left", steps=12` | 平滑拖拽 |
| `kvm_mouse_scroll` | `x, y, delta` | 鼠标滚轮 |
| `kvm_type_text` | `text, press_enter=False, delay_ms=12` | 通过原生 USB HID 键盘输入 ASCII 文本 |
| `kvm_key_press` | `combo, hold_ms=35` | 快捷键组合（`F2`、`Del`、`F12`、`Win`、`Alt+Tab`、`Ctrl+Alt+Del`、`Win+R` 等） |
| `kvm_hid_reset` | 无 | 紧急释放所有按下状态的键盘与鼠标按键 |
| `kvm_atx_power` | `action="power"\|"force_off"\|"reset", ms=None` | 物理控制被控端主板开关机/重启（光耦隔离） |
| `kvm_sync_get_config` | 无 | 读取当前协同配置与自动发现的本机 `~/.ssh/config` / `known_hosts` / `.pub`（绝不读私钥） |
| `kvm_sync_set_config` | `enabled, mode, ssh_target, remote_agent, tcp_host, tcp_port, token, max_auto_pull_mb` | 热更新并持久化 `omnikvm_sync.ini` |
| `kvm_sync_push_file` | `local_path` | 将本机文件经协同通道直接推送到被控端桌面 |
| `kvm_net_share` / `kvm_ms2130_power` | `enabled` | 兼容保留接口（Rev 4.0 为空操作） |

### 5.2 串口 JSON 协议速查（CH32V203 `115200 8N1`，每行 `\n` 结尾）

```json
{"cmd":"ping"}                                              -> {"ok":true,"pong":true,"fw":"4.0.0-ch32v203","clk":"hse24"}
{"cmd":"status"}                                            -> {"ok":true,"board":"OmniKVM-One-Rev4","fw":"4.0.0-ch32v203","vbus_b":true,"target_power":true,"hid_ready":true,"kb_leds":0,"uptime_ms":12345}
{"cmd":"mouse_abs","x":16384,"y":16384,"buttons":0,"wheel":0} -> {"ok":true,"hid_sent":true}
{"cmd":"mouse_click","x":16384,"y":16384,"button":1,"double":false} -> {"ok":true,"hid_sent":true}
{"cmd":"key_report","mod":0,"keys":[4,0,0,0,0,0]}           -> {"ok":true,"hid_sent":true}
{"cmd":"key_release"}                                       -> {"ok":true,"hid_sent":true}
{"cmd":"hid_reset"}                                         -> {"ok":true}
{"cmd":"atx","action":"power","ms":300}                     -> {"ok":true,"atx":"power","ms":300}
{"cmd":"led","mode":"blink"|"on"|"off"|"auto"}              -> {"ok":true}
```

---

## 6. 已知硬件特性、故障排查与下代硬件规划

### 6.1 Rev 4.0 已知硬件特性
1. **主控端 Type-C 正反面（单通道 5Gbps）**：Rev 4.0 省略 USB 3.0 MUX 仅接单组 SuperSpeed 通道。**若插上只枚举出 USB 2.0（`05E3:0610`）而看不到 `C1-1 USB3 Video` 或 `MS2130` 报 Code 43，将主控端 Type-C 插头翻面 180° 重插即可恢复 5Gbps（`05E3:0626`）。**
2. **被控端 `J_TGT_USBC`**：USB 2.0 Full Speed，物理隔离 `VBUS` 零倒灌，正反盲插均可用。

### 6.2 常见问题速查

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 打开画面报 `Timeout starting video source` | MS2130 处于空白 Flash ROM 模式（`534D:2130`） | 按 §2.2 刷入 `ms2130_20250226.bin` 并冷拔插 Type-C |
| 看不到 `C1-1 USB3 Video` 或平板帧率只有 ~10fps | 主控端 Type-C 插反（落回 USB 2.0）或线材非 5Gbps | 翻面 180° 重插，确认使用全功能 5Gbps/10Gbps Type-C 线 |
| 平板端弹出 USB 权限但视频一直待机 | 未授予 Android `CAMERA` 权限（Android 10+ UVC 硬性要求） | 允许 App 的相机权限，再点顶部栏 **`重连`** |
| 平板端看到双份鼠标 | 系统外接鼠标手势穿透 | 确认已升级到最新版 APK（含 `2×2` 透明光标），或点工具栏 **`锁鼠标`** |
| 偶尔按键卡住 | 窗口失焦或热拔插 | 点工具栏 **`清卡键` / `释键`** 或调用 MCP `kvm_hid_reset()` |

### 6.3 未来 Rev 4.2 PCB 改进备忘
- 在 `J_HOST_USBC` 增加 1 颗 USB 3.0 2:1 MUX（如 `VL160` / `HD3SS3212`）+ CC 极性切换，实现主控端 5Gbps 正反盲插。
- 预留 2 个微型 `SWD` 测试点（`SWDIO/SWCLK`）方便后续深度单步调试。

---

## 7. 项目圆满结项总复盘：成功里程碑与全链路踩坑记录（下块板子必读）

### 7.1 核心成功里程碑（全部实板 / 实机验收通过）
1. **硬件零飞线一次点亮（2/2 全良率）**：从 Rev 1 → Rev 3.1（¥1,098 且缺货）重构为 **Rev 4.0 Pocket（`64×48mm` 4 层 0-THT 纯贴片，全现货实付 ~¥599）**，首板与二号板（CH32V203 UID `CD-AB-CC-9B-BF-BE-58-06`）均上电零故障一次点亮。
2. **单根 Type-C 免烧录器一线双刷**：仅靠一根主控 Type-C 线完成 `CH32V203C8T6`（WCH USB ISP）+ `MS2130` 板载 `GD25Q16ESIG`（USB HID `MI_04`）双芯片全量烧录与校验，实板 10 秒 + 30 秒搞定。
3. **Rev 4.1 紧配薄壳闭环迭代**：结合首版实装反馈，将外壳优化至 `68.4×52.4×12.2mm`、`64.4×48.4mm` 紧配内腔、加宽外沉台 USB-C/HDMI 开口、4 根 `Ø2.42mm` 顶盖穿板柱锁死 PCB + 底面直拧常见 **NVMe M2 螺丝**，布尔零干涉且 100% 水密。
4. **Windows 纯原生极限低延迟端**：`OmniKVMNative.exe`（610 KB 零依赖），实现 `1K 60` ↔ `2K 50` 无损 YUY2 热切换、GPU ~1.0ms、串口 RTT `0.28–0.5ms`、`WH_KEYBOARD_LL` 无视中文输入法、WASAPI 48kHz 音频、双向中英文剪贴板/拖拽传文件、以及 15 工具 MCP + 全能力 `AI接入` 中心。
5. **Android 平板原生端跨端落地**：纯 Kotlin 零 NDK 依赖直连 `MS2130` Bulk UVC + `CH32V203` CDC + 48kHz USB 音频，在联想 TB522FU（Android 16 / 3.8K 3:2 屏）实测 **`1920×1080 61fps YUY2` + `HID 0.3–0.6ms` + `2K50 / 2.5K50` 平板比例满屏 + 隐藏双光标单指针** 全部丝滑运行，已开源发布于 `https://github.com/a775828b-dot/OmniKVM-One`。

### 7.2 跨阶段全链路「踩坑 → 根因 → 永久解法」总表

| 领域 | 踩过的坑 | 根本原因 | 永久解法（下个项目直接照抄） |
|---|---|---|---|
| **芯片选型与供应链** | 网上查有货的 `VL817` / `CH340C` 传到嘉立创 SMT 变红色「邮寄」 | 立创商城库存 ≠ 嘉立创 SMT 贴片库存；管装芯片会被自动替换成 0 库存转编带料号 | **画板前先传测试 BOM 到 `jlc-smt.com/bom` 跑通「100% 现货、0 邮寄」再开画** |
| **芯片数据手册** | 搜索摘要误称 `CH32V203 PB6/PB7` 只是 I2C；手写 C 编号多次串号 | 二手资料不准、凭记忆写料号极易出错 | **必须下载原厂 PDF 逐脚核对；所有 C 编号经 `jlc-smt.com` 回显五要素校验** |
| **芯片未公开参数** | `GL3510` 内部 DCDC 基准 `V_FB` 手册未写明 | 猜分压电阻可能导致核心过压烧片 | **直接采用手册明确给出的外置稳压器模式（`SY8089AAAC` 精确输出 `1.200V`）** |
| **PCB 工艺成本** | 4 层板默认 0.20mm 过孔加收 ¥200+ 小孔费；导入连接器定位柱报 DRC 短路 | 嘉立创 4 层免费过孔下限为 `0.30mm`；EasyEDA 无铜定位孔误设为 PTH | **脚本强制锁定 `0.30/0.45mm` 过孔，自动将无引脚定位孔转为 `NPTH`** |
| **USB 3.0 正反插** | 主控端 Type-C 插反一面退回 USB 2.0 导致 MS2130 无法 60fps 出图 | 省掉了 USB 3.0 2:1 MUX 仅接单组 SuperSpeed 差分对 | **下代 USB 3.0 板子直接加 1 颗 `VL160`/`HD3SS3212` + CC 切换实现盲插** |
| **SMT 3D 方向** | `SY8089` / `CH32V203` / `AMS1117` / `S8050` 在嘉立创 3D 里旋转角度偏差 90°/180° | KiCad 封装 0° 定义与嘉立创卷带基准角不同 | **复用已验证的 16 项角度补偿表，上传后必须放大核对紫点并点「存档当前操作」** |
| **3D 外壳实装** | 首版壳 PCB 晃动、壳厚冗余、USB-C 粗胶套顶壳插不进、长螺丝不好找 | 仅按连接器金属壳开孔未算胶套包络；内腔余量过大；选了冷门 `M2.5×12` | **内腔单边 `0.20mm` 紧配 + 顶盖穿板定位柱直抵下盖 + 接口外侧 `0.6mm` 沉台倒角 + 统一用常见 NVMe `M2` 螺丝直拧** |
| **RISC-V GCC 固件** | 标准开源 `xpack-riscv-none-elf-gcc` 编译 WCH 工程后进中断直接硬死机 | WCH 原厂启动文件开启 `INTSYSCR=0x3` 硬件压栈（仅兼容魔改 MounRiver GCC） | **启动汇编将 `0x804` 置 `0x0`、`mstatus=0x1888`，所有 ISR 声明 `interrupt("machine")`** |
| **Windows 刷机工具** | `wchisp nightly` 报缺闭源 `CH375DLL64.dll`；空片 MS2130 打不开画面 | 新版默认走 WCH 闭源 DLL；空 Flash 启动在 ROM 模式 `534D:2130` | **锁定 `wchisp v0.3.0` + Zadig `WinUSB`；MS2130 用 `ms213x_flash` 刷完必须冷拔插** |
| **ATX 防误触发** | 串口 DTR/RTS 直连光耦会导致电脑开关串口/重启时误触发目标机开关机 | 操作系统打开/关闭串口自动翻转 DTR/RTS | **严禁串口流控脚直推光耦；必须走 MCU 协议指令 + 上电初始化前先 `ResetBits` 拉低** |
| **Android UVC 权限** | Android 10–16 申请 MS2130 USB 权限时 80ms 静默返回 `granted=false` 且不弹窗 | 系统强制要求访问 `USB_CLASS_VIDEO (14)` 设备必须声明并授予 `CAMERA` 权限 | **在 `AndroidManifest.xml` 声明并在扫描 USB 前先动态申请 `android.permission.CAMERA`** |
| **Android 音视频并行** | 同时要 1080P60 视频与 48kHz USB 音频时容易互斥抢占 | 若 UVC 引擎把 Audio 接口一起 claim 会踢掉内核 `snd-usb-audio` | **UVC 仅 claim IF0(VC)+IF1(VS)，绝不触碰 IF2/IF3(Audio)，由系统原生 `AudioRecord` 采集** |
| **Android 双指针** | 外接鼠标在国产平板 ROM（联想 ZUI）上 `PointerIcon.TYPE_NULL` 仍露出系统箭头 | 部分 OEM ROM 把 `TYPE_NULL` 回退为默认光标 | **在 `onResolvePointerIcon` 返回 `2×2` 全透明自定义 `Bitmap PointerIcon` + 配套 `PointerCapture` 硬件锁鼠标** |
| **Android 高带宽 2K** | 2K 50fps YUY2 达 `368~410 MB/s`，单缓冲锁竞争易掉帧 | USB Bulk 线程拷贝与 GL 上传争抢同一把锁、URB 队列深度不足 | **匹配 `dwMaxPayloadTransferSize (15360B)` + 24 深度直接 `ByteBuffer` 队列 + OpenGL 无锁三缓冲** |

