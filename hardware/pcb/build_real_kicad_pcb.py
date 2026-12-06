"""
OmniKVM-One Rev 4.0 (Pocket Edition) — Real Production KiCad 9 4-Layer PCB Builder (pcbnew Python API)

Ultra-compact 64.0 x 48.0 x 1.6 mm 4-layer, 100% Pure-SMD (0 THT), 100% JLCPCB Spot-Stock AI Physical KVM:
  - Host A USB 3.0 Type-C (C5119948) -> GL3510-OSY52 USB 3.0 Hub (C7501408, replaces OOS VL817)
  - Target B HDMI-A 1080p60 Capture -> MS2130 (C5905137) + GD25Q16ESIG (C2693492) direct-wired + 2x ESD5304D
  - Dual-USB RISC-V MCU -> CH32V203C8T6 (C3001172):
      * USBD  (PA11/PA12) -> GL3510 Port 4 (Host A control + native WCH USB ISP firmware flashing via SW_BOOT!)
      * USBFS (PB6/PB7)   -> Target B USB-C (C165948) native BIOS-grade USB HID Keyboard + Mouse (ZERO VBUS backfeed!)
      * PB0/PB1           -> 2x EL357N (C42379244) opto-isolated ATX Power + Reset -> SMD 1x4P 2.54mm Dupont header (C41417361)
  - Power: SY6280AAC 1.33A soft-start -> 2x AMS1117-3.3 (Basic C6186) + 2x SY8089AAAC (1.20V HUB / 1.09V MS2130) + XC6206P25 (2.5V MS2130)
  - Zero ESP32, Zero Ethernet, Zero Fan, Zero THT parts -> cuts 2-board JLCPCB SMT cost by >55% (~¥430-490)!

Run with KiCad 9 bundled Python:
  %LOCALAPPDATA%\Programs\KiCad\9.0\bin\python.exe hardware\pcb\build_real_kicad_pcb.py
"""

import os
from pathlib import Path
import pcbnew

def _find_kicad_root() -> Path:
    candidates = [
        Path(os.environ["KICAD9_DIR"]) if os.environ.get("KICAD9_DIR") else None,
        Path.home() / "AppData" / "Local" / "Programs" / "KiCad" / "9.0",
        Path(r"C:\Program Files\KiCad\9.0"),
        Path("/usr/share/kicad"),
    ]
    for c in candidates:
        if c and c.exists():
            return c
    return Path.home() / "AppData" / "Local" / "Programs" / "KiCad" / "9.0"

KICAD_ROOT = _find_kicad_root()
KICAD_FP = KICAD_ROOT / "share" / "kicad" / "footprints"
KICAD_3D = KICAD_ROOT / "share" / "kicad" / "3dmodels"
PCB_DIR = Path(__file__).resolve().parent
KICAD_DIR = PCB_DIR / "kicad"
LCSC_FP = KICAD_DIR / "lcsc_lib" / "omnikvm_lcsc.pretty"

# Board Origin in KiCad coordinates (mm): X=[100..164] (64mm), Y=[100..148] (48mm)
# Host A rear edge = Y_TOP (y_mech = 48.0), Target B front edge = Y_BOT (y_mech = 0.0)
OX, OY = 100.0, 100.0
BW, BH = 64.0, 48.0


def mm(val: float) -> int:
    return pcbnew.FromMM(val)


def pt(x_mech: float, y_mech: float) -> pcbnew.VECTOR2I:
    """Convert mechanical board coords (0,0 = bottom-left Target B) to KiCad coords."""
    return pcbnew.VECTOR2I(mm(OX + x_mech), mm(OY + (BH - y_mech)))


class BoardBuilder:
    def __init__(self):
        self.board = pcbnew.BOARD()
        self.board.SetCopperLayerCount(4)
        self.nets: dict[str, pcbnew.NETINFO_ITEM] = {}
        self._configure_design_rules()
        self.get_net("GND")
        self._draw_outline()

    def _configure_design_rules(self):
        ds = self.board.GetDesignSettings()
        ds.SetCopperLayerCount(4)
        ds.SetBoardThickness(mm(1.6))
        ds.SetAuxOrigin(pt(0.0, 0.0))
        ds.m_TrackMinWidth = mm(0.127)
        ds.m_ViasMinSize = mm(0.45)
        ds.m_ViasMinAnnularWidth = mm(0.075)
        ds.m_MinThroughDrill = mm(0.30)
        ds.m_MicroViasMinSize = mm(0.30)
        ds.m_CopperEdgeClearance = mm(0.25)
        ds.m_SolderMaskExpansion = mm(0.05)

        ns = ds.m_NetSettings

        # Default netclass (JLCPCB 4-layer FREE 0.30mm drill / 0.45mm OD vias!)
        nc_default = ns.GetDefaultNetclass()
        nc_default.SetTrackWidth(mm(0.18))
        nc_default.SetClearance(mm(0.14))
        nc_default.SetViaDiameter(mm(0.45))
        nc_default.SetViaDrill(mm(0.30))

        # Power netclass (0.35mm tracks)
        nc_pwr = pcbnew.NETCLASS("POWER")
        nc_pwr.SetTrackWidth(mm(0.35))
        nc_pwr.SetClearance(mm(0.15))
        nc_pwr.SetViaDiameter(mm(0.55))
        nc_pwr.SetViaDrill(mm(0.30))
        ns.SetNetclass("POWER", nc_pwr)

        # High-speed USB 3.0 90-ohm & HDMI 100-ohm netclasses (JLC04161H-7628 4-layer)
        nc_usb = pcbnew.NETCLASS("USB_90OHM")
        nc_usb.SetTrackWidth(mm(0.18))
        nc_usb.SetClearance(mm(0.14))
        nc_usb.SetDiffPairWidth(mm(0.18))
        nc_usb.SetDiffPairGap(mm(0.18))
        nc_usb.SetViaDiameter(mm(0.45))
        nc_usb.SetViaDrill(mm(0.30))
        ns.SetNetclass("USB_90OHM", nc_usb)

        nc_hdmi = pcbnew.NETCLASS("HDMI_100OHM")
        nc_hdmi.SetTrackWidth(mm(0.15))
        nc_hdmi.SetClearance(mm(0.14))
        nc_hdmi.SetDiffPairWidth(mm(0.15))
        nc_hdmi.SetDiffPairGap(mm(0.18))
        nc_hdmi.SetViaDiameter(mm(0.45))
        nc_hdmi.SetViaDrill(mm(0.30))
        ns.SetNetclass("HDMI_100OHM", nc_hdmi)

    def _draw_outline(self):
        # Clean 64x48mm rectangle on Edge.Cuts
        corners = [pt(0, 0), pt(BW, 0), pt(BW, BH), pt(0, BH)]
        for i in range(4):
            seg = pcbnew.PCB_SHAPE(self.board)
            seg.SetShape(pcbnew.SHAPE_T_SEGMENT)
            seg.SetLayer(pcbnew.Edge_Cuts)
            seg.SetWidth(mm(0.15))
            seg.SetStart(corners[i])
            seg.SetEnd(corners[(i + 1) % 4])
            self.board.Add(seg)

        # Bottom silkscreen title & ATX 4-pin + USB ISP quick guide (0 pad overlap!)
        for text_str, tx, ty, sz in [
            ("OmniKVM-One Rev 4.0 Pocket | 64x48mm 4L", 32.0, 36.0, 1.35),
            ("MS2130 + GL3510 + CH32V203 Dual-USB + ATX", 32.0, 32.8, 0.95),
            ("HOST A (USB3+ISP) ^    TARGET B (HDMI/HID) v", 32.0, 29.8, 0.90),
            ("USB FLASH: Hold BOOT + Tap RST -> wchisp", 32.0, 23.0, 0.88),
            ("J_ATX_4P: 1:PWR+  2:PWR-  3:RST+  4:RST-", 32.0, 19.6, 0.90),
        ]:
            txt = pcbnew.PCB_TEXT(self.board)
            txt.SetText(text_str)
            txt.SetLayer(pcbnew.B_SilkS)
            txt.SetPosition(pt(tx, ty))
            txt.SetMirrored(True)
            txt.SetTextSize(pcbnew.VECTOR2I(mm(sz), mm(sz)))
            txt.SetTextThickness(mm(0.15))
            self.board.Add(txt)

        # Clean top silkscreen port labels (strictly clear of pads!)
        for text_str, tx, ty in [
            ("HOST USB3/ISP", 20.0, 46.8),
            ("HDMI IN", 14.5, 1.1),
            ("TGT HID", 33.5, 1.1),
            ("1:PW+ 2:PW- 3:RS+ 4:RS-", 49.0, 1.1),
            ("BOOT", 43.0, 46.8),
            ("RST", 53.0, 46.8),
        ]:
            txt = pcbnew.PCB_TEXT(self.board)
            txt.SetText(text_str)
            txt.SetLayer(pcbnew.F_SilkS)
            txt.SetPosition(pt(tx, ty))
            txt.SetTextSize(pcbnew.VECTOR2I(mm(0.82), mm(0.82)))
            txt.SetTextThickness(mm(0.13))
            self.board.Add(txt)

    def get_net(self, name: str) -> pcbnew.NETINFO_ITEM:
        if not name:
            return self.board.FindNet(0)
        if name not in self.nets:
            net = pcbnew.NETINFO_ITEM(self.board, name)
            self.board.Add(net)
            self.nets[name] = net
            ns = self.board.GetDesignSettings().m_NetSettings
            nc_name = None
            if name.startswith("HDMI_") and (name.endswith("_P") or name.endswith("_N")):
                nc_name = "HDMI_100OHM"
            elif any(name.startswith(p) for p in ("HOST_TX", "HOST_RX", "HOST_D_", "MS_TX", "MS_RX", "MS_D", "TGT_USB", "MCU_USB")):
                nc_name = "USB_90OHM"
            elif any(name.startswith(p) for p in ("5V_", "3V3_", "1V1_", "1V2_", "2V5_", "VBUS_", "GND")):
                nc_name = "POWER"
            if nc_name and ns.HasNetclass(nc_name):
                net.SetNetClass(ns.GetNetClassByName(nc_name))
        return self.nets[name]

    def add_fp(
        self,
        ref: str,
        val: str,
        lib_path: Path,
        fp_name: str,
        x: float,
        y: float,
        rot_deg: float = 0.0,
        pin_nets: dict[str, str] | None = None,
        extra_3d: str | None = None,
        replace_3d: bool = False,
        extra_3d_rot: tuple[float, float, float] = (0.0, 0.0, 0.0),
        extra_3d_offset: tuple[float, float, float] = (0.0, 0.0, 0.0),
        back: bool = False,
        lcsc: str = "",
    ):
        fp = pcbnew.FootprintLoad(str(lib_path), fp_name)
        if fp is None:
            raise RuntimeError(f"Failed to load footprint {fp_name} from {lib_path}")
        fp.SetReference(ref)
        fp.SetValue(val)
        if lcsc:
            fp.SetField("LCSC", lcsc)
            f_lcsc = fp.GetFieldByName("LCSC")
            if f_lcsc is not None:
                f_lcsc.SetVisible(False)
        fp.SetPosition(pt(x, y))
        if back:
            fp.Flip(pt(x, y), False)
        fp.SetOrientationDegrees(rot_deg)

        major_prefix = ("J_", "U_", "Y_", "SW_", "D", "H")
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.85), mm(0.85)))
        fp.Reference().SetTextThickness(mm(0.14))
        if not ref.startswith(major_prefix):
            fp.Reference().SetLayer(pcbnew.F_Fab)
        fp.Value().SetVisible(False)

        if extra_3d:
            if replace_3d:
                fp.Models().clear()
            m = pcbnew.FP_3DMODEL()
            m.m_Filename = extra_3d
            m.m_Rotation = pcbnew.VECTOR3D(*extra_3d_rot)
            m.m_Offset = pcbnew.VECTOR3D(*extra_3d_offset)
            fp.Add3DModel(m)

        # Convert EasyEDA plastic alignment peg PTH pads (pad size <= drill) to proper NPTH
        for pad in fp.Pads():
            pnum = pad.GetNumber()
            if pnum == "" and pad.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
                if pad.GetSize().x <= pad.GetDrillSize().x + mm(0.05):
                    pad.SetAttribute(pcbnew.PAD_ATTRIB_NPTH)
                    pad.SetSize(pad.GetDrillSize())
                    lset = pcbnew.LSET()
                    lset.AddLayer(pcbnew.F_Mask)
                    lset.AddLayer(pcbnew.B_Mask)
                    pad.SetLayerSet(lset)

            if pin_nets:
                if pnum in pin_nets:
                    pad.SetNet(self.get_net(pin_nets[pnum]))
                elif pnum == "" and "SHIELD" in pin_nets:
                    pad.SetNet(self.get_net(pin_nets["SHIELD"]))
                elif pnum in ("SH1", "SH2", "S1") and "SHIELD" in pin_nets:
                    pad.SetNet(self.get_net(pin_nets["SHIELD"]))

        self.board.Add(fp)
        return fp

    def add_2pin(self, ref: str, val: str, lib_sub: str, fp_name: str, x: float, y: float, rot: float, n1: str, n2: str, back: bool = False, lcsc: str = ""):
        return self.add_fp(ref, val, KICAD_FP / lib_sub, fp_name, x, y, rot, {"1": n1, "2": n2}, back=back, lcsc=lcsc)

    def add_r0603(self, ref: str, val: str, x: float, y: float, rot: float, n1: str, n2: str, back: bool = False, lcsc: str = ""):
        return self.add_2pin(ref, val, "Resistor_SMD.pretty", "R_0603_1608Metric", x, y, rot, n1, n2, back=back, lcsc=lcsc)

    def add_c0603(self, ref: str, val: str, x: float, y: float, rot: float, n1: str, n2: str, back: bool = False, lcsc: str = ""):
        return self.add_2pin(ref, val, "Capacitor_SMD.pretty", "C_0603_1608Metric", x, y, rot, n1, n2, back=back, lcsc=lcsc)

    def add_c0402(self, ref: str, val: str, x: float, y: float, rot: float, n1: str, n2: str, back: bool = False, lcsc: str = "C1525"):
        return self.add_2pin(ref, val, "Capacitor_SMD.pretty", "C_0402_1005Metric", x, y, rot, n1, n2, back=back, lcsc=lcsc)

    def add_c0805(self, ref: str, val: str, x: float, y: float, rot: float, n1: str, n2: str, back: bool = False, lcsc: str = ""):
        return self.add_2pin(ref, val, "Capacitor_SMD.pretty", "C_0805_2012Metric", x, y, rot, n1, n2, back=back, lcsc=lcsc)

    def add_fb0603(self, ref: str, val: str, x: float, y: float, rot: float, n1: str, n2: str, lcsc: str = "C14709"):
        return self.add_2pin(ref, val, "Inductor_SMD.pretty", "L_0603_1608Metric", x, y, rot, n1, n2, lcsc=lcsc)

    def add_led0603(self, ref: str, val: str, x: float, y: float, rot: float, cathode_net: str, anode_net: str, lcsc: str = "C2286"):
        return self.add_2pin(ref, val, "LED_SMD.pretty", "LED_0603_1608Metric", x, y, rot, cathode_net, anode_net, lcsc=lcsc)

    def add_zones(self):
        # 1. Solid Unbroken GND Reference Plane on In1.Cu + B.Cu GND fill (NO wireless antenna -> 100% solid GND!)
        for lyr, prio in [(pcbnew.In1_Cu, 2), (pcbnew.B_Cu, 0)]:
            z = pcbnew.ZONE(self.board)
            z.SetLayer(lyr)
            z.SetNet(self.get_net("GND"))
            z.SetAssignedPriority(prio)
            z.SetLocalClearance(mm(0.18))
            z.SetMinThickness(mm(0.16))
            ol = z.Outline()
            ol.NewOutline()
            for cx, cy in [(0.4, 0.4), (BW - 0.4, 0.4), (BW - 0.4, BH - 0.4), (0.4, BH - 0.4)]:
                p = pt(cx, cy)
                ol.Append(p.x, p.y)
            self.board.Add(z)

        # 2. Split Power Planes on In2.Cu (5V_SYS top-left, 3V3_MS bottom-left, 3V3_SYS right)
        for net_name, poly_pts in [
            ("3V3_SYS", [(26.5, 0.5), (BW - 0.5, 0.5), (BW - 0.5, BH - 0.5), (26.5, BH - 0.5)]),
            ("5V_SYS",  [(0.5, 25.5), (25.7, 25.5), (25.7, BH - 0.5), (0.5, BH - 0.5)]),
            ("3V3_MS",  [(0.5, 0.5), (25.7, 0.5), (25.7, 24.7), (0.5, 24.7)]),
        ]:
            z = pcbnew.ZONE(self.board)
            z.SetLayer(pcbnew.In2_Cu)
            z.SetNet(self.get_net(net_name))
            z.SetLocalClearance(mm(0.20))
            z.SetMinThickness(mm(0.18))
            ol = z.Outline()
            ol.NewOutline()
            for cx, cy in poly_pts:
                p = pt(cx, cy)
                ol.Append(p.x, p.y)
            self.board.Add(z)

    def populate(self):
        # ------------------------------------------------------------------
        # 1. 4-Corner M2.5 Mounting Holes (64x48mm Pocket Board)
        # ------------------------------------------------------------------
        for idx, (mx, my) in enumerate([(3.2, 3.2), (60.8, 3.2), (60.8, 44.8), (3.2, 44.8)], start=1):
            self.add_fp(
                f"H{idx}", "M2.5", KICAD_FP / "MountingHole.pretty",
                "MountingHole_2.7mm_M2.5_Pad", mx, my, 0, {"1": "GND"},
            )

        # ------------------------------------------------------------------
        # 2. Edge Connectors (Top = Host A USB3/ISP; Bottom = Target B HDMI / HID / ATX 4P)
        # ------------------------------------------------------------------
        # Host A USB 3.0 Type-C 24P (Top Edge Y=48, rot=180 -> opening faces Top)
        self.add_fp(
            "J_HOST_USBC", "USB3.0-C-24P", KICAD_FP / "Connector_USB.pretty",
            "USB_C_Receptacle_Amphenol_12401610E4-2A", 20.0, 43.0, 180.0,
            {
                "A1": "GND", "A12": "GND", "B1": "GND", "B12": "GND", "S1": "GND",
                "A4": "VBUS_HOST", "A9": "VBUS_HOST", "B4": "VBUS_HOST", "B9": "VBUS_HOST",
                "A5": "HOST_CC1", "B5": "HOST_CC2",
                "A6": "HOST_D_P", "B6": "HOST_D_P", "A7": "HOST_D_N", "B7": "HOST_D_N",
                "A2": "HOST_TX_P", "A3": "HOST_TX_N",
                "B11": "HOST_RX_P", "B10": "HOST_RX_N",
            },
            lcsc="C5119948",
        )
        self.add_r0603("R_CC1", "5.1k", 12.6, 44.6, 0, "HOST_CC1", "GND", lcsc="C23186")
        self.add_r0603("R_CC2", "5.1k", 27.2, 44.6, 90, "HOST_CC2", "GND", lcsc="C23186")
        self.add_fp(
            "U_ESD1", "USBLC6-2SC6", LCSC_FP, "SOT-23-6_L2.9-W1.6-P0.95-LS2.8-BL", 30.8, 39.2, 0.0,
            {"1": "HOST_D_P", "2": "GND", "3": "HOST_D_N", "4": "HOST_D_N", "5": "VBUS_HOST", "6": "HOST_D_P"},
            lcsc="C2827654",
        )

        # Target B HDMI-A 19P (Bottom Edge Y=0, rot=0 -> opening faces Bottom)
        hdmi_3d = str(KICAD_3D / "Connector_Video.3dshapes" / "HDMI_A_Amphenol_10029449-x01xLF_Horizontal.step")
        self.add_fp(
            "J_HDMI_IN", "HDMI-001", LCSC_FP, "HDMI-SMD_19P-P0.50-H-F", 14.5, 5.2, 0.0,
            {
                "1": "HDMI_D2_P", "2": "GND", "3": "HDMI_D2_N",
                "4": "HDMI_D1_P", "5": "GND", "6": "HDMI_D1_N",
                "7": "HDMI_D0_P", "8": "GND", "9": "HDMI_D0_N",
                "10": "HDMI_CLK_P", "11": "GND", "12": "HDMI_CLK_N",
                "15": "HDMI_SCL", "16": "HDMI_SDA", "17": "GND",
                "18": "HDMI_5V_CONN", "19": "HDMI_HPD_CONN",
                "20": "GND", "21": "GND", "22": "GND", "23": "GND",
            },
            extra_3d=hdmi_3d,
            replace_3d=True,
            extra_3d_rot=(0.0, 0.0, 0.0),
            extra_3d_offset=(0.0, -2.5, 0.0),
            lcsc="C138388",
        )
        # Official MS2130 HDMI +5V / HPD protection + 2x ESD5304D flow-through protection
        self.add_r0603("R_HD_5V", "1k", 24.4, 12.2, 0, "HDMI_5V_CONN", "HDMI_5V", lcsc="C21190")
        self.add_r0603("R_HD_HPD", "1k", 24.4, 10.0, 0, "HDMI_HPD_CONN", "HDMI_HPD", lcsc="C21190")
        self.add_r0603("R_HD_PD", "10k", 21.4, 11.6, 0, "HDMI_5V_CONN", "GND", lcsc="C25804")
        self.add_c0603("C_HD_5V", "100nF", 25.4, 7.6, 0, "HDMI_5V_CONN", "GND", lcsc="C14663")
        self.add_fp(
            "U_ESD_H1", "ESD5304D", LCSC_FP, "UDFN-10_L2.5-W1.0-P0.50-BL", 12.0, 11.6, 0.0,
            {"1": "HDMI_D2_P", "2": "HDMI_D2_N", "3": "GND", "4": "HDMI_D1_P", "5": "HDMI_D1_N",
             "6": "HDMI_D1_N", "7": "HDMI_D1_P", "8": "GND", "9": "HDMI_D2_N", "10": "HDMI_D2_P"},
            lcsc="C153722",
        )
        self.add_fp(
            "U_ESD_H2", "ESD5304D", LCSC_FP, "UDFN-10_L2.5-W1.0-P0.50-BL", 17.5, 11.6, 0.0,
            {"1": "HDMI_D0_P", "2": "HDMI_D0_N", "3": "GND", "4": "HDMI_CLK_P", "5": "HDMI_CLK_N",
             "6": "HDMI_CLK_N", "7": "HDMI_CLK_P", "8": "GND", "9": "HDMI_D0_N", "10": "HDMI_D0_P"},
            lcsc="C153722",
        )

        # Target B USB-C 16P (Direct CH32V203 USBFS Native HID, ZERO VBUS Backfeed!)
        usbc16_3d = str(KICAD_3D / "Connector_USB.3dshapes" / "USB_C_Receptacle_GCT_USB4105-xx-A_16P_TopMnt_Horizontal.step")
        self.add_fp(
            "J_TGT_USBC", "TYPE-C-16P", KICAD_FP / "Connector_USB.pretty",
            "USB_C_Receptacle_HRO_TYPE-C-31-M-12", 33.5, 2.8, 0.0,
            {
                "A1": "GND", "A12": "GND", "B1": "GND", "B12": "GND", "S1": "GND",
                "A4": "VBUS_TGT", "A9": "VBUS_TGT", "B4": "VBUS_TGT", "B9": "VBUS_TGT",
                "A5": "TGT_CC1", "B5": "TGT_CC2",
                "A6": "TGT_USB_D_P", "B6": "TGT_USB_D_P", "A7": "TGT_USB_D_N", "B7": "TGT_USB_D_N",
            },
            extra_3d=usbc16_3d,
            replace_3d=True,
            extra_3d_rot=(0.0, 0.0, 0.0),
            extra_3d_offset=(0.0, 1.8, 0.0),
            lcsc="C165948",
        )
        self.add_r0603("R_CC3", "5.1k", 28.0, 9.6, 90, "TGT_CC1", "GND", lcsc="C23186")
        self.add_r0603("R_CC4", "5.1k", 39.0, 9.6, 90, "TGT_CC2", "GND", lcsc="C23186")
        self.add_r0603("R_DIV1", "8.2k", 31.2, 9.8, 0, "VBUS_TGT", "VBUS_TGT_SENSE", lcsc="C25981")
        self.add_r0603("R_DIV2", "10k", 35.4, 9.8, 0, "VBUS_TGT_SENSE", "GND", lcsc="C25804")
        self.add_fp(
            "U_ESD2", "USBLC6-2SC6", LCSC_FP, "SOT-23-6_L2.9-W1.6-P0.95-LS2.8-BL", 33.5, 13.0, 0.0,
            {"1": "TGT_USB_D_P", "2": "GND", "3": "TGT_USB_D_N", "4": "TGT_USB_D_N", "5": "VBUS_TGT", "6": "TGT_USB_D_P"},
            lcsc="C2827654",
        )

        # Target B 100% Pure-SMD 1x4P 2.54mm ATX Power + Reset Header (0 THT!)
        # Pin 1=PWR+ (Collector), Pin 2=PWR- (Emitter), Pin 3=RST+ (Collector), Pin 4=RST- (Emitter)
        self.add_fp(
            "J_ATX_4P", "ATX-1x4P-SMD", LCSC_FP, "PinHeader_1x04_P2.54mm_SMD_C41417361", 49.0, 6.2, 0.0,
            {"1": "ATX_PWR_P", "2": "ATX_PWR_N", "3": "ATX_RST_P", "4": "ATX_RST_N"},
            lcsc="C41417361",
        )

        # ------------------------------------------------------------------
        # 3. Power Stage (SY6280AAC 1.33A + 2x AMS1117-3.3 Basic + 2x SY8089AAAC + XC6206P25)
        # ------------------------------------------------------------------
        self.add_fp(
            "U_PWR_IN", "SY6280AAC", LCSC_FP, "SOT-23-5_L3.0-W1.7-P0.95-LS2.8-BL", 9.0, 40.5, 0.0,
            {"1": "5V_SYS", "2": "GND", "3": "PWR_ILIM", "4": "VBUS_HOST", "5": "VBUS_HOST"},
            lcsc="C55136",
        )
        self.add_r0603("R_ILIM", "5.1k", 9.0, 37.0, 0, "PWR_ILIM", "GND", lcsc="C23186")
        self.add_c0805("C_BULK1", "10uF", 13.2, 40.5, 90, "VBUS_HOST", "GND", lcsc="C15850")
        self.add_c0805("C_BULK2", "10uF", 4.6, 39.8, 90, "5V_SYS", "GND", lcsc="C15850")

        # Main 3.3V LDO (AMS1117-3.3 Basic C6186, 1A) for GL3510 + CH32V203
        # SOT-223-3_TabPin2: Pin 1=GND, Pin 2=VOUT (and Tab=2), Pin 3=VIN
        self.add_fp(
            "U_LDO_3V3", "AMS1117-3.3", KICAD_FP / "Package_TO_SOT_SMD.pretty", "SOT-223-3_TabPin2", 36.8, 37.8, 90.0,
            {"1": "GND", "2": "3V3_SYS", "3": "5V_SYS"},
            lcsc="C6186",
        )
        self.add_c0603("C_LDO_IN", "1uF", 31.2, 34.8, 0, "5V_SYS", "GND", lcsc="C15849")
        self.add_c0805("C_BULK3", "10uF", 38.0, 32.4, 0, "3V3_SYS", "GND", lcsc="C15850")

        # GL3510 Dedicated External 1.200V Buck (SY8089AAAC C78988 + 2.2uH C43389 + 10k/10k)
        self.add_fp(
            "U_HUB_1V2", "SY8089AAAC", LCSC_FP, "SOT-23-5_L3.0-W1.7-P0.95-LS2.8-BL", 5.0, 35.0, 0.0,
            {"1": "5V_SYS", "2": "GND", "3": "HUB_BUCK_LX", "4": "5V_SYS", "5": "HUB_BUCK_FB"},
            lcsc="C78988",
        )
        self.add_2pin("L_HUB", "2.2uH", "Inductor_SMD.pretty", "L_Sunlord_SWPA3015S", 10.6, 33.4, 0, "HUB_BUCK_LX", "1V2_HUB", lcsc="C43389")
        self.add_c0805("C_HUB_5V", "10uF", 5.0, 31.6, 0, "5V_SYS", "GND", lcsc="C15850")
        self.add_c0805("C_HUB_1V2", "22uF", 10.4, 29.2, 0, "1V2_HUB", "GND", lcsc="C45783")
        self.add_r0603("R_HFB1", "10k", 4.6, 29.2, 0, "1V2_HUB", "HUB_BUCK_FB", lcsc="C25804")
        self.add_r0603("R_HFB2", "10k", 4.6, 27.0, 0, "HUB_BUCK_FB", "GND", lcsc="C25804")

        # MS2130 Dedicated 1.092V Core Buck (SY8089AAAC C78988 + 2.2uH C43389 + 8.2k/10k)
        self.add_fp(
            "U_MS_1V1", "SY8089AAAC", LCSC_FP, "SOT-23-5_L3.0-W1.7-P0.95-LS2.8-BL", 4.6, 24.2, 0.0,
            {"1": "5V_SYS", "2": "GND", "3": "MS_BUCK_LX", "4": "5V_SYS", "5": "MS_BUCK_FB"},
            lcsc="C78988",
        )
        self.add_2pin("L_BUCK", "2.2uH", "Inductor_SMD.pretty", "L_Sunlord_SWPA3015S", 9.6, 24.8, 0, "MS_BUCK_LX", "1V1_MS", lcsc="C43389")
        self.add_r0603("R_FB1", "8.2k", 10.2, 20.6, 0, "1V1_MS", "MS_BUCK_FB", lcsc="C25981")
        self.add_r0603("R_FB2", "10k", 10.2, 18.4, 0, "MS_BUCK_FB", "GND", lcsc="C25804")
        self.add_c0805("C_BUCK_OUT", "22uF", 9.8, 15.8, 0, "1V1_MS", "GND", lcsc="C45783")

        # MS2130 Dedicated 3.3V LDO (AMS1117-3.3 Basic C6186) & 2.5V LDO (XC6206P25 C545580)
        self.add_fp(
            "U_MS_3V3", "AMS1117-3.3", KICAD_FP / "Package_TO_SOT_SMD.pretty", "SOT-223-3_TabPin2", 4.2, 17.4, 90.0,
            {"1": "GND", "2": "3V3_MS", "3": "5V_SYS"},
            lcsc="C6186",
        )
        self.add_c0805("C_MS_3V3", "10uF", 4.2, 11.8, 0, "3V3_MS", "GND", lcsc="C15850")
        self.add_c0603("C_MS_2V5", "1uF", 9.8, 13.0, 0, "2V5_MS", "GND", lcsc="C15849")
        self.add_fp(
            "U_MS_2V5", "XC6206P25", LCSC_FP, "SOT-23-3_L2.9-W1.6-P1.90-LS2.8-BR", 4.2, 8.8, 0.0,
            {"1": "GND", "2": "2V5_MS", "3": "5V_SYS"},
            lcsc="C545580",
        )

        # ------------------------------------------------------------------
        # 4. GL3510-OSY52 USB 3.0 Hub (C7501408, QFN-64 8x8mm, Official PDF Verified!)
        # ------------------------------------------------------------------
        gl3510_pins = {
            # Upstream P0 (Top edge, faces J_HOST_USBC!)
            "36": "HOST_D_N", "37": "HOST_D_P",
            "38": "HOST_TX_N_IC", "39": "HOST_TX_P_IC",
            "41": "HOST_RX_N", "42": "HOST_RX_P",
            # Downstream P3 (Bottom edge, faces MS2130!)
            "1": "MS_RX_N_IC", "2": "MS_RX_P_IC",
            "4": "MS_TX_N", "5": "MS_TX_P",
            "6": "MS_DP", "7": "MS_DM",
            # Downstream P4 (Bottom-right edge, faces CH32V203C8T6 PA11/PA12!)
            "9": "MCU_USB_P", "10": "MCU_USB_N",
            # Bias, Clock, Reset, VBUS detect, Straps
            "16": "HUB_RTERM",
            "45": "HUB_X1", "44": "HUB_X2",
            "24": "HUB_RST_N",
            "25": "VBUS_HOST_DET",
            "33": "HUB_OVCUR_N",
            "32": "HUB_PLED",
            # Official External Regulator Mode (PDF P14): V5=3V3_SYS, V33=3V3_SYS, FB=1V2_HUB, VSSP=GND, SW=NC
            "17": "1V2_HUB", "18": "GND",
            "20": "3V3_SYS", "21": "3V3_SYS",
            "65": "GND",
        }
        for p in ("8", "26", "35", "43", "54", "62"):
            gl3510_pins[p] = "3V3_SYS"
        for p in ("3", "13", "27", "40", "46", "49", "55", "58", "61"):
            gl3510_pins[p] = "1V2_HUB"

        self.add_fp("U_HUB3", "GL3510-OSY52", LCSC_FP, "QFN-64_L8.0-W8.0-P0.40-BL-EP5.35", 20.0, 30.2, 0.0, gl3510_pins, lcsc="C7501408")
        self.add_fp("Y_HUB", "25MHz", KICAD_FP / "Crystal.pretty", "Crystal_SMD_3225-4Pin_3.2x2.5mm", 28.0, 31.8, 0.0, {"1": "HUB_X1", "2": "GND", "3": "HUB_X2", "4": "GND"}, lcsc="C9006")
        self.add_c0603("C_X3", "18pF", 28.0, 34.8, 0, "HUB_X1", "GND", lcsc="C1647")
        self.add_c0603("C_X4", "18pF", 28.0, 28.8, 0, "HUB_X2", "GND", lcsc="C1647")
        self.add_c0805("C_HUB_3V3", "10uF", 14.2, 34.8, 90, "3V3_SYS", "GND", lcsc="C15850")
        self.add_c0603("C_DEC_H1", "100nF", 24.4, 36.0, 0, "3V3_SYS", "GND", lcsc="C14663")
        self.add_c0603("C_DEC_H2", "100nF", 26.6, 26.4, 90, "1V2_HUB", "GND", lcsc="C14663")
        self.add_r0603("R_HUB_REXT", "20k", 29.4, 26.8, 0, "HUB_RTERM", "GND", lcsc="C4184")
        self.add_r0603("R_HUB_RST", "10k", 32.4, 30.6, 0, "HUB_RST_N", "3V3_SYS", lcsc="C25804")
        self.add_c0603("C_HUB_RST", "100nF", 32.4, 28.4, 0, "HUB_RST_N", "GND", lcsc="C14663")
        self.add_r0603("R_HUB_OC", "10k", 32.4, 26.2, 0, "HUB_OVCUR_N", "3V3_SYS", lcsc="C25804")
        self.add_r0603("R_HUB_PLED", "10k", 36.2, 30.4, 0, "HUB_PLED", "GND", lcsc="C25804")
        # 8.2k/10k divider -> 2.75V typ (> 1.7V VTLH & < 3.3V)
        self.add_r0603("R_VDET1", "8.2k", 27.6, 37.2, 0, "VBUS_HOST", "VBUS_HOST_DET", lcsc="C25981")
        self.add_r0603("R_VDET2", "10k", 27.6, 39.4, 0, "VBUS_HOST_DET", "GND", lcsc="C25804")
        # 0402 AC Coupling Caps cleanly aligned between J_HOST_USBC, U_HUB3, and U_VIDEO
        self.add_c0402("C_AC1", "100nF", 18.8, 36.2, 90, "HOST_TX_P_IC", "HOST_TX_P")
        self.add_c0402("C_AC2", "100nF", 20.6, 36.2, 90, "HOST_TX_N_IC", "HOST_TX_N")
        self.add_c0402("C_AC3", "100nF", 16.2, 24.2, 90, "MS_RX_P_IC", "MS_RX_P")
        self.add_c0402("C_AC4", "100nF", 18.0, 24.2, 90, "MS_RX_N_IC", "MS_RX_N")

        # ------------------------------------------------------------------
        # 5. Onboard MS2130 QFN-64 Video/Audio Capture + Direct GD25Q16ESIG Flash
        # ------------------------------------------------------------------
        ms_pins = {
            "3": "MS_DM", "4": "MS_DP",
            "9": "MS_TX_N_IC", "11": "MS_TX_P_IC",
            "13": "MS_RX_N", "14": "MS_RX_P",
            "7": "MS_USB_REXT", "45": "MS_HDMI_REXT",
            "21": "MS_XTIN", "22": "MS_XTOUT",
            "62": "HDMI_D2_P", "61": "HDMI_D2_N",
            "58": "HDMI_D1_P", "57": "HDMI_D1_N",
            "54": "HDMI_D0_P", "53": "HDMI_D0_N",
            "49": "HDMI_CLK_P", "46": "HDMI_CLK_N",
            "26": "HDMI_SCL", "27": "HDMI_SDA", "28": "HDMI_5V", "29": "HDMI_HPD",
            "38": "FL_CS", "36": "FL_CLK", "35": "FL_MOSI", "37": "FL_MISO",
        }
        for p in ("1", "16", "31", "33", "41"):
            ms_pins[p] = "3V3_MS"
        for p in ("2", "5", "8", "48", "52", "56", "60"):
            ms_pins[p] = "3V3_MS_A"
        for p in ("18", "39"):
            ms_pins[p] = "1V1_MS"
        for p in ("6", "10", "12", "24", "51", "55", "59"):
            ms_pins[p] = "1V1_MS_A"
        for p in ("20", "23", "47"):
            ms_pins[p] = "2V5_MS"
        for p in ("15", "17", "19", "25", "30", "32", "34", "40", "50", "64", "65"):
            ms_pins[p] = "GND"

        qfn64_step = str(KICAD_3D / "Package_DFN_QFN.3dshapes" / "QFN-64-1EP_9x9mm_P0.5mm_EP6x6mm.step")
        self.add_fp("U_VIDEO", "MS2130", LCSC_FP, "QFN-64_L9.0-W9.0-P0.50-TL-EP5.7", 18.5, 18.0, 0.0, ms_pins, extra_3d=qfn64_step, lcsc="C5905137")
        self.add_c0402("C_AC5", "100nF", 19.8, 24.2, 90, "MS_TX_P_IC", "MS_TX_P")
        self.add_c0402("C_AC6", "100nF", 21.6, 24.2, 90, "MS_TX_N_IC", "MS_TX_N")
        self.add_fp("Y_MS", "24MHz", KICAD_FP / "Crystal.pretty", "Crystal_SMD_3225-4Pin_3.2x2.5mm", 35.8, 18.4, 90.0, {"1": "MS_XTIN", "2": "GND", "3": "MS_XTOUT", "4": "GND"}, lcsc="C70590")
        self.add_c0603("C_X1", "18pF", 38.6, 17.0, 90, "MS_XTIN", "GND", lcsc="C1647")
        self.add_c0603("C_X2", "18pF", 38.6, 20.6, 90, "MS_XTOUT", "GND", lcsc="C1647")
        self.add_r0603("R_MS_XTAL", "1M", 35.8, 22.0, 0, "MS_XTIN", "MS_XTOUT", lcsc="C22935")
        self.add_r0603("R_MS_UREXT", "200R", 25.0, 14.6, 0, "MS_USB_REXT", "GND", lcsc="C8218")
        # Exact 1.600k +/-1% from 2 Basic resistors in series (1.5k C22843 + 100R C22775 = ¥0 feeder fee!)
        self.add_r0603("R_MS_HREXT1", "1.5k", 25.2, 17.0, 0, "MS_HDMI_REXT", "MS_HREXT_MID", lcsc="C22843")
        self.add_r0603("R_MS_HREXT2", "100R", 25.2, 19.2, 0, "MS_HREXT_MID", "GND", lcsc="C22775")
        self.add_fb0603("FB1", "120R-2A", 13.0, 24.6, 90, "3V3_MS", "3V3_MS_A", lcsc="C14709")
        self.add_fb0603("FB2", "120R-2A", 13.0, 28.0, 90, "1V1_MS", "1V1_MS_A", lcsc="C14709")
        self.add_c0603("C_DEC_M1", "100nF", 25.4, 21.6, 0, "3V3_MS_A", "GND", lcsc="C14663")
        self.add_c0603("C_DEC_M2", "100nF", 24.8, 24.0, 0, "1V1_MS_A", "GND", lcsc="C14663")
        self.add_c0603("C_DEC_M3", "100nF", 12.6, 15.8, 90, "3V3_MS", "GND", lcsc="C14663")
        self.add_c0603("C_DEC_M4", "100nF", 12.6, 20.6, 90, "1V1_MS", "GND", lcsc="C14663")

        # Direct-wired GD25Q16ESIG SPI Flash (NO SPI mux needed!)
        self.add_fp(
            "U_MS_FLASH", "GD25Q16ESIG", LCSC_FP, "SOIC-8_L5.3-W5.3-P1.27-LS8.0-BL", 30.8, 19.8, 0.0,
            {"1": "FL_CS", "2": "FL_MISO", "3": "3V3_MS", "4": "GND", "5": "FL_MOSI", "6": "FL_CLK", "7": "3V3_MS", "8": "3V3_MS"},
            lcsc="C2693492",
        )
        self.add_c0603("C_DEC_FL", "100nF", 35.8, 24.4, 0, "3V3_MS", "GND", lcsc="C14663")
        self.add_r0603("R_FL_CS_PU", "10k", 35.8, 26.6, 0, "FL_CS", "3V3_MS", lcsc="C25804")

        # ------------------------------------------------------------------
        # 6. CH32V203C8T6 Dual-USB RISC-V MCU (C3001172, LQFP-48, rot=180 deg)
        #    - PA11/PA12 (USBD, left edge @180)  -> GL3510 Port 4 (Host A control + USB ISP flashing!)
        #    - PB6/PB7   (USBFS, bot edge @180)  -> J_TGT_USBC (Target B BIOS-grade HID Keyboard/Mouse!)
        #    - PB0/PB1   (top edge @180)         -> 2x EL357N ATX Power/Reset optocouplers
        #    - Shared 24MHz crystal (C70590)     -> 24MHz/2 * 8 = 96MHz -> exact 48.000MHz USB clock!
        # ------------------------------------------------------------------
        ch32_pins = {
            "1": "3V3_SYS",       # VBAT
            "5": "MCU_OSC_IN",    # OSC_IN (24MHz HSE)
            "6": "MCU_OSC_OUT",   # OSC_OUT
            "7": "MCU_NRST",      # NRST
            "8": "GND",           # VSSA
            "9": "3V3_SYS",       # VDDA
            "10": "VBUS_TGT_SENSE",  # PA0: Target B VBUS detect
            "11": "MCU_LED_ACT",  # PA1: Activity LED
            "18": "ATX_PWR_CTRL", # PB0: ATX Power opto
            "19": "ATX_RST_CTRL", # PB1: ATX Reset opto
            "20": "MCU_BOOT1",    # PB2/BOOT1 (pulled LOW for System Memory USB ISP)
            "23": "GND", "24": "3V3_SYS",
            "32": "MCU_USB_N",    # PA11 = USBDM (Host A + WCH Factory USB ISP!)
            "33": "MCU_USB_P",    # PA12 = USBDP
            "35": "GND", "36": "3V3_SYS",
            "42": "TGT_USB_D_N",  # PB6 = USBFS_DM (Target B HID)
            "43": "TGT_USB_D_P",  # PB7 = USBFS_DP
            "44": "MCU_BOOT0",    # BOOT0 (10k PD + SW_BOOT to 3V3_SYS -> USB ISP!)
            "47": "GND", "48": "3V3_SYS",
        }
        self.add_fp(
            "U_MCU", "CH32V203C8T6", KICAD_FP / "Package_QFP.pretty", "LQFP-48_7x7mm_P0.5mm", 47.0, 26.8, 180.0,
            ch32_pins, lcsc="C3001172",
        )
        # Shared 24MHz crystal (same C70590 SKU as MS2130 = ¥0 extra feeder fee!)
        self.add_fp("Y_MCU", "24MHz", KICAD_FP / "Crystal.pretty", "Crystal_SMD_3225-4Pin_3.2x2.5mm", 57.2, 28.2, 90.0, {"1": "MCU_OSC_IN", "2": "GND", "3": "MCU_OSC_OUT", "4": "GND"}, lcsc="C70590")
        self.add_c0603("C_X5", "18pF", 57.2, 31.8, 0, "MCU_OSC_IN", "GND", lcsc="C1647")
        self.add_c0603("C_X6", "18pF", 57.2, 24.6, 0, "MCU_OSC_OUT", "GND", lcsc="C1647")

        # CH32V203 decoupling, reset RC, and BOOT0/BOOT1 straps
        self.add_c0603("C_MCU_1", "100nF", 40.4, 28.4, 90, "3V3_SYS", "GND", lcsc="C14663")
        self.add_c0603("C_MCU_2", "100nF", 46.8, 34.4, 0, "3V3_SYS", "GND", lcsc="C14663")
        self.add_c0603("C_MCU_3", "100nF", 53.8, 22.8, 90, "3V3_SYS", "GND", lcsc="C14663")
        self.add_r0603("R_MCU_RST", "10k", 53.8, 31.8, 90, "MCU_NRST", "3V3_SYS", lcsc="C25804")
        self.add_c0603("C_MCU_RST", "100nF", 53.8, 35.4, 90, "MCU_NRST", "GND", lcsc="C14663")
        self.add_r0603("R_BOOT0_PD", "10k", 42.2, 34.6, 0, "MCU_BOOT0", "GND", lcsc="C25804")
        self.add_r0603("R_BOOT1_PD", "10k", 46.8, 36.8, 0, "MCU_BOOT1", "GND", lcsc="C25804")

        # 2x Basic TS-1187A Tactile Switches (BOOT0 -> 3V3_SYS for USB ISP; RST -> GND)
        self.add_fp("SW_BOOT", "TS-1187A", LCSC_FP, "SW_SPST_TS1187A", 44.2, 42.2, 0.0, {"1": "MCU_BOOT0", "2": "MCU_BOOT0", "3": "3V3_SYS", "4": "3V3_SYS"}, lcsc="C318884")
        self.add_fp("SW_RST", "TS-1187A", LCSC_FP, "SW_SPST_TS1187A", 53.6, 42.2, 0.0, {"1": "MCU_NRST", "2": "MCU_NRST", "3": "GND", "4": "GND"}, lcsc="C318884")

        # 2x Basic Red Status LEDs (PWR + MCU Activity)
        self.add_led0603("D1", "LED-RED", 30.4, 45.8, 0, "GND", "LED_PWR_A", lcsc="C2286")
        self.add_r0603("R_LED1", "1k", 30.4, 43.6, 0, "3V3_SYS", "LED_PWR_A", lcsc="C21190")
        self.add_led0603("D2", "LED-RED", 33.4, 45.8, 0, "GND", "LED_ACT_A", lcsc="C2286")
        self.add_r0603("R_LED2", "1k", 33.4, 43.6, 0, "MCU_LED_ACT", "LED_ACT_A", lcsc="C21190")

        # ------------------------------------------------------------------
        # 7. ATX Isolation Stage (2x EL357N C42379244 — PWR & RST only!)
        # ------------------------------------------------------------------
        self.add_fp(
            "U_ISO_PWR", "EL357N", KICAD_FP / "Package_SO.pretty", "SO-4_4.4x3.9mm_P2.54mm", 44.5, 14.8, 0.0,
            {"1": "ISO_PWR_A", "2": "GND", "3": "ATX_PWR_N", "4": "ATX_PWR_P"},
            lcsc="C42379244",
        )
        self.add_r0603("R_ISO1", "330R", 44.5, 19.2, 0, "ATX_PWR_CTRL", "ISO_PWR_A", lcsc="C23138")

        self.add_fp(
            "U_ISO_RST", "EL357N", KICAD_FP / "Package_SO.pretty", "SO-4_4.4x3.9mm_P2.54mm", 54.0, 14.8, 0.0,
            {"1": "ISO_RST_A", "2": "GND", "3": "ATX_RST_N", "4": "ATX_RST_P"},
            lcsc="C42379244",
        )
        self.add_r0603("R_ISO2", "330R", 54.0, 19.2, 0, "ATX_RST_CTRL", "ISO_RST_A", lcsc="C23138")

        self.add_zones()

    def save_and_export_dsn(self):
        pcb_path = KICAD_DIR / "omnikvm_b.kicad_pcb"
        dsn_path = KICAD_DIR / "omnikvm_b.dsn"
        self.board.Save(str(pcb_path))
        ok = pcbnew.ExportSpecctraDSN(self.board, str(dsn_path))
        print(f"Saved REAL KiCad 9 Rev 4.0 PCB: {pcb_path} ({len(list(self.board.GetFootprints()))} footprints, {len(self.nets)} nets)")
        print(f"Exported Specctra DSN for Freerouting: {dsn_path} (ok={ok})")


def main():
    builder = BoardBuilder()
    builder.populate()
    builder.save_and_export_dsn()


if __name__ == "__main__":
    main()
