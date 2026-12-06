"""
OmniKVM-One Rev 4.0 Pocket — Ultra-Slim 3D Enclosure Generator (build123d / OpenCASCADE)

Precision-matched 1:1 to the real production 64.0 x 48.0 x 1.6 mm Rev 4.0 Pocket PCB:
  - Compact outer envelope: 70.0 x 54.0 x 15.2 mm (~14 cm^3 total -> ~¥10-¥18 on JLCPCB 3DP!)
  - Only 2 parts (Bottom + Top Lid, zero separate button parts = minimum 3DP cost!)
  - Bottom cutouts: Host A USB-C (X=20.0), Target B HDMI-A (X=14.5), Target B USB-C (X=33.5)
  - Top lid cutouts:
      * Recessed 1x4P vertical Dupont pocket window over J_ATX_4P (X=49.0, Y=6.2; gold pins protected inside!)
      * Pinhole access over SW_BOOT (44.2, 42.2) & SW_RST (53.6, 42.2) for USB ISP flashing (no accidental press!)
      * Light windows over D1 (30.4, 45.8) & D2 (33.4, 45.8)
      * Passive cooling slots over MS2130 & GL3510
  - Zero brass inserts: 4x M2.5x12mm screws sandwich Bottom + PCB + Top Lid directly!
"""

from pathlib import Path
from build123d import (
    Align,
    Box,
    BuildPart,
    BuildSketch,
    Cylinder,
    Locations,
    Mode,
    Plane,
    RectangleRounded,
    SlotOverall,
    extrude,
    fillet,
    export_step,
    export_stl,
)

# Master Dimensions (mm) — Synchronized 1:1 with Rev 4.0 omnikvm_b.kicad_pcb!
PCB_L = 64.0
PCB_W = 48.0
PCB_T = 1.6

WALL = 2.2
FLOOR_T = 1.8
ROOF_T = 1.8

OUTER_L = 70.0                    # 64.0 + 2*(2.2 wall + 0.8 radial clearance)
OUTER_W = 54.0                    # 48.0 + 2*(2.2 wall + 0.8 radial clearance)
INNER_L = OUTER_L - 2 * WALL      # 65.6 mm
INNER_W = OUTER_W - 2 * WALL      # 49.6 mm

STANDOFF_H = 2.0                  # Bottom clearance under 0-component bottom side
PCB_Z_BOT = FLOOR_T + STANDOFF_H  # 3.8 mm
PCB_Z_TOP = PCB_Z_BOT + PCB_T     # 5.4 mm

SPLIT_Z = 11.4                    # Bottom shell rim Z
TOTAL_H = 15.2                    # Ultra-slim 15.2mm height (protects 9.2mm J_ATX_4P pins inside!)
LID_H = TOTAL_H - SPLIT_Z         # 3.8 mm
CORNER_R = 3.6

# 4-Corner M2.5 Mounting Holes (exact Rev 4.0 KiCad coordinates!)
PCB_HOLES = [
    (3.2, 3.2),
    (60.8, 3.2),
    (60.8, 44.8),
    (3.2, 44.8),
]
CASE_SCREWS = [(px - PCB_L / 2.0, py - PCB_W / 2.0) for px, py in PCB_HOLES]


def pcb_x(px: float) -> float:
    return px - PCB_L / 2.0


def pcb_y(py: float) -> float:
    return py - PCB_W / 2.0


def build_bottom_shell():
    with BuildPart() as bottom:
        with BuildSketch(Plane.XY):
            RectangleRounded(OUTER_L, OUTER_W, CORNER_R)
        extrude(amount=SPLIT_Z)

        bottom_edges = bottom.edges().filter_by(lambda e: abs(e.center().Z) < 0.05)
        fillet(bottom_edges, radius=1.0)

        # Hollow inner cavity
        with BuildSketch(Plane.XY.offset(FLOOR_T)):
            RectangleRounded(INNER_L, INNER_W, max(1.4, CORNER_R - WALL + 0.4))
        extrude(amount=SPLIT_Z - FLOOR_T + 0.5, mode=Mode.SUBTRACT)

        # Perimeter mating step lip (1.0mm tall, 1.1mm wide)
        with BuildSketch(Plane.XY.offset(SPLIT_Z)):
            RectangleRounded(INNER_L + 1.8, INNER_W + 1.8, max(1.4, CORNER_R - 1.3))
            RectangleRounded(INNER_L, INNER_W, max(1.4, CORNER_R - WALL + 0.4), mode=Mode.SUBTRACT)
        extrude(amount=1.0)

        # 4 Corner Sandwich Standoffs + Bottom Countersinks (M2.5x12mm)
        with Locations([(x, y, FLOOR_T) for x, y in CASE_SCREWS]):
            Cylinder(radius=2.7, height=STANDOFF_H, align=(Align.CENTER, Align.CENTER, Align.MIN))
        with Locations([(x, y, 0.0) for x, y in CASE_SCREWS]):
            Cylinder(radius=1.42, height=PCB_Z_BOT + 1.0, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)
            Cylinder(radius=2.6, height=1.2, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # Target B Front Wall Cutouts (-Y wall) — Synced 1:1 with Rev 4.0 PCB!
        y_tgt = -OUTER_W / 2.0
        # 1) Onboard HDMI-A 19P (X = 14.5 mm, Z=[5.4..11.4] -> cutout [4.6..12.2])
        with Locations([(pcb_x(14.5), y_tgt, PCB_Z_TOP + 3.0)]):
            Box(16.8, WALL * 3.2, 7.6, mode=Mode.SUBTRACT)
        # 2) Target B USB-C 16P (X = 33.5 mm, Z=[5.4..8.6] -> cutout [4.4..9.6])
        with Locations([(pcb_x(33.5), y_tgt, PCB_Z_TOP + 1.6)]):
            Box(11.0, WALL * 3.2, 5.2, mode=Mode.SUBTRACT)

        # Host A Rear Wall Cutout (+Y wall)
        y_host = OUTER_W / 2.0
        # Host A USB 3.0 Type-C 24P (X = 20.0 mm, Z=[5.4..8.6] -> cutout [4.4..9.8])
        with Locations([(pcb_x(20.0), y_host, PCB_Z_TOP + 1.7)]):
            Box(11.4, WALL * 3.2, 5.4, mode=Mode.SUBTRACT)

    return bottom.part


def build_top_lid():
    with BuildPart() as top:
        with BuildSketch(Plane.XY.offset(SPLIT_Z)):
            RectangleRounded(OUTER_L, OUTER_W, CORNER_R)
        extrude(amount=LID_H)

        top_edges = top.edges().filter_by(lambda e: abs(e.center().Z - TOTAL_H) < 0.05)
        fillet(top_edges, radius=1.1)

        # Hollow inner cavity
        with BuildSketch(Plane.XY.offset(SPLIT_Z - 0.1)):
            RectangleRounded(INNER_L, INNER_W, max(1.4, CORNER_R - WALL + 0.4))
        extrude(amount=LID_H - ROOF_T + 0.1, mode=Mode.SUBTRACT)

        # Mating groove for bottom step lip (0.25mm clearance for resin/FDM)
        with BuildSketch(Plane.XY.offset(SPLIT_Z - 0.1)):
            RectangleRounded(INNER_L + 2.3, INNER_W + 2.3, max(1.4, CORNER_R - 1.2))
            RectangleRounded(INNER_L - 0.2, INNER_W - 0.2, max(1.4, CORNER_R - WALL + 0.4), mode=Mode.SUBTRACT)
        extrude(amount=1.35, mode=Mode.SUBTRACT)

        # 4 Corner Clamp Bosses reaching PCB_Z_TOP (self-tapping M2.5 Ø2.15mm pilot hole)
        boss_h = (TOTAL_H - ROOF_T) - PCB_Z_TOP
        with Locations([(x, y, PCB_Z_TOP) for x, y in CASE_SCREWS]):
            Cylinder(radius=2.6, height=boss_h, align=(Align.CENTER, Align.CENTER, Align.MIN))
        with Locations([(x, y, PCB_Z_TOP - 0.1) for x, y in CASE_SCREWS]):
            Cylinder(radius=1.08, height=boss_h - 1.0, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # Upper HDMI-A relief notch on -Y wall (clears top of HDMI plug!)
        y_tgt = -OUTER_W / 2.0
        with Locations([(pcb_x(14.5), y_tgt, PCB_Z_TOP + 3.0)]):
            Box(16.8, WALL * 3.2, 7.6, mode=Mode.SUBTRACT)

        # Top-Lid Feature Cutouts (all synced 1:1 with Rev 4.0 PCB!)
        # 1) J_ATX_4P vertical 1x4P 2.54mm Dupont header access window (X=49.0, Y=6.2 -> 12.6 x 4.8 mm)
        with Locations([(pcb_x(49.0), pcb_y(6.2), TOTAL_H - ROOF_T - 0.5)]):
            Box(12.6, 4.8, ROOF_T + 1.5, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 2) Recessed USB ISP Boot & Reset button access holes (SW_BOOT @ 44.2,42.2; SW_RST @ 53.6,42.2)
        for bx in (44.2, 53.6):
            with Locations([(pcb_x(bx), pcb_y(42.2), TOTAL_H - ROOF_T - 0.5)]):
                Cylinder(radius=2.3, height=ROOF_T + 1.5, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 3) Status LED light windows (D1 @ 30.4,45.8; D2 @ 33.4,45.8)
        for lx in (30.4, 33.4):
            with Locations([(pcb_x(lx), pcb_y(45.8), TOTAL_H - ROOF_T - 0.5)]):
                Cylinder(radius=1.1, height=ROOF_T + 1.5, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 4) Passive cooling vents directly over MS2130 & GL3510
        with BuildSketch(Plane.XY.offset(TOTAL_H - ROOF_T - 0.5)):
            for vy in (17.5, 22.0, 26.5, 31.0):
                with Locations([(pcb_x(21.0), pcb_y(vy))]):
                    SlotOverall(18.0, 2.0)
        extrude(amount=ROOF_T + 1.5, mode=Mode.SUBTRACT)

    return top.part


def build_reference_pcb():
    with BuildPart() as pcb:
        with BuildSketch(Plane.XY.offset(PCB_Z_BOT)):
            RectangleRounded(PCB_L, PCB_W, 1.5)
        extrude(amount=PCB_T)
        with Locations([(pcb_x(px), pcb_y(py), PCB_Z_BOT - 0.2) for px, py in PCB_HOLES]):
            Cylinder(radius=1.35, height=PCB_T + 0.4, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)
        # J_HOST_USBC
        with Locations([(pcb_x(20.0), pcb_y(43.0), PCB_Z_TOP)]):
            Box(9.2, 10.5, 3.2, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # J_HDMI_IN
        with Locations([(pcb_x(14.5), pcb_y(5.2), PCB_Z_TOP)]):
            Box(15.0, 11.5, 6.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # J_TGT_USBC
        with Locations([(pcb_x(33.5), pcb_y(2.8), PCB_Z_TOP)]):
            Box(9.0, 7.4, 3.2, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # J_ATX_4P vertical 1x4P SMD header
        with Locations([(pcb_x(49.0), pcb_y(6.2), PCB_Z_TOP)]):
            Box(10.2, 2.6, 9.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # U_VIDEO (MS2130) & U_HUB3 (GL3510) & U_MCU (CH32V203)
        with Locations([(pcb_x(18.5), pcb_y(18.0), PCB_Z_TOP)]):
            Box(9.0, 9.0, 1.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        with Locations([(pcb_x(20.0), pcb_y(30.2), PCB_Z_TOP)]):
            Box(8.0, 8.0, 1.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        with Locations([(pcb_x(47.0), pcb_y(26.8), PCB_Z_TOP)]):
            Box(7.0, 7.0, 1.4, align=(Align.CENTER, Align.CENTER, Align.MIN))
    return pcb.part


def main():
    out_dir = Path(__file__).resolve().parent / "output"
    out_dir.mkdir(parents=True, exist_ok=True)

    bottom = build_bottom_shell()
    export_stl(bottom, str(out_dir / "omnikvm_rev4_bottom.stl"), tolerance=0.02, angular_tolerance=0.1)
    export_step(bottom, str(out_dir / "omnikvm_rev4_bottom.step"))

    top = build_top_lid()
    export_stl(top, str(out_dir / "omnikvm_rev4_top.stl"), tolerance=0.02, angular_tolerance=0.1)
    export_step(top, str(out_dir / "omnikvm_rev4_top.step"))

    pcb_ref = build_reference_pcb()
    export_stl(pcb_ref, str(out_dir / "ref_pcb_rev4.stl"), tolerance=0.05, angular_tolerance=0.2)

    print(f"Rev 4.0 Pocket CAD exports written to: {out_dir}")


if __name__ == "__main__":
    main()
