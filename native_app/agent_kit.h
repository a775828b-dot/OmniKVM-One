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
    oss << "- 当前同步模式: `" << cfg.mode << "`"
        << " | 已启用: " << (cfg.enabled ? "是" : "否")
        << " | 在线状态: " << (connected ? ("已连接 (" + peer + ")") : "未连接/纯硬件");
    if (!cfg.ssh_target.empty()) oss << " | 当前 ssh_target: `" << cfg.ssh_target << "`";
    if (!cfg.tcp_host.empty()) oss << " | 当前 tcp_host: `" << cfg.tcp_host << ":" << cfg.tcp_port << "`";
    oss << "\n";

    if (!disc.config_hosts.empty()) {
        oss << "- 本机 `~/.ssh/config` 已有别名（请优先复用，不要覆盖已有配置）:\n";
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
        oss << "- 本机 `~/.ssh/` 已有公钥（优先复用，不要覆盖已有密钥）: ";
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
    oss << "# OmniKVM-One 硬件级 KVM 操控与双向剪贴板/传文件 AI Agent 接入指南\n\n"
        << "本机正在运行硬件 KVM 客户端 `OmniKVMNative.exe`（HDMI 1080p60 画面采集 + USB HID 硬件键鼠 + ATX 开关机），\n"
        << "你可以通过 **本地 HTTP 接口（开箱即用，无需装插件）** 或 **MCP Server** 直接看到并操控被控电脑，且支持 BIOS/登录界面/任意操作系统。\n\n"
        << "## 一、即时操控被控电脑（本地 HTTP API: `" << base << "`）\n"
        << "无需安装任何依赖，直接用 curl / Python / PowerShell 即可调用：\n"
        << "1. **查看设备与协同状态**：`GET " << base << "/api/status`\n"
        << "2. **截取被控端实时画面（PNG）**：`GET " << base << "/api/screenshot.png?max_width=1280`\n"
        << "   - 看图后用归一化坐标 `0.0~1.0` 乘以 `32767` 得到硬件绝对鼠标坐标 `(x, y)`。\n"
        << "3. **发送硬件键鼠 / ATX 指令**：`POST " << base << "/api/cmd`（Body 为单行 JSON）：\n"
        << "   - 鼠标移动/点击: `{\"cmd\":\"mouse_click\",\"x\":16384,\"y\":16384,\"button\":1,\"double\":false}`（1左/2右/4中）\n"
        << "   - 鼠标绝对定位/滚轮: `{\"cmd\":\"mouse_abs\",\"x\":16384,\"y\":16384,\"buttons\":0,\"wheel\":-3}`\n"
        << "   - 键盘按键/快捷键: `{\"cmd\":\"key_report\",\"mod\":0,\"keys\":[40,0,0,0,0,0]}` 后发 `{\"cmd\":\"key_release\"}`\n"
        << "     （`mod`: 1=LCtrl 2=LShift 4=LAlt 8=LWin；常用 HID 键码: Enter=40 Esc=41 Tab=43 Space=44 Backspace=42 F2=59 F12=69 Del=76）\n"
        << "   - 释放卡键: `{\"cmd\":\"hid_reset\"}` | ATX 电源: `{\"cmd\":\"atx\",\"action\":\"power\",\"ms\":300}`（`power`/`reset`/`force_off`）\n"
        << "4. **直接模拟键盘打字（ASCII/命令）**：`POST " << base << "/api/type_text`（Body 为纯文本，支持 `\\n` 回车）。\n"
        << "5. **推送本机文件到被控端桌面（需已连协同）**：`POST " << base << "/api/sync_push_file`（Body 为本机文件绝对路径）。\n\n"
        << "## 二、当前本机环境与已有 SSH 检测快照\n"
        << build_ssh_summary_lines(cfg, connected, peer, disc)
        << "- 同步配置文件: `" << rp.ini_path << "`\n";
    if (!rp.sync_agent_py.empty()) {
        oss << "- 跨平台同步脚本（Linux/macOS/Windows Python）: `" << rp.sync_agent_py << "`（亦可 `GET " << base << "/api/sync_agent.py` 获取）\n";
    } else {
        oss << "- 跨平台同步脚本下载接口: `GET " << base << "/api/sync_agent.py`\n";
    }
    if (!rp.target_agent_exe.empty()) {
        oss << "- Windows 零依赖被控端代理（免安装/免Python）: `" << rp.target_agent_exe << "`\n";
    }
    oss << "\n"
        << "## 三、帮我配置 / 切换「双向中文剪贴板 + 拖拽传文件」（核心工作流）\n"
        << "当你帮用户配置某台被控电脑的双向剪贴板和传文件时，请严格按以下优先级执行：\n\n"
        << "### 步骤 1：先检查本机已有 SSH（绝对不要破坏已有可用配置！）\n"
        << "- 先调用 `GET " << base << "/api/sync_config` 获取最新配置与本机 `~/.ssh/config` 别名、`known_hosts` 局域网 IP 和已有 `.pub` 公钥。\n"
        << "- 截取一帧画面 `GET " << base << "/api/screenshot.png?max_width=1280` 识别当前被控机系统（Linux / macOS / Windows / BIOS）与主机名/IP。\n"
        << "- **如果当前被控机已经有免密 SSH**（包括 `omnikvm_sync.ini` 已填目标、`~/.ssh/config` 别名或用户提供的 `user@ip`）：\n"
        << "  1. 直接复用已有 SSH 连接测试：`ssh -o BatchMode=yes -o ConnectTimeout=5 <target> \"uname -a || ver\"`。\n"
        << "  2. **不要重新生成或覆盖已有 SSH 密钥和 `~/.ssh/config`！**（如果 `~/.ssh/config` 里配有 `BindAddress`/`IdentityFile`/`Port`，直接把该 `Host` 别名填入 `ssh_target` 即可完整复用。）\n"
        << "  3. 若目标为 Linux/macOS：仅在用户目录 `~/.local/bin/omnikvm_sync_agent.py` 部署同步脚本（**严禁修改 Bazzite/SteamOS 等不可变系统的只读根目录 `/`**），然后调用步骤 3 的热更新接口。\n"
        << "  4. 若目标为开启了 OpenSSH Server 的 Windows：把 `OmniKVMTargetAgent.exe` 拷到目标用户目录（如 `%USERPROFILE%\\.local\\bin\\OmniKVMTargetAgent.exe`），配置 `mode=ssh` 且 `remote_agent` 指向该 `.exe`（软件会自动以 `--stdio` 免开端口运行！）。\n\n"
        << "### 步骤 2：如果被控机还没有 SSH（利用 OmniKVM 硬件控机全自动部署！）\n"
        << "- **Linux / Bazzite / macOS 目标**：\n"
        << "  1. 用 `/api/screenshot.png` + `/api/cmd` + `/api/type_text` 在被控端打开终端，查看局域网 IP (`ip -4 addr` 或 `ifconfig`) 与用户名 (`whoami`)。\n"
        << "  2. 若本机 `~/.ssh/id_ed25519.pub` 不存在则先在本机生成；优先复用已有 `.pub` 公钥，写入被控端 `~/.ssh/authorized_keys`（权限 `700/600`），并启动 `sshd`（或 macOS 远程登录）。\n"
        << "  3. 验证免密 SSH 成功后，上传 `omnikvm_sync_agent.py` 到 `~/.local/bin/omnikvm_sync_agent.py`。\n"
        << "- **Windows 目标（无 SSH）**：\n"
        << "  - 方案 A（推荐开启 SSH）：通过 KVM 打开管理员 PowerShell 启用 `OpenSSH.Server`，把本机公钥写入 `C:\\ProgramData\\ssh\\administrators_authorized_keys`（或普通用户 `~/.ssh/authorized_keys`），再部署 `OmniKVMTargetAgent.exe` 走 `mode=ssh`。\n"
        << "  - 方案 B（极简免 SSH）：把 `OmniKVMTargetAgent.exe`（296 KB 单文件，零依赖）传到目标 Windows 运行（可指定 `--port 8766 --token <随机口令>`），再将 `OmniKVMNative` 切到 `mode=tcp`。\n"
        << "- **陌生电脑 / BIOS / 无网络环境**：直接调用步骤 3 切为 `mode=off`（纯硬件模式），避免向其他电脑串台。\n\n"
        << "### 步骤 3：调用热更新接口立即生效（无需重启 OmniKVMNative.exe）\n"
        << "向 `POST " << base << "/api/sync_config` 提交 JSON：\n"
        << "```json\n"
        << "{\n"
        << "  \"enabled\": true,\n"
        << "  \"mode\": \"ssh\",\n"
        << "  \"ssh_target\": \"<已有SSH别名或user@ip>\",\n"
        << "  \"remote_agent\": \"~/.local/bin/omnikvm_sync_agent.py\",\n"
        << "  \"tcp_host\": \"\",\n"
        << "  \"tcp_port\": 8766,\n"
        << "  \"token\": \"omnikvm\",\n"
        << "  \"max_auto_pull_mb\": 100\n"
        << "}\n"
        << "```\n"
        << "提交后等待 1~2 秒再次查询 `GET " << base << "/api/status`，确认 `sync_connected == true` 即部署完成！\n\n"
        << "## 四、（可选）标准 MCP Server 配置\n"
        << "如果你的客户端支持 MCP，可直接把下方配置加入 `mcpServers`（已自动适配本机路径）：\n"
        << "```json\n"
        << build_mcp_json(rp)
        << "```\n";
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
    oss << "请帮我为当前插在 OmniKVM-One 上的被控电脑自动配置「双向剪贴板 + 拖拽传文件」。\n\n"
        << "### 当前自动检测状态\n"
        << build_ssh_summary_lines(cfg, connected, peer, disc)
        << "- 本地 KVM 控制接口: `" << base << "`（`/api/status`, `/api/screenshot.png?max_width=1280`, `/api/cmd`, `/api/type_text`, `/api/sync_config`, `/api/sync_agent.py`）\n";
    if (!rp.sync_agent_py.empty()) oss << "- 跨平台同步脚本: `" << rp.sync_agent_py << "`\n";
    if (!rp.target_agent_exe.empty()) oss << "- Windows 免安装被控代理: `" << rp.target_agent_exe << "`\n";
    oss << "\n### 请按下面顺序执行：\n"
        << "1. 先请求 `GET " << base << "/api/screenshot.png?max_width=1280` 和 `GET " << base << "/api/sync_config`，确认画面里当前连的是哪台电脑（OS / 主机名 / IP）。\n"
        << "2. **优先利用本机已有 SSH**：检查上述已有 `ssh_target`、`~/.ssh/config` 别名和 `known_hosts` 中是否已有免密 SSH 指向当前这台机器；如果有，直接复用，不要改动已有 `~/.ssh/config` 或覆盖已有密钥。\n"
        << "3. 如果当前被控电脑尚未开通免密 SSH：\n"
        << "   - 通过 OmniKVM 硬件键鼠（`/api/cmd`、`/api/type_text`）帮我在被控电脑上开启 SSH 并导入本机已有公钥（或若是 Windows 且不想开 SSH，则引导运行 `OmniKVMTargetAgent.exe` 走 `mode=tcp`）。\n"
        << "   - 若需要输入 sudo/登录密码，先暂停询问我，不要猜密码。\n"
        << "4. 部署用户级同步代理（Linux/macOS 放到 `~/.local/bin/omnikvm_sync_agent.py`，不改系统只读根目录；Windows 放到用户目录 `OmniKVMTargetAgent.exe`）。\n"
        << "5. 调用 `POST " << base << "/api/sync_config` 写入并热启用配置，最后通过 `GET " << base << "/api/status` 验证 `sync_connected == true` 并告诉我结果。\n";
    return oss.str();
}

} // namespace agent_kit
