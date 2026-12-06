# OmniKVM-One Rev 4.0 实板调试、一线双刷与软件/MCP 运维交接文档

> **项目状态**：首板回板 **100% 一次点亮、零飞线、零硬件修改**，已完成双芯片固件烧录、1080P60 HDMI 实测采图（NUC9 Bazzite Linux）、CH32V203 原生 15-bit 绝对坐标鼠键实测命中、低延迟 Web 控制台与 AI MCP 联调。
> **关联制板文档**：[HANDOFF_JLCPCB_PCB_SMT_3DP_PLAYBOOK.md](./HANDOFF_JLCPCB_PCB_SMT_3DP_PLAYBOOK.md)（嘉立创 4 层板打样 / SMT / 3D 外壳避坑全流程）

---

## 1. 硬件架构与实板验证清单

### 1.1 板上 3 颗主芯片 + 实测枚举结果

| 模块 / 芯片 | 料号 | 正常状态 USB VID:PID | 刷机/出厂空片 VID:PID | 实板实测结果 |
|---|---|---|---|---|
| **USB 3.0 Hub** `GL3510-OSY52` | `C7501408` | `05E3:0626` (5Gbps SS) + `05E3:0610` (USB 2.0) | — | ✅ 5Gbps 正常枚举（**注意 Type-C 正反面，见 §5.1**） |
| **HDMI 采集卡** `MS2130` + `GD25Q16ESIG` | `C5905137` + `C2693492` | `345F:2130` (`C1-1 USB3 Video` + `C1-1 USB3 Audio` + `HID MI_04`) | `534D:2130` (`MS213x-ROM`，空 Flash 仅枚举刷机口、不出视频流) | ✅ 刷入 `2025-02-26` 固件后 1920×1080@60fps 无损出图 + 48kHz 立体声音频 |
| **双 USB 主控** `CH32V203C8T6` | `C3001172` | **Host A (`USBD`)**: `1A86:FE0C` (`COMx`, `OMNIKVM-R4-001`)<br>**Target B (`USBFS`)**: `1A86:FE01` (`OmniKVM HID KBM`) | `4348:55E0` (WCH 出厂 USB ISP Bootloader) | ✅ 24MHz 外部晶振锁相 96MHz/48MHz；串口 RTT `0.6~1.4ms`；被控端 4ms 轮询 ACK；鼠标绝对坐标 1:1 精准命中 |
| **电源与孤岛隔离** | `SY8089A` + `AMS1117` + 2×`EL357N` | — | — | ✅ `D1` 电源灯常亮；`D2` 上电闪 3 次 + 2s 心跳；`PB0/PB1` 上电强制低电平防误触发 ATX |

### 1.2 CH32V203C8T6 完整引脚与时钟映射（已实板验证）

| 引脚 | 网络名 | 功能 | 固件配置说明 |
|---|---|---|---|
| `Pin 5 / 6` | `OSC_IN / OSC_OUT` | 外部 `24.000 MHz` 晶振 (`Y_MCU`, `C70590`) | `HSE/2 × 8 = 96.000 MHz` SYSCLK，`PLL/2 = 48.000 MHz` USBCLK（含 HSI 96MHz 自动回退） |
| `PA11 / PA12` (Pin 32/33) | `MCU_USB_N / P` | **`USBD`** → GL3510 Port 4 → Host A | USB CDC 虚拟串口（Win10/11 免驱 `usbser.sys`），同时也是 WCH 原厂 USB ISP 口 |
| `PB6 / PB7` (Pin 42/43) | `TGT_USB_D_N / P` | **`USBFS`** → `J_TGT_USBC` → Target B | 原生复合 HID：IF0 Boot 键盘 (`EP1`, 4ms, 63B) + IF1 15-bit 绝对鼠标+滚轮 (`EP2`, 2ms, 72B) |
| `PA0` (Pin 10) | `VBUS_TGT_SENSE` | 被控端 USB 5V 供电检测 | 外置 `8.2k / 10k` 分压（`2.75V`），软件配置 `GPIO_Mode_IN_FLOATING` |
| `PA1` (Pin 11) | `MCU_LED_ACT` | `D2` 红色活动指示灯 (`1kΩ → GND`) | **高电平点亮**：上电闪 3 次，运行中 2s 心跳，收到指令快闪 50ms |
| `PB0` (Pin 18) | `ATX_PWR_CTRL` | `U_ISO_PWR` (`EL357N`) → `J_ATX_4P` PWR | **高电平闭合**，上电 `GPIO_Init` 前先 `ResetBits` 强制拉低防误开机 |
| `PB1` (Pin 19) | `ATX_RST_CTRL` | `U_ISO_RST` (`EL357N`) → `J_ATX_4P` RST | **高电平闭合**，上电 `GPIO_Init` 前先 `ResetBits` 强制拉低 |
| `Pin 44 / 20` | `BOOT0 / BOOT1` | USB ISP 刷机模式选择 | `BOOT1` 固定下拉；按住 `SW_BOOT` + 点按 `SW_RST` 即进入 `4348:55E0` USB ISP |

---

## 2. 二号板（或重刷固件）单线 Type-C 一键刷机 SOP

**全流程无需任何外部烧录器（无需 WCH-Link、无需 CH341A 夹子），仅需主控端一根 Type-C 数据线即可刷完 2 颗芯片！**

### 2.1 刷写 CH32V203C8T6 双 USB 固件（约 10 秒）

1. **进刷机模式**：插上主控端 Type-C 线（确保插在 **5Gbps 正面**，设备管理器能看到 `05E3:0626`），**按住 `SW_BOOT` 不放 → 点按一下 `SW_RST` → 松开 `SW_BOOT`**。
2. **首次装驱动（每台 Windows 电脑仅需 1 次）**：
   - 双击运行 `.tools\zadig-2.9.exe` → 菜单 `Options → List All Devices`
   - 选中 USB ID 为 **`4348 55E0`** 的设备 → 目标驱动保持 **`WinUSB`** → 点 `Install Driver`
3. **编译（如需改代码）并烧录**：
   ```powershell
   # 1. 如修改了 firmware\ch32v203_omnikvm 源码，先重新编译：
   .\\.venv\Scripts\python.exe .\\firmware\ch32v203_omnikvm\build.py

   # 2. 烧录并自动重启（务必使用 wchisp v0.3.0，自带 WinUSB 支持，无需 CH375DLL64.dll）：
   .\\.tools\wchisp-v030\wchisp-win-x64\wchisp.exe flash .\\firmware\ch32v203_omnikvm\build\omnikvm_ch32v203.bin
   ```
4. **验收**：2 秒刷完后 `D2` 红灯快闪 3 下，Windows 自动出现免驱 **`USB 串行设备 (COMx)`**（`VID_1A86&PID_FE0C\OMNIKVM-R4-001`）。

> **CH32V203 工具链两大关键避坑（已固化在源码中）**：
> 1. **开源 GCC 中断栈坑**：WCH 原厂 `startup_ch32v20x_D6.S` 默认开启硬件压栈 `INTSYSCR (0x804) = 0x3`（仅适配魔改 MounRiver GCC 的 `WCH-Interrupt-fast`）。使用标准开源 `xpack-riscv-none-elf-gcc` 时，**必须**将 `0x804` 设为 `0x0` 并在所有 ISR 上使用标准 `__attribute__((interrupt("machine")))`，同时将 `mstatus` 设为 `0x1888`（保持 M-mode）。本项目 [startup_ch32v20x_D6.S](../firmware/ch32v203_omnikvm/startup_ch32v20x_D6.S) 已做好处理。
> 2. **`wchisp` Windows 版本坑**：`wchisp nightly` 默认先找 WCH 闭源 `CH375DLL64.dll`，而 **`wchisp v0.3.0`**（位于 `.tools\wchisp-v030\`）原生走 `WinUSB`，配合 Zadig 零依赖直接刷。

### 2.2 刷写 MS2130 板载 `GD25Q16ESIG` 固件（约 30 秒）

全新焊接回来的板子 `GD25Q16ESIG` 为空白 `0xFF`，MS2130 会启动在内置 ROM 模式（`534D:2130`），此时浏览器打开摄像头会报 `Timeout starting video source`。

1. **直接免拆刷入官方 2025-02-26 USB3 固件**（走 MS2130 自带 USB HID `MI_04`，无需装任何驱动）：
   ```powershell
   .\\.tools\ms2130\bin\ms213x_flash.exe -w .\\.tools\ms2130\ms2130_20250226.bin
   ```
2. 等进度条走完显示 `Successfully written and verified flash` 后，**拔掉再原方向重插一次主控端 Type-C 线**（冷启动 MS2130）。
3. **验收**：设备变为 **`C1-1 USB3 Video`** + **`C1-1 USB3 Audio`**（`VID_345F&PID_2130`），直接出 1920×1080@60fps 画面！

---

## 3. 软件架构、延迟优化与日常使用

### 3.1 目录结构

| 文件 | 作用 |
|---|---|
| **[native_app/build/OmniKVMNative.exe](../native_app/build/OmniKVMNative.exe)** | **【主力推荐】549 KB 纯原生 C++ 通用客户端（零个人硬编码）**：Direct3D 11 + MediaFoundation 无损 `1080P60 YUY2` GPU 着色器直出（`GPU ~1.0ms`）、Win32 直连串口（`RTT ~0.3–0.5ms`）、`WH_KEYBOARD_LL` 窗口态系统键接管、WASAPI 48kHz 音频直通、悬浮虚拟键盘、**工具栏一键 `AI接入`（自动生成通用提示词 + 本机自适应 MCP JSON + 已有 SSH 自动发现）**、**双向中英文剪贴板 + 拖拽传文件** + 内置 `127.0.0.1:8765` 本地控制/协同热配桥接 |
| **[native_app/build/OmniKVMTargetAgent.exe](../native_app/build/OmniKVMTargetAgent.exe)** | **297 KB 零依赖 Windows 被控端同步代理（`/MT` 静态编译）**：同时支持双击 TCP 模式与 Windows OpenSSH `--stdio` 零开放端口模式，免安装、免 Python、零 VC++ 运行库依赖 |
| [native_app/build/omnikvm_sync.ini](../native_app/build/omnikvm_sync.ini) | 协同同步配置文件（新机器默认 `mode=off` 零硬编码；支持 `mode=ssh` / `mode=tcp` / `mode=off`，可由 AI Agent 调用 `POST /api/sync_config` 自动写入热生效，也可右键工具栏【协同】手动打开） |
| [native_app/build/omnikvm_sync_agent.py](../native_app/build/omnikvm_sync_agent.py) | 随构建自动打包进 `build/` 的跨平台标准库同步代理（源件在 [software/omnikvm_sync_agent.py](../software/omnikvm_sync_agent.py)，同时支持 Linux Wayland/X11、macOS、Windows 的 `--stdio` 与 `--listen` 模式） |
| [native_app/build_native.bat](../native_app/build_native.bat) | 一键 MSVC 2022 编译并打包便携分发目录 `native_app/build/`（源码在 `native_app/`：`main.cpp`、`video_d3d11.h`、`serial_hid.h`、`audio_wasapi.h`、`vkbd_window.h`、`sync_bridge.h`、`agent_kit.h`、`agent_dialog.h`、`mcp_bridge.h`、`hid_keymap.h`、`target_agent.cpp`） |
| [firmware/ch32v203_omnikvm/](../firmware/ch32v203_omnikvm/) | CH32V203C8T6 双 USB 固件（`main.c`、`usb_host/`、`usb_target/`、`build.py`） |
| [software/omnikvm/protocol.py](../software/omnikvm/protocol.py) | USB HID 键码表、绝对鼠标坐标归一化、JSON 指令序列化 |
| [software/omnikvm/video.py](../software/omnikvm/video.py) | MS2130 自动识别 + FFmpeg 零转码 MJPEG 常驻管道抓图引擎（无头 MCP 备用） |
| [software/omnikvm/device.py](../software/omnikvm/device.py) | 统一设备抽象：`SerialBackend`、`RemoteBackend`（自动桥接 `OmniKVMNative.exe` 或 `web_app.py`）、`SimulatorBackend` |
| [software/web_app.py](../software/web_app.py) | 跨平台备用 Web 控制台（FastAPI + WebSocket） |
| [software/mcp_server.py](../software/mcp_server.py) | 标准 stdio **AI MCP Server**（支持与 `OmniKVMNative.exe` 并行共享画面与键鼠） |
| [software/mcp_config.example.json](../software/mcp_config.example.json) | 可直接复制到 Cursor / Claude Desktop / T3 Code / Antigravity 的 MCP 配置模板 |
| [software/tests/test_omnikvm.py](../software/tests/test_omnikvm.py) | 端到端自动化测试（`pytest` 6/6 全通过） |

### 3.2 已落地的低延迟与操控优化

| 优化项 | 优化前 | 优化后 | 收益 |
|---|---|---|---|
| **鼠标回报率与防堆积** | 30ms 节流（33Hz）+ 每次移动额外查一次 `get_status()` | **VSync 同步 166Hz（6ms）+ 最新值合并队列**，去掉冗余串口 `flush()` 与状态回查；实测 CH32V203 `mouse_abs` 往返延迟 **`min 0.54ms / median 1.99ms / max 2.38ms`** | 延迟大幅下降，甩鼠标零堆积、按键/滚轮有序直发不丢点击 |
| **视频清晰度与帧率** | 页面打开默认连 `/stream.mjpg` 导致 10fps 二次 JPEG 压缩（糊 + 占满 CPU + 抢摄像头） | 硬件模式彻底关闭后台 `/stream.mjpg`，页面打开即自动直连浏览器原生 **MS2130 1920×1080 @ 60fps YUY2 GPU 硬解直出**（零转码、0% `ffmpeg` 占用） | 清晰度恢复原生无损 1080P60，画面丝滑不掉帧 |
| **拖拽与多键鼠标** | 仅支持单次 `mousedown` 点击，无法拖拽窗口或框选文字 | 完整透传 `buttons` 3-bit 掩码（左/右/中键按下+拖动+松开），松焦自动复位 | 完美支持拖拽窗口、划选文本、右键菜单、中键滚轮 |
| **物理键码防中文输入法干扰** | 基于 `e.key` 发送瞬时按下+松开，开中文输入法错乱、无法长按 | 基于物理 **`KeyboardEvent.code` → USB HID 6KRO** 完整 `keydown`/`keyup` 状态透传 | 微软拼音开启时依然 100% 准确；支持长按 `Backspace` / 方向键 / `WASD` / `Ctrl+Shift` 组合键 |
| **全屏与精准坐标映射** | 直接用容器宽高算比例，黑边导致全屏/非 16:9 指针偏移 | 自动计算 `<video>` 真实渲染内容区（Letterbox-Aware）+ `navigator.keyboard.lock()` 全屏按键锁定 + 本地指针隐藏开关 | 窗口 / 全屏 / 4:3 BIOS 画面均 **0 像素偏差**，全屏下 `Win`/`Alt+Tab`/`Esc` 直达被控端 |
| **串口断线自动恢复** | 拔插 Type-C 后进程报错需重启 | `SerialBackend` 检测异常后自动重新扫描并重连 `COMx` | 热插拔后自动恢复控制 |
| **人机并行零冲突架构** | 浏览器看画面时 MCP 无法打开 `COM3` 或 `C1-1 USB3 Video` | `mcp_server.py` 自动检测并桥接本地 `web_app.py`；浏览器将 `<video>` 帧经 canvas 15ms 回传给 `/api/screenshot.png` | **一边在浏览器 60fps 看画面，一边让 AI 通过 MCP 截屏并操控被控端，互不抢占！** |

### 3.3 启动客户端

- **【主力推荐】纯原生极限低延迟客户端（比 Windows 远程延迟更低）**：
  直接双击桌面快捷方式 `OmniKVM-One.lnk` 或 [OmniKVMNative.exe](../native_app/build/OmniKVMNative.exe)（430 KB 独立单文件，零依赖、零浏览器、零 Python）：
  - **画面**：MediaFoundation 强制 `MFVideoFormat_YUY2 1920×1080 @ 60fps` 无压缩直出 + Direct3D 11 HLSL BT.709 GPU 着色器 + `DXGI_SWAP_EFFECT_FLIP_DISCARD` (`ALLOW_TEARING`, `MaxFrameLatency=1`)，实测 GPU 管线 **`~1.0ms`**。
  - **键鼠**：Win32 直连串口（`COMMTIMEOUTS` 零尾部等待，实测串口 RTT **`0.28–0.47ms`**）+ `WH_KEYBOARD_LL` 底层硬件扫描码钩子（**窗口态也直接接管 `Win` / `Alt+Tab` / `PrtSc`**，100% 无视中文输入法）。
  - **快捷键与工具栏**：**`F11`** 进/出全屏；**`右Ctrl + 右Alt`** 随时释放键盘接管；顶部栏一键切换 **悬浮虚拟键盘**、`单指针`/`双指针`、`声音:开/关`、**`协同:连/关`（右键打开配置文件）**、`硬件键入`、原生 1080P PNG 截图、`桌面TTY1`、`终端TTY3`、`ATX` 开关机/重启/强断。
  - **内置 AI MCP 桥接**：运行期间自动在 `127.0.0.1:8765` 提供 `/api/status`、`/api/cmd`（实测 `0.94ms`）和 `/api/screenshot.png`（内存 YUY2 直出 WIC PNG，`~50ms`），`mcp_server.py` 无需关闭客户端即可并行操控！

### 3.4 通用 AI Agent 一键接入 & 自动部署 SSH / 双向剪贴板（零个人硬编码）

`OmniKVMNative.exe` 不再硬编码任何个人 IP/用户名，**任何人在任何 Windows 电脑上拷贝整个 `native_app/build/` 文件夹（880 KB）即可开箱即用**：

- **工具栏蓝色 `AI接入` 按钮**：点开「OmniKVM AI Agent 接入中心」，提供 3 个一键复制（且写入剪贴板时自动屏蔽回传，不会覆盖被控端剪贴板）：
  1. **`复制全能提示词 (控机+双向同步)`**：直接发给任意 AI Agent（Cursor / Claude / T3 Code / Antigravity / Codex / Cline），Agent 立刻学会通过本地 HTTP 接口 `http://127.0.0.1:8765`（`/api/status`、`/api/screenshot.png`、`/api/cmd`、`/api/type_text`、`/api/sync_config`、`/api/sync_agent.py`）看画面、控键鼠并部署双向同步。
  2. **`复制 MCP 配置 JSON`**：自动解析当前电脑上的 `python` 与 `mcp_server.py` 真实路径，一键贴入 `mcpServers`。
  3. **`复制“部署SSH与双向同步”提示词`**：让 Agent 自动按以下优先级部署：
     - **① 优先复用已有 SSH**：先调 `GET /api/sync_config` 读取当前已配目标 + 自动发现的本机 `~/.ssh/config` 别名（完整保留 `IdentityFile` / `Port` / `BindAddress`）、`known_hosts` 局域网记录和已有 `.pub` 公钥（绝不读私钥、绝不破坏已有 SSH 配置）。
     - **② 新电脑无 SSH 自动引导部署**：Agent 通过 OmniKVM 自己的画面+硬件键鼠帮 Linux/macOS/Windows 新电脑开通 SSH 并导入已有公钥，或对不想开 SSH 的 Windows 被控机运行 `OmniKVMTargetAgent.exe` 走 `mode=tcp`。
     - **③ 一键热切换免重启**：部署完调用 `POST /api/sync_config`（或 MCP 工具 `kvm_sync_set_config`）自动写入 `omnikvm_sync.ini` 并毫秒级热重连！

| 被控电脑类型 | 传输模式 (`omnikvm_sync.ini`) | 使用方式与能力 |
|---|---|---|
| **1. Linux / Bazzite / macOS（有/新部署 SSH）** | `mode=ssh` | 隐藏 SSH 管道拉起用户级 `~/.local/bin/omnikvm_sync_agent.py --stdio`（零开放端口、不动只读根目录 `/`；`ssh_target` 支持 `user@ip` 或 `~/.ssh/config` 别名）。支持 **双向中文剪贴板 + 拖拽传文件到桌面 + 对方 `Ctrl+C` 文件拉回 `Ctrl+V`**。 |
| **2. Windows 被控电脑（支持 SSH 或免 SSH）** | `mode=ssh`（`remote_agent=...OmniKVMTargetAgent.exe`）或 `mode=tcp` | • 若已开 OpenSSH Server：`OmniKVMTargetAgent.exe --stdio` 零开放端口加密互通。<br>• 若无 SSH/无 Python：拷 297 KB 独立单文件 [OmniKVMTargetAgent.exe](../native_app/build/OmniKVMTargetAgent.exe) 双击运行，`mode=tcp` + Token 互通。 |
| **3. 陌生电脑 / 无网 / BIOS / 装系统** | `mode=off`（左键点 `协同` 切为 `协同:关`） | **100% 纯硬件 KVM 模式**（零弹窗、不串台），需要输密码/命令时用工具栏 **`硬件键入`** 走 CH32V203 USB HID 模拟物理敲键盘。 |

- **备用跨平台 Web 控制台**：
  双击 [software/OmniKVM_Desktop.bat](../software/OmniKVM_Desktop.bat) 或运行 `software\web_app.py`。

---

## 4. AI MCP Server 接入指南

### 4.1 暴露的 MCP 工具清单（共 15 个）

| 工具名 | 参数 | 说明 |
|---|---|---|
| `kvm_screenshot` | `max_width=1280` | 抓取被控端真实 HDMI 画面（PNG）；默认缩放 1280 宽省 token，传 `1920` 取原生 1080p；所有坐标均为 `0.0~1.0` 归一化不受缩放影响 |
| `kvm_status` | 无 | 查询硬件连接模式、`COM` 口、被控端 `VBUS_B` 电源、`HID` 就绪、键盘 LED、协同状态及 `RTT` 延迟 |
| `kvm_mouse_move` | `x, y` (`0.0~1.0`) | 移动硬件绝对坐标鼠标 |
| `kvm_mouse_click` | `x, y, button="left"\|"right"\|"middle", double=False` | 单击 / 双击 / 右键 / 中键（BIOS / 登录界面 / 任意系统可用） |
| `kvm_mouse_drag` | `x1, y1, x2, y2, button="left", steps=12` | 平滑拖拽（拖窗口、拉进度条、框选文字） |
| `kvm_mouse_scroll` | `x, y, delta` | 鼠标滚轮（正数向上，负数向下） |
| `kvm_type_text` | `text, press_enter=False, delay_ms=12` | 通过原生 USB HID 键盘输入 ASCII 文本 |
| `kvm_key_press` | `combo, hold_ms=35` | 快捷键组合（`F2`、`Del`、`F12`、`Win`、`Alt+Tab`、`Ctrl+Alt+Del`、`Win+R` 等） |
| `kvm_hid_reset` | 无 | 紧急释放所有按下状态的键盘按键与鼠标按键 |
| `kvm_atx_power` | `action="power"\|"force_off"\|"reset", ms=None` | 物理控制被控端主板开关机/重启（光耦隔离） |
| `kvm_sync_get_config` | 无 | 读取当前协同配置、代理路径及自动发现的本机 `~/.ssh/config` 别名 / `known_hosts` 局域网 IP / `.pub` 公钥（不读私钥） |
| `kvm_sync_set_config` | `enabled, mode, ssh_target, remote_agent, tcp_host, tcp_port, token, max_auto_pull_mb` | 热更新并持久化 `omnikvm_sync.ini`，免重启即时切换/连接协同目标 |
| `kvm_sync_push_file` | `local_path` | 将本机文件经协同通道直接推送到被控端桌面 |
| `kvm_net_share` / `kvm_ms2130_power` | `enabled` | 兼容 Rev 3.0 保留接口（Rev 4.0 为空操作） |

### 4.2 MCP 客户端配置（直接复用）

完整模板见 [software/mcp_config.example.json](../software/mcp_config.example.json)：
```json
{
  "mcpServers": {
    "omnikvm-one": {
      "command": "<PATH_TO_OMNIKVM>\\\\.venv\\Scripts\\python.exe",
      "args": [
        "<PATH_TO_OMNIKVM>\\\\software\\mcp_server.py"
      ],
      "env": {
        "PYTHONUNBUFFERED": "1"
      }
    }
  }
}
```
- **独立无头模式**：未开 `web_app.py` 时，MCP 直接独占 `COM3` + 自动用 FFmpeg 抓取 `C1-1 USB3 Video`（首帧 ~250ms，热态 `<5ms`，空闲 15s 自动释放摄像头）。
- **人机协同模式**：先启动 `web_app.py` 并在浏览器打开 MS2130 画面，再由 AI 调用 MCP，MCP 自动走 `http://127.0.0.1:8765` 桥接，零串口/摄像头冲突！
- **命令行参数**：支持 `--demo`（离线仿真）、`--port COM3`（指定串口）、`--url http://127.0.0.1:8765`（强制走 Web 桥接）。

### 4.3 串口 JSON 协议速查（CH32V203 `115200 8N1`，每行 `\n` 结尾）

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

## 5. 已知注意事项与故障排查表

### 5.1 已知硬件特性（Rev 4.0 极简设计权衡）
1. **主控端 Type-C 正反面（单通道 5Gbps）**：Rev 4.0 为控制成本与面积省略了 USB 3.0 MUX 切换芯片，仅接了一组 SuperSpeed 通道。**如果插上后只有 USB 2.0（`05E3:0610`）且看不到 `C1-1 USB3 Video` 或 `MS2130` 报 Code 43，把主控端 Type-C 插头翻面 180° 重插即可出现 `05E3:0626`（5Gbps）并恢复正常。** 建议在 3D 打印外壳 / 线头正面做个小标记。
2. **被控端 `J_TGT_USBC` 仅支持 USB 2.0 Full Speed**：已通过 `CC1/CC2 5.1k` 下拉与 `VBUS` 完全物理隔离（零倒灌风险），正反盲插均可用。

### 5.2 常见问题速查

| 现象 | 原因 | 解决方法 |
|---|---|---|
| 浏览器点打开画面报 `Timeout starting video source` | MS2130 处于出厂空白 Flash ROM 模式（`534D:2130`） | 按 §2.2 用 `ms213x_flash.exe -w ms2130_20250226.bin` 刷一次并重插 Type-C |
| 看不到 `C1-1 USB3 Video` 或设备管理器 `05E3:0626` 消失 | 主控端 Type-C 插反（未对上单组 SS 通道）或线材仅为 USB 2.0 充电线 | 翻面 180° 重插，并确认使用 5Gbps/10Gbps 全功能 Type-C 数据线 |
| `web_app.py` 显示 `HID: 未连接` | 被控端 USB-C 线未插或被控端已关机 | 检查 `J_TGT_USBC` 到被控端的连线 |
| 同时开 `web_app.py` 和 MCP 时截屏提示摄像头被占用 | 旧版 `web_app.py` 未重启或浏览器 UVC 刚切换 | 重启新版 `web_app.py` 即可自动通过浏览器 canvas 帧桥接，零冲突 |
| 偶尔按键卡住（例如切窗口时松开按键） | 焦点离开浏览器窗口 | 点工具栏 **「释放卡键」** 或调用 MCP `kvm_hid_reset()` |

### 5.3 未来 Rev 4.1 硬件改进建议（供下个版本参考）
- 在主控端 `J_HOST_USBC` 增加 1 颗 USB 3.0 2:1 切换芯片（如 `VL160` / `HD3SS3212`）+ CC 逻辑，实现主控端 5Gbps 正反盲插。
- 在外壳丝印 / 3D 模型顶盖直接标注 `HOST 5G` / `TGT HID` / `HDMI IN` / `ATX` 以及 `BOOT` / `RST` 针孔位置。
- 预留 2 个微型 `SWD` 测试点（`SWDIO/SWCLK`）方便后续深度单步调试。
