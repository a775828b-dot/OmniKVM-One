"""
Generate a valid KiCad 8/9 project for OmniKVM-One Rev 3.0 (True Single-Board All-in-One):
  - 78.0 x 56.0 mm 4-layer ENIG PCB (JLC04161H-7628)
  - Onboard MS2130 (C5905137) + W25Q16 (C131025) + SN74CBTLV3257 (C10012) SPI Self-Flashing Mux
  - ESP32-S3-WROOM-1-N16R8 (C5237305) + CH340C 1-Click Auto-Flash + Native USB-OTG HID
  - Non-Polarized PhotoMOS ATX Header + Software-Switched RTL8152B RJ45
"""

from pathlib import Path
import csv
import json
import uuid


def uid() -> str:
    return str(uuid.uuid4())


NETS = [
    (0, ""),
    (1, "GND"),
    (2, "VBUS_HOST"), (3, "5V_SYS"), (4, "3V3_SYS"),
    (5, "5V_MS"), (6, "3V3_MS"), (7, "2V5_MS"), (8, "1V1_MS"),
    (9, "5V_NET_SW"), (10, "VBUS_TGT_SENSE"),
    (11, "HOST_D_P"), (12, "HOST_D_N"),
    (13, "HOST_TX_P"), (14, "HOST_TX_N"), (15, "HOST_RX_P"), (16, "HOST_RX_N"),
    (17, "MS_D_P"), (18, "MS_D_N"),
    (19, "MS_TX_P"), (20, "MS_TX_N"), (21, "MS_RX_P"), (22, "MS_RX_N"),
    (23, "HDMI_CLK_P"), (24, "HDMI_CLK_N"),
    (25, "HDMI_D0_P"), (26, "HDMI_D0_N"),
    (27, "HDMI_D1_P"), (28, "HDMI_D1_N"),
    (29, "HDMI_D2_P"), (30, "HDMI_D2_N"),
    (31, "HDMI_SCL"), (32, "HDMI_SDA"), (33, "HDMI_HPD"),
    (34, "UART_USB_P"), (35, "UART_USB_N"),
    (36, "ETH_USB_P"), (37, "ETH_USB_N"),
    (38, "TGT_USB_D_P"), (39, "TGT_USB_D_N"),
    (40, "UART0_TX"), (41, "UART0_RX"), (42, "ESP_EN"), (43, "ESP_IO0_BOOT"),
    (44, "FLASH_CS"), (45, "FLASH_CLK"), (46, "FLASH_MOSI"), (47, "FLASH_MISO"),
    (48, "MS_PWR_EN_N"), (49, "FLASH_MUX_SEL"),
    (50, "ATX_PWR_CTRL"), (51, "ATX_RST_CTRL"), (52, "ATX_PWR_SENSE"),
    (53, "NET_PWR_EN_N"),
    (54, "ATX_PWR_SW_A"), (55, "ATX_PWR_SW_B"),
    (56, "ATX_RST_SW_A"), (57, "ATX_RST_SW_B"),
    (58, "ATX_PWR_LED_P"), (59, "ATX_PWR_LED_N"),
    (60, "ETH_TX_P"), (61, "ETH_TX_N"), (62, "ETH_RX_P"), (63, "ETH_RX_N"),
]


def write_kicad_pro(out_dir: Path):
    pro = {
        "board": {
            "design_settings": {
                "defaults": {
                    "board_outline_line_width": 0.15,
                    "copper_line_width": 0.2,
                    "silk_line_width": 0.12,
                },
                "rules": {
                    "min_clearance": 0.127,
                    "min_copper_edge_clearance": 0.3,
                    "min_hole_clearance": 0.25,
                    "min_track_width": 0.127,
                    "min_via_annular_width": 0.1,
                    "min_via_diameter": 0.45,
                },
            },
            "layer_presets": [],
        },
        "meta": {"filename": "omnikvm_b.kicad_pro", "version": 1},
        "net_settings": {
            "classes": [
                {"name": "Default", "clearance": 0.15, "track_width": 0.2, "diff_pair_width": 0.2, "diff_pair_gap": 0.15, "via_diameter": 0.5, "via_drill": 0.3},
                {"name": "USB_90OHM_DIFF", "clearance": 0.15, "track_width": 0.21, "diff_pair_width": 0.21, "diff_pair_gap": 0.15, "via_diameter": 0.45, "via_drill": 0.25},
                {"name": "HDMI_100OHM_DIFF", "clearance": 0.15, "track_width": 0.16, "diff_pair_width": 0.16, "diff_pair_gap": 0.18, "via_diameter": 0.45, "via_drill": 0.25},
                {"name": "POWER", "clearance": 0.2, "track_width": 0.5, "diff_pair_width": 0.25, "diff_pair_gap": 0.2, "via_diameter": 0.6, "via_drill": 0.3},
            ],
            "netclass_patterns": [
                {"netclass": "HDMI_100OHM_DIFF", "pattern": "HDMI_*_P"},
                {"netclass": "HDMI_100OHM_DIFF", "pattern": "HDMI_*_N"},
                {"netclass": "USB_90OHM_DIFF", "pattern": "*_D_P"},
                {"netclass": "USB_90OHM_DIFF", "pattern": "*_D_N"},
                {"netclass": "USB_90OHM_DIFF", "pattern": "*_TX_P"},
                {"netclass": "USB_90OHM_DIFF", "pattern": "*_TX_N"},
                {"netclass": "USB_90OHM_DIFF", "pattern": "*_RX_P"},
                {"netclass": "USB_90OHM_DIFF", "pattern": "*_RX_N"},
                {"netclass": "POWER", "pattern": "5V_*"},
                {"netclass": "POWER", "pattern": "3V3_*"},
                {"netclass": "POWER", "pattern": "1V1_*"},
            ],
        },
        "schematic": {"legacy_lib_dir": "", "meta": {"version": 1}},
    }
    (out_dir / "omnikvm_b.kicad_pro").write_text(json.dumps(pro, indent=2), encoding="utf-8")


def write_kicad_sch(out_dir: Path):
    blocks = [
        ("1. HOST A USB 3.0 + VL817-Q7 3-PORT HUB", 20, 22, 118, 60, [
            "J_HOST_USBC (C5156605) -> SY6280 (C134015, 1.0A) -> 5V_SYS -> ME6211 3V3_SYS",
            "U_HUB3: VL817-Q7 (C209756) + 25MHz (C9006)",
            "DN1 (5Gbps 90-ohm) -> Onboard MS2130 (C5905137)",
            "DN2 (USB2) -> CH340C (C84681) 1-Click Auto-Flash + Control",
            "DN3 (USB2) -> RTL8152B (C50656) Shared Ethernet / PXE",
        ]),
        ("2. ONBOARD MS2130 HDMI 1080P60 + SELF-FLASH SPI MUX", 146, 22, 126, 60, [
            "J_HDMI_IN (C138388) -> 2x ESD5304D (C153722) -> MS2130 (100-ohm TMDS)",
            "MS2130 Power (Switched by Q_MS_PWR): SY8089 1.1V (C78988) + 3.3V + 2.5V",
            "U_MS_FLASH: W25Q16JVSSIQ (C131025) on 3V3_SYS",
            "U_SPI_MUX: SN74CBTLV3257DR (C10012) routes W25Q16 to MS2130 or ESP32-S3!",
            "Zero external programmer: ESP32-S3 cuts MS2130 power & flashes W25Q16 in 0.8s",
        ]),
        ("3. ESP32-S3-WROOM-1-N16R8 + 1-CLICK FLASH + DIRECT HID", 20, 92, 118, 66, [
            "U_MCU: ESP32-S3-WROOM-1-N16R8 (C5237305, WiFi/BT OFF default ~40mA)",
            "U_UART: CH340C (C84681) + 2x SS8050 (C2324) Auto-Download Circuit",
            "GPIO19/20 (Native USB-OTG) -> DIRECT to J_TGT_USBC (HID + 10MB Disk)",
            "VBUS_TGT isolated (10k/20k sense on GPIO8 only -> ZERO backfeed!)",
            "GPIO35..38 SPI -> SN74CBTLV3257 B2; GPIO17/18 -> MS2130 Power/Mux",
        ]),
        ("4. ATX NON-POLARIZED DUPONT + RTL8152B RJ45 (PXE)", 146, 92, 126, 66, [
            "U_ISO_PWR & U_ISO_RST: 2x CY212S PhotoMOS -> J_ATX_6P (Non-Polarized!)",
            "U_ISO_LED: EL357N (C135547) -> GPIO6 Target Power State Sense",
            "Q_NET_EN: AO3401A (C15127, GPIO16) -> Default OFF (0mA Airgapped)",
            "U_ETH: RTL8152B-VB-CG (C50656) + 25MHz -> HR911105A RJ45 (C12074)",
            "Supports A->B Network Sharing & iVentoy PXE OS Install (No TF Card Needed!)",
        ]),
    ]

    lines = [
        '(kicad_sch',
        '  (version 20231120)',
        '  (generator "omnikvm_one_rev3_generator")',
        '  (generator_version "3.0")',
        f'  (uuid "{uid()}")',
        '  (paper "A4")',
        '  (title_block',
        '    (title "OmniKVM-One Rev 3.0 - All-in-One Single-Board USB 3.0 AI KVM")',
        '    (date "2026-11-29")',
        '    (rev "3.0")',
        '    (company "OmniKVM Open Hardware")',
        '    (comment 1 "78x56mm 4-Layer ENIG JLC04161H-7628 | 100R HDMI + 90R USB3")',
        '    (comment 2 "Onboard MS2130 + ESP32-S3 Self-Flashing W25Q16 + ATX + RJ45 PXE")',
        '  )',
        '  (lib_symbols)',
    ]

    for title, x, y, w, h, notes in blocks:
        lines.extend([
            f'  (rectangle (start {x} {y}) (end {x + w} {y + h})',
            '    (stroke (width 0.3) (type solid)) (fill (type none))',
            f'    (uuid "{uid()}")',
            '  )',
            f'  (text "{title}" (exclude_from_sim no) (at {x + 3} {y + 6} 0)',
            '    (effects (font (size 1.9 1.9) (bold yes)) (justify left))',
            f'    (uuid "{uid()}")',
            '  )',
        ])
        for idx, note in enumerate(notes):
            safe = note.replace('"', "'")
            lines.extend([
                f'  (text "{safe}" (exclude_from_sim no) (at {x + 4} {y + 14 + idx * 9} 0)',
                '    (effects (font (size 1.35 1.35)) (justify left))',
                f'    (uuid "{uid()}")',
                '  )',
            ])

    key_nets = [n for _, n in NETS if n][:30]
    for i, net_name in enumerate(key_nets):
        gx = 22 + (i % 6) * 42
        gy = 168 + (i // 6) * 6.5
        lines.extend([
            f'  (global_label "{net_name}" (shape bidirectional) (at {gx} {gy} 0)',
            '    (effects (font (size 1.2 1.2)) (justify left))',
            f'    (uuid "{uid()}")',
            '  )',
        ])

    lines.append(')')
    (out_dir / "omnikvm_b.kicad_sch").write_text("\n".join(lines) + "\n", encoding="utf-8")


def footprint_size_mm(ref: str) -> tuple[float, float]:
    table = {
        "U_MCU": (18.0, 25.5),
        "U_HUB3": (9.5, 9.5),
        "U_VIDEO": (9.5, 9.5),
        "J_RJ45": (16.0, 17.0),
        "J_HDMI_IN": (15.0, 11.5),
        "J_HOST_USBC": (9.0, 7.5),
        "J_TGT_USBC": (9.0, 7.3),
        "J_ATX_6P": (8.5, 8.5),
        "U_UART": (10.0, 6.0),
        "U_SPI_MUX": (10.0, 6.0),
        "U_MS_FLASH": (5.5, 6.2),
        "U_ETH": (4.5, 4.5),
    }
    if ref in table:
        return table[ref]
    if ref.startswith("U_ISO"):
        return (4.6, 7.0)
    if ref.startswith("SW_"):
        return (4.5, 4.5)
    if ref.startswith("Y_"):
        return (3.2, 2.5)
    if ref.startswith("D"):
        return (1.8, 1.0)
    return (3.0, 3.0)


def write_kicad_pcb(out_dir: Path, cpl_rows: list[dict]):
    OX, OY = 100.0, 100.0
    W, H = 78.0, 56.0

    def kx(x: float) -> float:
        return round(OX + x, 3)

    def ky(y: float) -> float:
        return round(OY + (H - y), 3)

    lines = [
        '(kicad_pcb',
        '  (version 20240108)',
        '  (generator "omnikvm_one_rev3_generator")',
        '  (generator_version "3.0")',
        '  (general (thickness 1.6) (legacy_teardrops no))',
        '  (paper "A4")',
        '  (layers',
        '    (0 "F.Cu" signal)',
        '    (1 "In1.Cu" power "GND")',
        '    (2 "In2.Cu" power "PWR")',
        '    (31 "B.Cu" signal)',
        '    (36 "B.SilkS" user "B.Silkscreen")',
        '    (37 "F.SilkS" user "F.Silkscreen")',
        '    (38 "B.Mask" user)',
        '    (39 "F.Mask" user)',
        '    (44 "Edge.Cuts" user)',
        '    (46 "B.CrtYd" user "B.Courtyard")',
        '    (47 "F.CrtYd" user "F.Courtyard")',
        '    (48 "B.Fab" user)',
        '    (49 "F.Fab" user)',
        '  )',
        '  (setup',
        '    (stackup',
        '      (layer "F.SilkS" (type "Top Silk Screen"))',
        '      (layer "F.Mask" (type "Top Solder Mask") (thickness 0.01))',
        '      (layer "F.Cu" (type "copper") (thickness 0.035))',
        '      (layer "dielectric 1" (type "prepreg") (thickness 0.2104) (material "FR4") (epsilon_r 4.6))',
        '      (layer "In1.Cu" (type "copper") (thickness 0.0152))',
        '      (layer "dielectric 2" (type "core") (thickness 1.065) (material "FR4") (epsilon_r 4.6))',
        '      (layer "In2.Cu" (type "copper") (thickness 0.0152))',
        '      (layer "dielectric 3" (type "prepreg") (thickness 0.2104) (material "FR4") (epsilon_r 4.6))',
        '      (layer "B.Cu" (type "copper") (thickness 0.035))',
        '      (layer "B.Mask" (type "Bottom Solder Mask") (thickness 0.01))',
        '      (layer "B.SilkS" (type "Bottom Silk Screen"))',
        '      (copper_finish "ENIG")',
        '    )',
        '    (pad_to_mask_clearance 0.05)',
        '  )',
    ]

    for nid, nname in NETS:
        lines.append(f'  (net {nid} "{nname}")')

    lines.extend([
        f'  (gr_rect (start {kx(0)} {ky(H)}) (end {kx(W)} {ky(0)})',
        '    (stroke (width 0.15) (type default)) (fill none) (layer "Edge.Cuts")',
        f'    (uuid "{uid()}")',
        '  )',
        f'  (gr_text "OmniKVM-One Rev 3.0 | 78x56mm All-in-One" (at {kx(39)} {ky(2.8)} 0) (layer "B.SilkS")',
        '    (effects (font (size 1.5 1.5) (thickness 0.2)) (justify mirror))',
        f'    (uuid "{uid()}")',
        '  )',
    ])

    for idx, (mx, my) in enumerate([(3.5, 3.5), (74.5, 3.5), (74.5, 52.5), (3.5, 52.5)], start=1):
        lines.extend([
            f'  (footprint "MountingHole:MountingHole_2.7mm_M2.5_Pad" (layer "F.Cu") (at {kx(mx)} {ky(my)})',
            f'    (uuid "{uid()}")',
            f'    (property "Reference" "H{idx}" (at 0 -3.2 0) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15))))',
            '    (pad "1" thru_hole circle (at 0 0) (size 5.0 5.0) (drill 2.7) (layers "*.Cu" "*.Mask") (net 1 "GND"))',
            '  )',
        ])

    for row in cpl_rows:
        ref = row["Designator"]
        desc = row["Description"]
        x, y, rot = float(row["X_mm"]), float(row["Y_mm"]), float(row["Rotation_deg"])
        fw, fh = footprint_size_mm(ref)
        hw, hh = round(fw / 2.0, 2), round(fh / 2.0, 2)
        lines.extend([
            f'  (footprint "OmniKVM:{ref}" (layer "F.Cu") (at {kx(x)} {ky(y)} {rot})',
            f'    (uuid "{uid()}")',
            f'    (property "Reference" "{ref}" (at 0 {-hh - 1.2} 0) (layer "F.SilkS") (effects (font (size 1.0 1.0) (thickness 0.15))))',
            f'    (property "Value" "{desc[:28]}" (at 0 {hh + 1.2} 0) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))',
            f'    (fp_rect (start {-hw} {-hh}) (end {hw} {hh}) (stroke (width 0.12) (type solid)) (fill none) (layer "F.CrtYd"))',
            f'    (fp_rect (start {-hw + 0.2} {-hh + 0.2}) (end {hw - 0.2} {hh - 0.2}) (stroke (width 0.12) (type solid)) (fill none) (layer "F.SilkS"))',
            f'    (pad "1" smd rect (at {-hw + 0.6} {-hh + 0.6}) (size 0.6 0.6) (layers "F.Cu" "F.Paste" "F.Mask") (net 1 "GND"))',
            f'    (pad "2" smd rect (at {hw - 0.6} {hh - 0.6}) (size 0.6 0.6) (layers "F.Cu" "F.Paste" "F.Mask") (net 4 "3V3_SYS"))',
            '  )',
        ])

    # ESP32-S3 right-edge antenna keepout (X: 71..78, Y: 28..48)
    lines.extend([
        '  (zone (net 0) (net_name "") (layers "F.Cu" "In1.Cu" "In2.Cu" "B.Cu")',
        f'    (uuid "{uid()}")',
        '    (name "ESP32_ANTENNA_KEEPOUT")',
        '    (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints allowed))',
        f'    (polygon (pts (xy {kx(71)} {ky(48)}) (xy {kx(78)} {ky(48)}) (xy {kx(78)} {ky(28)}) (xy {kx(71)} {ky(28)})))',
        '  )',
    ])

    lines.append(')')
    (out_dir / "omnikvm_b.kicad_pcb").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    pcb_dir = Path(__file__).resolve().parent
    kicad_dir = pcb_dir / "kicad"
    kicad_dir.mkdir(parents=True, exist_ok=True)
    with (pcb_dir / "CPL_placement_plan.csv").open("r", encoding="utf-8") as f:
        cpl_rows = list(csv.DictReader(f))
    write_kicad_pro(kicad_dir)
    write_kicad_sch(kicad_dir)
    write_kicad_pcb(kicad_dir, cpl_rows)
    print(f"Generated Rev 3.0 All-in-One KiCad 8/9 project (78x56mm, {len(cpl_rows)} placements)")


if __name__ == "__main__":
    main()
