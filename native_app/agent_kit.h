#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <sstream>
#include <string>
#include <vector>

#include "sync_bridge.h"

namespace agent_kit {

struct RuntimePaths {
    std::string exe_dir;
    std::string ini_path;
    std::string sync_agent_py;     // empty if not found on disk
    std::string target_agent_exe;  // empty if not found on disk
    std::string mcp_server_py;     // empty if not found on disk
    std::string python_exe;        // resolved .venv python or "python"
};

inline bool file_exists_w(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

inline std::wstring parent_dir_w(const std::wstring& p) {
    size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : p.substr(0, pos);
}

inline RuntimePaths resolve_paths(const std::wstring& exeDirW, const std::wstring& iniPathW) {
    RuntimePaths rp;
    rp.exe_dir = sync_proto::wide_to_utf8(exeDirW);
    rp.ini_path = sync_proto::wide_to_utf8(iniPathW);

    std::wstring p1 = parent_dir_w(exeDirW); // native_app
    std::wstring p2 = parent_dir_w(p1);      // project root

    // Locate omnikvm_sync_agent.py (portable build dir first, then repo software/)
    std::wstring candAgent1 = exeDirW + L"\\omnikvm_sync_agent.py";
    std::wstring candAgent2 = p2 + L"\\software\\omnikvm_sync_agent.py";
    if (file_exists_w(candAgent1)) rp.sync_agent_py = sync_proto::wide_to_utf8(candAgent1);
    else if (!p2.empty() && file_exists_w(candAgent2)) rp.sync_agent_py = sync_proto::wide_to_utf8(candAgent2);

    // Locate OmniKVMTargetAgent.exe (for Windows Target PCs)
    std::wstring candWinAgent = exeDirW + L"\\OmniKVMTargetAgent.exe";
    if (file_exists_w(candWinAgent)) rp.target_agent_exe = sync_proto::wide_to_utf8(candWinAgent);

    // Locate mcp_server.py
    std::wstring candMcp1 = exeDirW + L"\\mcp_server.py";
    std::wstring candMcp2 = p2 + L"\\software\\mcp_server.py";
    if (file_exists_w(candMcp1)) rp.mcp_server_py = sync_proto::wide_to_utf8(candMcp1);
    else if (!p2.empty() && file_exists_w(candMcp2)) rp.mcp_server_py = sync_proto::wide_to_utf8(candMcp2);

    // Locate Python interpreter (.venv first, else system python)
    std::wstring candPy1 = p2 + L"\\.venv\\Scripts\\python.exe";
    std::wstring candPy2 = exeDirW + L"\\python\\python.exe";
    if (!p2.empty() && file_exists_w(candPy1)) rp.python_exe = sync_proto::wide_to_utf8(candPy1);
    else if (file_exists_w(candPy2)) rp.python_exe = sync_proto::wide_to_utf8(candPy2);
    else rp.python_exe = "python";

    return rp;
}

inline std::string build_mcp_json(const RuntimePaths& rp) {
    std::string py = rp.python_exe.empty() ? "python" : rp.python_exe;
    std::string mcp = rp.mcp_server_py.empty() ? "<path-to-software\\mcp_server.py>" : rp.mcp_server_py;

    std::ostringstream oss;
    oss << "{\n"
        << "  \"mcpServers\": {\n"
        << "    \"omnikvm-one\": {\n"
        << "      \"command\": \"" << sync_proto::json_escape(py) << "\",\n"
        << "      \"args\": [\n"
        << "        \"" << sync_proto::json_escape(mcp) << "\"\n"
        << "      ],\n"
        << "      \"env\": {\n"
        << "        \"PYTHONUNBUFFERED\": \"1\"\n"
        << "      }\n"
        << "    }\n"
        << "  }\n"
        << "}\n";
    return oss.str();
}

inline std::string build_ssh_summary_lines(const SyncConfig& cfg, bool connected, const std::string& peer, const SshDiscovery& disc) {
    std::ostringstream oss;
    oss << "- 双向协同状态: 模式 `" << cfg.mode << "`"
        << " | 已启用: " << (cfg.enabled ? "是" : "否")
        << " | 链路: " << (connected ? ("已连接 (" + peer + ")") : "未连接/纯硬件模式");
    if (!cfg.ssh_target.empty()) oss << " | 当前 ssh_target: `" << cfg.ssh_target << "`";
    if (!cfg.tcp_host.empty()) oss << " | 当前 tcp_host: `" << cfg.tcp_host << ":" << cfg.tcp_port << "`";
    oss << "\n";

    if (!disc.config_hosts.empty()) {
        oss << "- 本机 `~/.ssh/config` 已有主机别名（请优先复用，绝不覆盖已有配置）:\n";
        for (const auto& h : disc.config_hosts) {
            oss << "  - `" << h.alias << "`";
            if (!h.user.empty() || !h.hostname.empty()) {
                oss << " -> " << (h.user.empty() ? "" : (h.user + "@")) << h.hostname;
            }
            if (!h.port.empty()) oss << ":" << h.port;
            oss << "\n";
        }
    }
    if (!disc.known_lan_hosts.empty()) {
        oss << "- 本机 `~/.ssh/known_hosts` 曾连过的局域网主机: ";
        for (size_t i = 0; i < disc.known_lan_hosts.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << "`" << disc.known_lan_hosts[i] << "`";
        }
        oss << "\n";
    }
    if (!disc.pub_keys.empty()) {
        oss << "- 本机 `~/.ssh/` 已有公钥（优先复用，切勿覆盖已有密钥）: ";
        for (size_t i = 0; i < disc.pub_keys.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << "`" << disc.pub_keys[i] << "`";
        }
        oss << "\n";
    }
    return oss.str();
}

inline std::string build_full_agent_prompt(
    const RuntimePaths& rp,
    const SyncConfig& cfg,
    bool connected,
    const std::string& peer,
    const SshDiscovery& disc,
    uint16_t port = 8765) {

    std::string base = "http://127.0.0.1:" + std::to_string(port);
    std::ostringstream oss;
    oss << "# OmniKVM-One 软硬一体 USB KVM · AI Agent 全功能接入与使用指南\n\n"
        << "你现在已接入用户本机运行的 **OmniKVM-One**（自研 4 层硬件电路板 + 零依赖 Win32 C++ 原生客户端 `OmniKVMNative.exe`）。\n"
        << "它把另一台电脑（被控端 Target B）的真实视频画面、物理键盘鼠标和主板电源开关直接桥接到了本机：\n"
        << "**被控电脑无需安装任何远程控制软件**，无论是 **主板 BIOS / 重装系统 / 蓝屏恢复 / 登录锁屏 / Linux / Windows / macOS**，你都可以像真人坐在对方屏幕前一样看图、操控与排障，并且与用户本机窗口**人机并行、零冲突**。\n\n"

        << "## 一、本软件与硬件具备的全部能力\n"
        << "1. **硬件级无损视觉（MS2130 USB 3.0 · 1080P60 YUY2 → D3D11）**\n"
        << "   - 直采被控电脑真实 HDMI 输出画面；你可随时抓取最新 PNG 截图（默认 `max_width=1280` 速度快，辨认小字可设 `1920` 原生 1080P）。\n"
        << "2. **BIOS 级物理键鼠（CH32V203C8T6 双硬件 USB HID · 0.36ms 延迟）**\n"
        << "   - 被控端将其识别为标准免驱物理键鼠（VBUS 物理隔离零倒灌）；支持绝对坐标移动、左/右/中键单击双击、拖拽、滚轮、ASCII 文本连续输入、任意组合快捷键（如 `F2`/`Del`/`Win+R`/`Ctrl+Alt+Del`/`Ctrl+Alt+F3`）与一键释放卡键。\n"
        << "3. **物理隔离 ATX 主板控电（双 EL357N 光耦）**\n"
        << "   - 直接控制被控机主板 `F_PANEL` 跳线：开机/正常关机（`power` 300ms）、硬重启（`reset` 300ms）、死机硬件强制断电（`force_off` 5000ms）。\n"
        << "4. **原生客户端极客工具（用户侧同步运行）**\n"
        << "   - 48kHz WASAPI 音频直通、单指针隐藏无重影、HiDPI 自适应、悬浮虚拟键盘（含 TTY1/TTY3/Super 等快捷按键）及窗口直接拖拽发文件。\n"
        << "5. **双向中文剪贴板 + 拖拽传文件协同通道（三模式热切换，无需重启软件）**\n"
        << "   - `ssh` 模式（推荐，零开放端口）：Linux/macOS 部署到用户目录 `~/.local/bin/omnikvm_sync_agent.py`（绝不修改 Bazzite/SteamOS 等只读系统根目录）；开启了 OpenSSH 的 Windows 部署 `OmniKVMTargetAgent.exe`（自动 `--stdio` 免开端口）。\n"
        << "   - `tcp` 模式（Windows 免 SSH 极简模式）：被控 Windows 运行单文件 `OmniKVMTargetAgent.exe`（零依赖）即可双向同步。\n"
        << "   - `off` 纯硬件模式：连接陌生电脑或进 BIOS 时切为纯硬件，防止向其他电脑串台。\n"
        << "6. **双轨 AI 接入能力（开箱即用 + MCP 标准工具）**\n"
        << "   - 既支持**零安装本地 HTTP Bridge (`" << base << "`)** 即刻调用，也提供 **15 个官方工具的标准 MCP Server (`mcp_server.py`)**，且内置安全扫描本机 `~/.ssh`（绝不触碰私钥），方便你随时帮用户配置 MCP 或一键部署双向同步。\n\n"

        << "## 二、当前本机实时环境与路径快照（由软件自动生成）\n"
        << "- 本地 AI Bridge 地址: `" << base << "`\n"
        << build_ssh_summary_lines(cfg, connected, peer, disc)
        << "- 同步配置文件 (`omnikvm_sync.ini`): `" << rp.ini_path << "`\n";
    if (!rp.sync_agent_py.empty()) {
        oss << "- 跨平台同步脚本 (Linux/macOS/Windows): `" << rp.sync_agent_py << "`（亦可 `GET " << base << "/api/sync_agent.py` 获取）\n";
    } else {
        oss << "- 跨平台同步脚本下载接口: `GET " << base << "/api/sync_agent.py`\n";
    }
    if (!rp.target_agent_exe.empty()) {
        oss << "- Windows 零依赖被控端代理 (免安装/免Python): `" << rp.target_agent_exe << "`\n";
    }
    if (!rp.mcp_server_py.empty()) {
        oss << "- 官方 MCP Server 脚本: `" << rp.mcp_server_py << "`（Python: `" << rp.python_exe << "`）\n";
    }

    oss << "\n## 三、你如何调用 OmniKVM-One（方式 A：MCP 工具 / 方式 B：本地 HTTP API）\n\n"
        << "### 方式 A：标准 MCP Server（15 个官方工具 · 推荐长期使用）\n"
        << "若当前环境已接入 `omnikvm-one` MCP，直接调用以下工具即可；若尚未配置且用户希望接入，**你可以直接帮用户将下方自适应 JSON 写入其 MCP 配置**：\n"
        << "- **设备与画面**：`kvm_status()`、`kvm_screenshot(max_width=1280)`\n"
        << "- **硬件鼠标（归一化坐标 `0.0~1.0`）**：`kvm_mouse_move(x, y)`、`kvm_mouse_click(x, y, button, double)`、`kvm_mouse_drag(x1, y1, x2, y2, button, steps)`、`kvm_mouse_scroll(x, y, delta)`\n"
        << "- **硬件键盘**：`kvm_type_text(text, press_enter, delay_ms)`、`kvm_key_press(combo, hold_ms)`、`kvm_hid_reset()`\n"
        << "- **ATX 物理电源**：`kvm_atx_power(action=\"power\"|\"force_off\"|\"reset\", ms)`\n"
        << "- **双向协同与传文件**：`kvm_sync_get_config()`、`kvm_sync_set_config(enabled, mode, ssh_target, remote_agent, tcp_host, tcp_port, token, max_auto_pull_mb)`、`kvm_sync_push_file(local_path)`\n"
        << "- **兼容保留**：`kvm_net_share`、`kvm_ms2130_power`\n"
        << "```json\n"
        << build_mcp_json(rp)
        << "```\n\n"

        << "### 方式 B：零安装本地 HTTP API（`" << base << "` · 无需装插件，随时可用）\n"
        << "没有配 MCP 时，直接用 curl / Python / PowerShell 请求本地端口即可拥有完全相同的硬件控制能力：\n"
        << "1. **查询实时状态**：`GET " << base << "/api/status`\n"
        << "2. **截取被控端实时画面 (PNG)**：`GET " << base << "/api/screenshot.png?max_width=1280`\n"
        << "   - 看图定位目标后，将归一化坐标 `(0.0~1.0)` 乘以 `32767` 即为硬件绝对坐标 `(x, y)`。\n"
        << "3. **硬件键鼠与 ATX 指令**：`POST " << base << "/api/cmd`（Body 为单行 JSON）：\n"
        << "   - 鼠标点击: `{\"cmd\":\"mouse_click\",\"x\":16384,\"y\":16384,\"button\":1,\"double\":false}`（`button`: 1左/2右/4中）\n"
        << "   - 移动/滚轮: `{\"cmd\":\"mouse_abs\",\"x\":16384,\"y\":16384,\"buttons\":0,\"wheel\":-3}`\n"
        << "   - 按键/组合键: `{\"cmd\":\"key_report\",\"mod\":0,\"keys\":[40,0,0,0,0,0]}` 后发送 `{\"cmd\":\"key_release\"}`\n"
        << "     （`mod`: 1=LCtrl 2=LShift 4=LAlt 8=LWin；常用 HID 键码: Enter=40 Esc=41 Backspace=42 Tab=43 Space=44 F2=59 F12=69 Del=76）\n"
        << "   - 紧急释键: `{\"cmd\":\"hid_reset\"}` | ATX 控电: `{\"cmd\":\"atx\",\"action\":\"power\",\"ms\":300}`（`power`/`reset`/`force_off`）\n"
        << "4. **模拟键盘连续输入 ASCII / 命令**：`POST " << base << "/api/type_text`（Body 为纯文本，支持 `\\n` 回车）。\n"
        << "5. **读取配置与本机 SSH 发现**：`GET " << base << "/api/sync_config`\n"
        << "6. **热更新双向协同配置（免重启）**：`POST " << base << "/api/sync_config`（JSON 字段同 `kvm_sync_set_config`）\n"
        << "7. **推送本机文件到被控端桌面**：`POST " << base << "/api/sync_push_file`（Body 为本机绝对路径）\n"
        << "8. **快捷开关协同 / 下载脚本**：`POST " << base << "/api/sync_toggle` | `GET " << base << "/api/sync_agent.py`\n\n"

        << "## 四、Agent 最佳实践与安全准则（怎么用最稳）\n"
        << "1. **视觉闭环操控**：每次操作遵循「**先截图观察 → 精确操作 → 再截图验证**」；若按键异常粘连，立即调用 `hid_reset`。\n"
        << "2. **中文输入与文件互传**：物理 USB HID 仅直出 ASCII 键码与快捷键；需要输入中文或互传文件时，优先走已连接的双向协同通道（或由你帮用户一键部署）。\n"
        << "3. **帮用户部署/切换双向剪贴板与传文件（SSH / Windows）时**：\n"
        << "   - 先查 `GET /api/sync_config` + 截屏确认当前连接机器的 OS/IP；\n"
        << "   - **优先复用本机已有 SSH 别名与公钥**，严禁覆盖已有 `~/.ssh/config` 或密钥；\n"
        << "   - Linux/macOS 仅写入用户目录 `~/.local/bin/omnikvm_sync_agent.py`（不改只读根分区）；Windows 优先 OpenSSH + `OmniKVMTargetAgent.exe`（`mode=ssh` 自动 `--stdio`），或免 SSH 单文件运行走 `mode=tcp`；\n"
        << "   - 通过 `POST /api/sync_config` 热更新后，调 `GET /api/status` 确认 `sync_connected == true`。\n"
        << "4. **安全红线**：遇到系统登录密码、`sudo` 密码、删除重要数据、重装系统或 `ATX force_off` 强断电源时，**必须先向用户确认**，切勿猜测密码或擅自执行破坏性操作。\n\n"

        << "## 五、现在请开始（接入确认 & 等待我的需求）\n"
        << "- **如果下方「我的需求」暂未填写**：请先调用一次 `GET " << base << "/api/status`（或 `kvm_status`）确认本机连线状态，**不要改动任何系统配置**，然后用简洁友好的中文回复我：\n"
        << "  1. 汇报当前硬件连接、画面分辨率与双向协同状态；\n"
        << "  2. 简明列出你可以帮我做的事（例如：直接看屏幕操控/排障被控电脑、进 BIOS/装系统/开关机、帮我配置官方 MCP、帮我复用或自动部署 SSH 开启双向中文剪贴板与拖传文件等）；\n"
        << "  3. 告诉我「已就绪，请直接说出你的需求」。\n"
        << "- **如果下方「我的需求」已经写明**：请直接按照上述能力与规范开始帮我完成。\n\n"
        << "---\n"
        << "### 我的需求（可直接写在下方，或直接发送让 Agent 先完成接入待命）：\n";
    return oss.str();
}

inline std::string build_ssh_setup_prompt(
    const RuntimePaths& rp,
    const SyncConfig& cfg,
    bool connected,
    const std::string& peer,
    const SshDiscovery& disc,
    uint16_t port = 8765) {

    std::string base = "http://127.0.0.1:" + std::to_string(port);
    std::ostringstream oss;
    oss << "请通过本机 OmniKVM-One（`" << base << "`）帮我为当前连接的被控电脑配置或切换「双向中文剪贴板 + 拖拽传文件」。\n\n"
        << "### 当前自动检测状态\n"
        << build_ssh_summary_lines(cfg, connected, peer, disc)
        << "- 本地控制接口: `" << base << "`（`/api/status`, `/api/screenshot.png?max_width=1280`, `/api/cmd`, `/api/type_text`, `/api/sync_config`, `/api/sync_agent.py`）\n";
    if (!rp.sync_agent_py.empty()) oss << "- 跨平台同步脚本: `" << rp.sync_agent_py << "`\n";
    if (!rp.target_agent_exe.empty()) oss << "- Windows 免安装被控代理: `" << rp.target_agent_exe << "`\n";
    oss << "\n### 请按下面顺序执行：\n"
        << "1. 先请求 `GET " << base << "/api/screenshot.png?max_width=1280` 和 `GET " << base << "/api/sync_config`，识别画面中当前电脑的系统（Linux / macOS / Windows / BIOS）与主机名/IP。\n"
        << "2. **优先利用本机已有 SSH**：检查已有 `ssh_target`、`~/.ssh/config` 别名和 `known_hosts` 是否已有免密 SSH 指向当前这台机器；如果有，直接复用，不要改动已有 `~/.ssh/config` 或覆盖已有密钥。\n"
        << "3. 如果当前被控电脑尚未开通免密 SSH：\n"
        << "   - 通过 OmniKVM 硬件键鼠（`/api/cmd`、`/api/type_text`）帮我在被控电脑上开启 SSH 并导入本机已有公钥（或若是 Windows 且不想开 SSH，则引导运行 `OmniKVMTargetAgent.exe` 走 `mode=tcp`）。\n"
        << "   - 遇到 sudo/登录密码时暂停询问我，切勿猜测密码。\n"
        << "4. 部署用户级同步代理（Linux/macOS 放到 `~/.local/bin/omnikvm_sync_agent.py`，不改只读根分区；Windows 放到用户目录 `OmniKVMTargetAgent.exe`）。\n"
        << "5. 调用 `POST " << base << "/api/sync_config` 写入并热启用配置，最后通过 `GET " << base << "/api/status` 验证 `sync_connected == true` 并向我汇报结果。\n";
    return oss.str();
}

} // namespace agent_kit
