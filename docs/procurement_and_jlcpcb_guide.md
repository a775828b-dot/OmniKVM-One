# OmniKVM-One Rev 3.0 嘉立创单板下单与一键启用指南（真·全集成版）

> **无需购买任何淘宝采集模块、无需排线、无需外部烧录器、零焊接** —— 嘉立创焊好寄来一块名片大小的 `78 × 56 mm` 完整主板，接 1 根 USB 3.0 线就能一键刷写 ESP32-S3 并自动帮板载 MS2130 烧录固件！

---

## 一、 只需准备的基础线材（约 ¥30，不再买采集卡！）

| 序号 | 物品 | 说明 | 参考价 |
| :---: | :--- | :--- | :---: |
| 1 | **USB 3.0 5Gbps 数据线（C-to-C 或 A-to-C）** | 接控制端 A 的唯一主线（**务必买 5Gbps 数据线，别用纯充电线**） | ¥15 |
| 2 | **迷你 DP 公转 HDMI 母转接头** | B 电脑只有 DP 口时套上即用 | ¥10 |
| 3 | **母对母 2.54mm 彩色杜邦线（20cm）** | 接 B 主板 `POWER SW` / `RESET SW` / `POWER LED`（无极性正反插皆可） | ¥5 |
| 4 | *（可选散热加强）* **14×14×4mm 背胶铝散热片** | 可选贴在板载 MS2130 芯片上 | ¥3 |
| 5 | *（控手机可选）* **Type-C 转 HDMI+USB 扩展坞** | 仅控支持视频输出的旗舰手机时需要 | ¥35～45 |

---

## 二、 嘉立创 4 层单板 PCBA 下单参数（预计全包 ¥240～340）

工程文件位置：`hardware\pcb\`：
- 物料清单：[BOM_JLCPCB.csv](../hardware/pcb/BOM_JLCPCB.csv)（已核验立创商城 C 编号，含 `MS2130 C5905137`、`W25Q16 C131025`、`ESP32-S3 C5237305`、`VL817 C209756` 等）
- 器件坐标：[CPL_placement_plan.csv](../hardware/pcb/CPL_placement_plan.csv)
- KiCad 8/9 工程：`hardware\pcb\kicad\omnikvm_b.kicad_pro`

**推荐工艺参数：**
- **层数与叠层**：4 层板 · **`JLC04161H-7628`** · 板厚 `1.6 mm` · **勾选阻抗控制**
- **表面工艺**：**沉金（ENIG）**（保证 `MS2130` QFN-64 与 `VL817` QFN-76 高贴片良率）
- **下单前必查**：由于是单板集成 **HDMI 100Ω（4对）+ USB 3.0 90Ω（2对）** 双高速差分通道，提交 Gerber 付款前请务必在 KiCad 8/9（或立创 EDA 专业版）中完成物理铜皮布线、绑定官方焊盘、跑通 DRC 并用 **嘉立创免费 DFM + 3D 贴片预览** 逐颗核对芯片 1 脚朝向后再付款。

---

## 三、 收到焊接好的单板后：3 分钟首次初始化（全程 1 根 USB 线！）

1. **只插 1 根 USB 3.0 线连到 A 电脑**（B 电脑先不用插）。
2. **第 1 步：一键刷入 ESP32-S3 固件**（无需按任何按键）：
   ```powershell
   cd .\\firmware\esp32s3_omnikvm
   pio run -t upload
   ```
3. **第 2 步：让 ESP32-S3 自动给板载 MS2130 空 Flash 写固件（0.8 秒完成！）**：
   - 获取开源 MS2130 固件（例如 GitHub `YuzukiHD/YuzukiLOHCC-PRO/Firmware/YuzukiLOHCCPro.bin`），运行：
     ```powershell
     .\\.venv\Scripts\python.exe .\\software\flash_ms2130.py --port COM5 --firmware YuzukiLOHCCPro.bin
     ```
   - 或者在浏览器 KVM 控制台（`http://127.0.0.1:8765`）里直接点击「**一键初始化 MS2130**」上传 `.bin` 文件。
   - ESP32-S3 会自动切断 MS2130 电源 → 把 `W25Q16` 切给自己 → 烧录并 CRC 校验 → 释放上电 → **A 电脑瞬间弹出 1080P@60fps 采集卡与 48kHz 音频设备！**

---

## 四、 如何用共享网口给 B 电脑装系统（无需 TF 卡槽！）

1. 用一根普通网线连接主板的 `RJ45` 口与 B 电脑网口。
2. 在 A 电脑 KVM 控制台里点一下「**开启共享网口**」（紫色灯亮起，RTL8152B 通电）。
3. 在 A 电脑上打开免费免安装的 **iVentoy**，把 Windows / Linux `.iso` 丢进 `iso` 文件夹并点启动。
4. 在控制台里点「**ATX 重启**」并按 `F12` / `F2` 选择 **Network / PXE Boot**，B 电脑直接通过网线加载 A 电脑硬盘里的 ISO 装系统（百兆满速约 11 MB/s），装完系统再点「**关闭共享网口**」恢复彻底物理断网！

---

## 五、 后续随时打印迷你外壳（`86 × 64 × 23 mm`，约 ¥30～45）

裸板测爽后，上传 `hardware\enclosure\output\` 中的 3 个 STL 文件到 **嘉立创 3D 打印**（SLA 光固化黑树脂），收到后用 4 颗 M2.5×8mm 自攻螺丝从底部直拧合盖即可。
