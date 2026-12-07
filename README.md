<div align="center">
  <img src="native_app/assets/omnikvm_icon.png" alt="OmniKVM-One Icon" width="128" height="128" />
  <h1>OmniKVM-One Rev 4.0 (Pocket Edition)</h1>
  <p><b>开源软硬一体 1K60 / 2K50 USB 3.0 物理 KVM + AI Agent 硬件级控机套件（64 × 48 mm 四层纯贴片）</b></p>
  <p>
    零飞线一次点亮 · 单根 Type-C 一线双刷 · Windows 原生 D3D11 + Android 平板原生 App · 1K60 / 2K50 切换 · 一键 AI 接入 (MCP + HTTP)
  </p>
</div>

---

## 实板预览（KiCad 9 3D 渲染 & 3D 打印外壳）

| 四层 64×48 mm 生产级 PCB（100% 立创现货纯贴片） | 参数化 3D 打印一体外壳（STL / STEP 可直接下单） |
| :---: | :---: |
| ![PCB 3D Isometric](hardware/pcb/jlcpcb_production/pcb_3d_iso.png) | ![Enclosure Render](hardware/enclosure/output/omnikvm_rev4_cad_renders.png) |

---

## 核心特性

- **极简可靠硬件架构（Rev 4.0 Pocket，已实板验证一次点亮）**：
  - **超小尺寸**：`64.0 × 48.0 × 1.6 mm` 4 层板，**0 颗直插器件（100% Pure-SMD）**，全部选用嘉立创 SMT 现货器件，可直接上传 `hardware/pcb/jlcpcb_production/` 一键打样贴片。
  - **三芯极简方案**：
    - `GL3510-OSY52`（USB 3.0 5Gbps Hub）
    - `MS2130` + `GD25Q16ESIG`（原生无压缩 **1920×1080 @ 60fps YUY2** HDMI 采集 + 48kHz 立体声音频）
    - `CH32V203C8T6`（双 USB RISC-V 主控：Host A 免驱 CDC 串口 + Target B 原生 Boot 键盘 & **15-bit 绝对坐标鼠标 + 滚轮**，VBUS 物理隔离零倒灌）
  - **物理光耦隔离 ATX 控电**：2× `EL357N` 驱动主板 `PWR` / `RST`（支持短按开机、复位、5s 强制断电）。
  - **单线 Type-C 一线双刷**：无需外部烧录器（无需 WCH-Link / CH341A 夹子），仅用一根 Type-C 线连接主控端即可分别刷写 `CH32V203`（WCH USB ISP）和 `MS2130` 板载 SPI Flash（USB HID `MI_04`）。
- **纯原生 Win32 C++ 极限低延迟客户端（[OmniKVMNative.exe](native_app/build/OmniKVMNative.exe)）**：
  - **画面**：MediaFoundation 强制无压缩 `YUY2` + Direct3D 11 HLSL BT.709 GPU 直出 + `DXGI_SWAP_EFFECT_FLIP_DISCARD (ALLOW_TEARING)`，支持工具栏一键热切换 **`1K 60` (`1920×1080@60`)** 与 **`2K 50` (`2560×1440@50`)**，实测 **~60fps / GPU ~1.0 ms**。
  - **键鼠**：Win32 直连串口（实测串口 RTT **0.3–0.5 ms**）+ `WH_KEYBOARD_LL` 底层硬件扫描码钩子（窗口态同样接管 `Win` / `Alt+Tab`，100% 无视中文输入法），支持单/双指针切换与 HiDPI 悬浮虚拟键盘。
  - **音频**：WASAPI 低延迟 48kHz 立体声直通。
- **全新 Android 平板原生客户端（[OmniKVM-One-Android.apk](android_app/release/OmniKVM-One-Android.apk) · 实机验证）**：
  - **直连 USB-C OTG 1K60 / 2K50 无损出图**：纯 Kotlin 零 NDK 依赖直读 `MS2130` Bulk UVC `YUY2` + OpenGL ES 3.0 BT.709 无锁三缓冲渲染（兼容 Android 9–16）。
  - **平板比例深度适配**：支持 **`1K 16:9 (1920×1080@60)`**、**`1K 平板 (1920×1200@60)`**、**`2K 16:9 (2560×1440@50)`**、**`2K 平板 (2560×1600@50)`** 切换，配合 **`铺满平板` / `原始比例` / `等比裁切`** 三档画面适配（3:2 / 16:10 满屏无黑边）。
  - **电脑级操控体验**：免驱 `CH32V203` CDC-ACM（实测 RTT **0.3–0.6 ms**），支持 `直点模式`/`触控板`、外接蓝牙/USB 键鼠直通、自定义透明 `PointerIcon` 单指针隐藏 + **`锁鼠标`** (`PointerCapture`)、悬浮 PC 软键盘、`键入文本`、48kHz USB HDMI 音频直通与 `ATX 电源` 控制。
- **AI Agent 原生友好（点击工具栏蓝色 `AI接入` 按钮即可使用）**：
  - **开箱即用**：内置 `127.0.0.1:8765` 本地控制桥接，点击工具栏 **`AI接入`** 一键复制通用提示词或本机自适应 **MCP Server JSON**，粘贴给任意 AI Agent（Cursor / Claude / T3 Code / Antigravity / Codex / Cline 等），即可在 BIOS、登录界面、Linux、Windows、macOS 下看屏幕、控键鼠、开关机。
  - **智能双向中文剪贴板 & 拖拽传文件**：
    - 统一二进制帧协议，支持 **Linux / macOS（免密 SSH 隐藏管道，零开放端口）**、**Windows（[OmniKVMTargetAgent.exe](native_app/build/OmniKVMTargetAgent.exe) 支持 OpenSSH `--stdio` 或免 SSH 局域网 TCP）** 以及 **无网/陌生电脑纯硬件兜底**。
    - `AI接入` 提示词与 `GET /api/sync_config` 会自动安全扫描本机 `~/.ssh/config` 别名、局域网 `known_hosts` 和已有 `.pub` 公钥（绝不读取私钥），让 AI Agent **优先复用已有 SSH**，或通过 KVM 硬件控机帮新电脑自动部署免密 SSH 与双向同步！

---

## 仓库目录结构（软硬一体）

```text
OmniKVM-One/
├── README.md
├── docs/
│   ├── HANDOFF_OMNIKVM_REV4_BRINGUP_AND_OPS.md  # 实板调试、一线双刷 SOP、原生客户端与 MCP 全量运维指南
│   ├── HANDOFF_JLCPCB_PCB_SMT_3DP_PLAYBOOK.md   # 嘉立创 4 层板打样 / SMT 方向核对 / 3D 打印外壳实战避坑指南
│   ├── hardware_spec.md                         # 硬件电路规格与接口说明
│   ├── pcb_wiring_assembly_guide.html           # 交互式接线与组装指引
│   └── kicad_real_3d_gallery.html               # 3D 渲染画廊（相对路径，浏览器直接打开）
├── hardware/
│   ├── pcb/
│   │   ├── BOM_JLCPCB.csv                       # 嘉立创 SMT 物料清单（100% 现货 C 编号）
│   │   ├── CPL_placement_plan.csv               # 贴片坐标规划
│   │   ├── kicad/                               # KiCad 9 完整工程（已使用便携相对变量）
│   │   └── jlcpcb_production/                   # 可直接下单的 Gerber Zip + 已校准旋转角的 BOM/CPL + 3D 渲染图
│   ├── enclosure/                               # build123d 参数化外壳源码 + 可直接 3D 打印的 STL / STEP
│   └── datasheets/                              # 核心芯片官方数据手册（CH32V203 / MS2130 / GL3510 / EL357N 等）
├── firmware/
│   └── ch32v203_omnikvm/                        # CH32V203C8T6 双 USB 开源 GCC 固件源码与预编译 .bin
├── native_app/
│   ├── main.cpp / *.h / target_agent.cpp        # 纯原生 C++ 客户端与零依赖 Windows 被控端代理源码
│   ├── assets/                                  # 应用图标（omnikvm_icon.png / omnikvm.ico）
│   ├── build_native.bat                         # MSVC 2022 一键编译并打包便携分发目录
│   └── build/                                   # 便携即用包（OmniKVMNative.exe + OmniKVMTargetAgent.exe + omnikvm_sync_agent.py）
├── android_app/
│   ├── app/src/main/java/com/omnikvm/android/   # 纯 Kotlin Android 平板客户端源码（UVC Bulk / GLES3 / CDC HID / 音频 / 软键盘）
│   ├── README.md                                # Android 平板端特性与构建说明
│   └── release/OmniKVM-One-Android.apk          # 预编译安装包（直接安装到 Android 平板即可使用）
└── software/
    ├── mcp_server.py                            # 标准 stdio AI MCP Server（15 个硬件操控与同步配置工具）
    ├── omnikvm_sync_agent.py                    # 跨平台双向剪贴板/传文件代理（Linux Wayland/X11, macOS, Windows）
    ├── web_app.py                               # 跨平台备用 Web 控制台（FastAPI + WebSocket）
    ├── omnikvm/                                 # 设备协议、串口驱动与抓图模块
    └── tests/                                   # 自动化测试套件（pytest）
```

---

## 快速上手

### 1. 打板与外壳制造
- **PCB + SMT**：直接将 [hardware/pcb/jlcpcb_production/](hardware/pcb/jlcpcb_production/) 中的 `Gerber_OmniKVM_One_Rev4.zip`、`BOM_JLCPCB.csv`、`CPL_JLCPCB.csv` 上传至嘉立创下单（详见 [嘉立创打样实战手册](docs/HANDOFF_JLCPCB_PCB_SMT_3DP_PLAYBOOK.md)）。
- **3D 打印外壳**：直接上传 [hardware/enclosure/output/](hardware/enclosure/output/) 中的 `omnikvm_rev4_top.stl` 与 `omnikvm_rev4_bottom.stl`。

### 2. 一线双刷固件
详细步骤与避坑说明请见 [实板调试与一线双刷 SOP](docs/HANDOFF_OMNIKVM_REV4_BRINGUP_AND_OPS.md)：
1. **刷 CH32V203**：按住板上 `SW_BOOT` + 点按 `SW_RST` 进入 WCH USB ISP，用 `wchisp`（v0.3.0+ WinUSB）烧录 `firmware/ch32v203_omnikvm/build/omnikvm_ch32v203.bin`。
2. **刷 MS2130**：使用 `ms213x_flash` 通过自带 USB HID 刷入官方 USB3 固件后重插 Type-C。

### 3. 启动桌面 / 平板客户端 & 接入 AI Agent
1. **Windows 桌面端**：直接双击 [native_app/build/OmniKVMNative.exe](native_app/build/OmniKVMNative.exe)（零依赖，支持 `1K 60` / `2K 50` 切换；如需自行编译运行 `native_app\build_native.bat`）。点击顶部蓝色 **`AI接入`** 按钮，一键复制完整能力介绍提示词或 MCP 配置 JSON 发给任意 AI Agent。
2. **Android 平板端**：直接安装 [android_app/release/OmniKVM-One-Android.apk](android_app/release/OmniKVM-One-Android.apk)，用 USB-C 线将 OmniKVM-One 主控口接入平板并授予 USB/相机权限，即可享受 1K60 / 2K50 满屏画面、48kHz 音频与外接键鼠/触控直控。

### 4. 运行自动化测试（可选）
```powershell
pip install fastapi uvicorn pillow pyserial pytest mcp httpx
pytest software/tests -v
```

---

## 安全与隐私说明
- 仓库内所有配置模板与源码均**零个人硬编码**；本地运行产生的 `omnikvm_sync.ini` 已被 `.gitignore` 忽略。
- 内置的 SSH 发现机制仅读取 `~/.ssh/config` 别名、局域网 `known_hosts` 及 `*.pub` 公钥文件名，**绝不读取或暴露任何私钥**。
