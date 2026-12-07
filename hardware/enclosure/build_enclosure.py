"""
OmniKVM-One Rev 4.1 Pocket — Precision Snug-Fit 3D Enclosure Generator (build123d / OpenCASCADE)

Upgraded directly from real Rev 4.0 physical assembly feedback (9600 SLA matte-white resin):
  1. ZERO-WIGGLE PCB FIT:
     - Inner cavity tightened from 65.6x49.6mm (±0.8mm slop) to 64.4x48.4mm (±0.20mm snug!).
     - 4x SOLID Ø2.42mm locating pillars on the Top Hood pass STRAIGHT THROUGH all 4 Ø2.70mm
       PCB corner holes (H1..H4) and lock 1.0mm deep into matching Base Plate sockets, while
       Ø4.8mm upper collars clamp the PCB vertically — 100% immobile in X, Y, and Z!
  2. ULTRA-SLIM 12.2mm PROFILE (3.0mm thinner than Rev 4.0's 15.2mm!):
     - Hugs the 6.1mm HDMI shell with only 0.5mm roof clearance (TOTAL_H = 12.2mm).
     - Compact 1.4mm local protective collar ONLY around the J_ATX_4P 4-pin window protects
       the 9.2mm gold pins while keeping 96% of the case razor-thin and BOOT/RST easy to reach.
  3. ZERO-COLLISION CONNECTOR OPENINGS (Solves recessed USB-C & HDMI plug-boot blocking!):
     - Base-Plate (Z=0..1.8mm) + Single-Piece Unibody Top-Hood (Z=1.8..12.2mm) eliminates
       split-seam port misalignment.
     - Connector walls thinned to 1.6mm (+0.2mm gap = 1.8mm total) + 0.6mm exterior plug-boot
       recess (only 1.0mm local wall at plug shoulders!).
     - Oversized stadium/arch cutouts synced 1:1 to KiCad PCB & manufacturer PDF drawings:
         * Host A USB 3.0 Type-C (X=20.0, flush Amphenol): 15.0x8.1mm arch + 16.6x9.0mm recess
         * Target B USB-C (X=33.5): 14.6x8.1mm arch + 16.0x9.0mm recess
         * Target B HDMI-A (X=14.5): 17.2x9.0mm arch + 18.6x9.6mm recess
  4. STANDARD NVMe M.2 SCREW MOUNTING (No rare M2.5x12 screws or brass inserts needed!):
     - 4x bottom-entry flush counterbored holes (Ø5.2x0.9mm head recess + Ø2.2mm shank through
       0.9mm base flange) threading DIRECTLY into Ø1.75mm self-tapping resin pilot holes
       (6.4mm deep!) inside the Top Hood's solid side walls.
     - Works directly with standard NVMe M.2 screws (M2x3mm, M2x4mm, M2x5mm — even the shortest
       3mm NVMe screw gets 2.1mm = >5 full turns of bite!).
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
    Rectangle,
    RectangleRounded,
    SlotOverall,
    chamfer,
    extrude,
    fillet,
    export_step,
    export_stl,
)

# ================= MASTER DIMENSIONS (mm) — 1:1 WITH REV 4.0 KICAD PCB =================
PCB_L = 64.0
PCB_W = 48.0
PCB_T = 1.6

PCB_CLEAR = 0.20                      # Snug ±0.20mm radial fit (was ±0.80mm!)
INNER_L = PCB_L + 2 * PCB_CLEAR       # 64.4 mm
INNER_W = PCB_W + 2 * PCB_CLEAR       # 48.4 mm

WALL_Y = 1.60                         # Thin connector walls (-Y / +Y) so plugs seat effortlessly
WALL_X = 5.60                         # Integrated left/right structural walls housing NVMe M2 bosses

OUTER_L = INNER_L + 2 * WALL_X        # 75.6 mm
OUTER_W = INNER_W + 2 * WALL_Y        # 51.6 mm (2.4mm narrower than old 54.0mm!)
CORNER_R = 3.2

# Ultra-slim Z Stack (12.2mm total vs old 15.2mm -> 3.0mm thinner!)
FLOOR_T = 1.40                        # Solid base floor under PCB cavity
SPLIT_Z = 1.80                        # Base-plate to Top-hood mating plane
STANDOFF_H = 1.20                     # 1.2mm under-PCB clearance (0 components on bottom side)
PCB_Z_BOT = FLOOR_T + STANDOFF_H      # 2.60 mm
PCB_Z_TOP = PCB_Z_BOT + PCB_T         # 4.20 mm
INNER_ROOF_Z = PCB_Z_TOP + 6.60       # 10.80 mm (clears 6.1mm HDMI shell by 0.5mm!)
ROOF_T = 1.40                         # Rigid top roof
TOTAL_H = INNER_ROOF_Z + ROOF_T       # 12.20 mm!

# Local protective rim around J_ATX_4P pins (pins reach PCB_Z_TOP + 9.2 = 13.4mm)
ATX_COLLAR_H = 1.40                   # Top of collar = 13.60 mm (protects 13.4mm pin tips!)

# 4-Corner PCB Mounting Holes (exact Rev 4.0 KiCad coordinates, real PCB drill = Ø2.70mm)
PCB_HOLES = [
    (3.2, 3.2),                       # H1 (near HDMI)
    (60.8, 3.2),                      # H2 (near ATX)
    (60.8, 44.8),                     # H3 (near SW_RST)
    (3.2, 44.8),                      # H4 (near Host USB-C)
]
PCB_HOLE_XY = [(px - PCB_L / 2.0, py - PCB_W / 2.0) for px, py in PCB_HOLES]

# 4x Standard NVMe M.2 Screw Locations (M2x3mm / M2x4mm / M2x5mm, flush bottom counterbore!)
# Centered at X = ±34.2mm -> inner wall to PCB cavity (32.2mm) = 1.125mm around Ø1.75mm pilot,
# outer rim around Ø5.2mm counterbore = 1.00mm (37.8 - 36.8)!
NVME_SCREWS = [
    (-34.2, -13.0),
    ( 34.2, -13.0),
    ( 34.2,  13.0),
    (-34.2,  13.0),
]


def pcb_x(px: float) -> float:
    return px - PCB_L / 2.0


def pcb_y(py: float) -> float:
    return py - PCB_W / 2.0


def subtract_arch_cutout(cx: float, y_wall: float, width: float, z_bot: float, z_top: float, depth: float, r_top: float):
    """Subtract a clean inverted-U arch opening on a ±Y wall (rounded top corners, flat bottom on z_bot)."""
    h = z_top - z_bot
    cz = (z_bot + z_top) * 0.5
    # Plane.XZ normal is -Y; local X = world X, local Y = world Z
    with BuildSketch(Plane.XZ.offset(-y_wall)):
        with Locations([(cx, cz)]):
            Rectangle(width, h)
    # Build as rounded rect shifted slightly down so bottom stays square on z_bot
    with BuildPart() as cutter:
        with BuildSketch(Plane.XZ):
            with Locations([(cx, cz - r_top * 0.5)]):
                RectangleRounded(width, h + r_top, min(r_top, width * 0.45, h * 0.45))
        extrude(amount=depth, both=True)
        # Trim below z_bot so it never cuts into base floor
        with BuildSketch(Plane.XZ):
            with Locations([(cx, z_bot - r_top)]):
                Rectangle(width + 2.0, r_top * 2.0)
        extrude(amount=depth + 1.0, both=True, mode=Mode.SUBTRACT)
    return cutter.part.moved(Locations([(0, y_wall, 0)]).locations[0])


def build_bottom_base():
    """Sleek 1.8mm base plate with 4 PCB support sockets, alignment rail & 4 flush NVMe M2 screw counterbores."""
    with BuildPart() as base:
        # Solid outer base plate (Z = 0.0 .. SPLIT_Z = 1.80mm)
        with BuildSketch(Plane.XY):
            RectangleRounded(OUTER_L, OUTER_W, CORNER_R)
        extrude(amount=SPLIT_Z)

        # Gentle bottom edge fillet for comfortable pocket feel
        bot_edges = base.edges().filter_by(lambda e: abs(e.center().Z) < 0.05)
        fillet(bot_edges, radius=0.65)

        # Slight recessed inner PCB floor bay (Z = FLOOR_T 1.40 .. 1.80mm) for clean perimeter step
        # Use tight 0.30mm inner corner radius so the real 90-degree square PCB drops in with ZERO corner interference!
        with BuildSketch(Plane.XY.offset(FLOOR_T)):
            RectangleRounded(INNER_L, INNER_W, 0.30)
        extrude(amount=SPLIT_Z - FLOOR_T + 0.1, mode=Mode.SUBTRACT)

        # Left & Right inner alignment curb lips (Z = 1.80 .. 2.50mm) that index the Top Hood with zero twist
        # Placed cleanly outside the 64.4mm PCB bay and between the NVMe screw holes
        for sx in (-1.0, 1.0):
            with Locations([(sx * (INNER_L / 2.0 + 0.70), 0.0, SPLIT_Z)]):
                Box(0.95, 16.0, 0.70, align=(Align.CENTER, Align.CENTER, Align.MIN))

        # 4-Corner PCB Support Standoffs (Z = FLOOR_T 1.40 .. PCB_Z_BOT 2.60mm, OD = Ø5.0mm)
        # with centered Ø2.65mm blind sockets catching the Top Hood's solid Ø2.42mm through-PCB pins!
        with Locations([(x, y, FLOOR_T) for x, y in PCB_HOLE_XY]):
            Cylinder(radius=2.50, height=STANDOFF_H, align=(Align.CENTER, Align.CENTER, Align.MIN))
        with Locations([(x, y, FLOOR_T + 0.15) for x, y in PCB_HOLE_XY]):
            # Blind socket from Z=1.55 up through Z=2.60 (depth 1.05mm, leaves 1.55mm solid bottom floor!)
            Cylinder(radius=1.325, height=STANDOFF_H + 0.2, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 4x Standard NVMe M.2 Screw Holes (M2x3 / M2x4 / M2x5) from bottom:
        #   - Ø5.20mm flush head counterbore: Z = 0.00 .. 0.90 mm (clears Ø4.5-4.9mm NVMe pan heads!)
        #   - Ø2.20mm shank clearance hole:   Z = 0.90 .. 1.80 mm (0.90mm solid clamping web!)
        with Locations([(x, y, 0.0) for x, y in NVME_SCREWS]):
            Cylinder(radius=2.60, height=0.90, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)
            Cylinder(radius=1.10, height=SPLIT_Z + 0.2, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

    return base.part


def build_top_hood():
    """Single-piece unibody top hood (Z=1.8..12.2mm) with 4 solid through-PCB locating pins, NVMe M2 self-tapping holes & oversized port cutouts."""
    with BuildPart() as hood:
        # Main outer unibody shell (Z = SPLIT_Z 1.80 .. TOTAL_H 12.20mm)
        with BuildSketch(Plane.XY.offset(SPLIT_Z)):
            RectangleRounded(OUTER_L, OUTER_W, CORNER_R)
        extrude(amount=TOTAL_H - SPLIT_Z)

        # Smooth top outer edge fillet
        top_edges = hood.edges().filter_by(lambda e: abs(e.center().Z - TOTAL_H) < 0.05)
        fillet(top_edges, radius=1.0)

        # Local raised protective collar ONLY around J_ATX_4P window (X=49.0, Y=6.2 -> Z=12.2..13.6mm)
        # Protects the 9.2mm tall gold pins inside while keeping 96% of the enclosure razor-thin 12.2mm!
        with BuildSketch(Plane.XY.offset(TOTAL_H - 0.2)):
            with Locations([(pcb_x(49.0), pcb_y(6.2))]):
                RectangleRounded(15.6, 8.0, 1.8)
        extrude(amount=ATX_COLLAR_H + 0.2)

        # Hollow snug PCB cavity (64.4 x 48.4 mm, 0.30mm corner radius clears real 90-degree PCB corners!)
        with BuildSketch(Plane.XY.offset(SPLIT_Z - 0.1)):
            RectangleRounded(INNER_L, INNER_W, 0.30)
        extrude(amount=INNER_ROOF_Z - SPLIT_Z + 0.1, mode=Mode.SUBTRACT)

        # Mating relief pockets for Base Plate's left/right alignment curbs (0.20mm clearance)
        for sx in (-1.0, 1.0):
            with Locations([(sx * (INNER_L / 2.0 + 0.70), 0.0, SPLIT_Z - 0.05)]):
                Box(1.30, 16.5, 0.90, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 4-Corner SOLID Through-PCB Locating Pillars (H1..H4):
        #   - Upper clamp shoulder: Ø4.80mm from INNER_ROOF_Z (10.80mm) down to PCB_Z_TOP + 0.10mm (4.30mm)
        #     -> accommodates JLCPCB 1.6±0.1mm PCB thickness while keeping PCB snugly trapped with zero rattle!
        #   - Lower locating cylinder: SOLID Ø2.42mm from collar down to Z = 1.65mm
        #     -> passes STRAIGHT THROUGH the Ø2.70mm PCB hole & locks 0.95mm into Base Plate socket!
        collar_z = PCB_Z_TOP + 0.10               # 4.30mm (0.10mm DFM margin for PCB thickness tolerance)
        upper_h = INNER_ROOF_Z - collar_z + 0.2   # 6.70mm (embeds 0.2mm cleanly into roof)
        pin_z_bot = 1.65
        pin_h = collar_z - pin_z_bot + 0.2        # 2.85mm continuous solid pin
        with Locations([(x, y, collar_z) for x, y in PCB_HOLE_XY]):
            Cylinder(radius=2.40, height=upper_h, align=(Align.CENTER, Align.CENTER, Align.MIN))
        with Locations([(x, y, pin_z_bot) for x, y in PCB_HOLE_XY]):
            Cylinder(radius=1.21, height=pin_h, align=(Align.CENTER, Align.CENTER, Align.MIN))

        # Slight bottom tip chamfer on the 4 locating pins for effortless drop-in assembly
        pin_tip_edges = hood.edges().filter_by(lambda e: abs(e.center().Z - pin_z_bot) < 0.05)
        if pin_tip_edges:
            chamfer(pin_tip_edges, length=0.25)

        # 4x NVMe M.2 Self-Tapping Direct-Thread Pilot Holes inside the solid side walls (X = ±34.2, Y = ±13.0):
        #   - Pilot Ø1.75mm (R=0.875mm): ideal direct self-tapping bore for M2.0x0.4 NVMe screws in 9600 resin!
        #   - Depth 6.4mm (Z = 1.80 .. 8.20mm): fits M2x3mm, M2x4mm, M2x5mm, M2x6mm NVMe screws directly!
        with Locations([(x, y, SPLIT_Z - 0.05) for x, y in NVME_SCREWS]):
            Cylinder(radius=0.875, height=6.45, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)
            # Subtle 0.35mm lead-in countersink at Z=1.80 so M2 screw starts straight & clean
            Cylinder(radius=1.12, height=0.40, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # ================= PRECISION OVERSIZED CONNECTOR OPENINGS (ZERO BLOCKING!) =================
        y_tgt = -OUTER_W / 2.0
        y_host = OUTER_W / 2.0

        # 1) Host A USB 3.0 Type-C (J_HOST_USBC @ X=20.0, +Y wall, mouth center Z=5.84mm):
        #    Through-wall 15.0 x 8.1mm arch [Z=1.80..9.90] + 0.6mm outer plug-boot recess 16.6 x 9.0mm!
        hood.part -= subtract_arch_cutout(pcb_x(20.0), y_host, width=15.0, z_bot=SPLIT_Z - 0.1, z_top=9.90, depth=WALL_Y * 2.5, r_top=2.5)
        hood.part -= subtract_arch_cutout(pcb_x(20.0), y_host + 0.1, width=16.6, z_bot=SPLIT_Z - 0.1, z_top=10.50, depth=0.70, r_top=2.8)

        # 2) Target B USB-C (J_TGT_USBC @ X=33.5, -Y wall, mouth center Z=5.83mm):
        #    Through-wall 14.6 x 8.1mm arch [Z=1.80..9.90] + 0.6mm outer plug-boot recess 16.0 x 9.0mm!
        hood.part -= subtract_arch_cutout(pcb_x(33.5), y_tgt, width=14.6, z_bot=SPLIT_Z - 0.1, z_top=9.90, depth=WALL_Y * 2.5, r_top=2.5)
        hood.part -= subtract_arch_cutout(pcb_x(33.5), y_tgt - 0.1, width=16.0, z_bot=SPLIT_Z - 0.1, z_top=10.50, depth=0.70, r_top=2.8)

        # 3) Target B HDMI-A (J_HDMI_IN @ X=14.5, -Y wall, shell 15.0x6.1mm Z=[4.20..10.30]):
        #    Through-wall 17.2 x 9.0mm arch [Z=1.80..10.80] + 0.6mm outer plug-boot recess 18.6 x 9.5mm!
        hood.part -= subtract_arch_cutout(pcb_x(14.5), y_tgt, width=17.2, z_bot=SPLIT_Z - 0.1, z_top=10.80, depth=WALL_Y * 2.5, r_top=1.6)
        hood.part -= subtract_arch_cutout(pcb_x(14.5), y_tgt - 0.1, width=18.6, z_bot=SPLIT_Z - 0.1, z_top=11.20, depth=0.70, r_top=1.8)

        # ================= TOP ROOF FEATURE CUTOUTS (1:1 KICAD COORDINATES) =================
        # 1) J_ATX_4P vertical 1x4P 2.54mm Dupont window (X=49.0, Y=6.2 -> 12.8 x 5.0 mm through collar!)
        with Locations([(pcb_x(49.0), pcb_y(6.2), INNER_ROOF_Z - 0.5)]):
            Box(12.8, 5.0, ROOF_T + ATX_COLLAR_H + 1.2, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 2) USB ISP Boot & Reset button access holes (SW_BOOT @ 44.2,42.2; SW_RST @ 53.6,42.2)
        for bx in (44.2, 53.6):
            with Locations([(pcb_x(bx), pcb_y(42.2), INNER_ROOF_Z - 0.5)]):
                Cylinder(radius=2.4, height=ROOF_T + 1.2, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 3) Status LED light windows (D1 @ 30.4,45.8; D2 @ 33.4,45.8)
        for lx in (30.4, 33.4):
            with Locations([(pcb_x(lx), pcb_y(45.8), INNER_ROOF_Z - 0.5)]):
                Cylinder(radius=1.1, height=ROOF_T + 1.2, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)

        # 4) Passive cooling slots directly over MS2130 & GL3510
        with BuildSketch(Plane.XY.offset(INNER_ROOF_Z - 0.5)):
            for vy in (17.5, 22.0, 26.5, 31.0):
                with Locations([(pcb_x(21.0), pcb_y(vy))]):
                    SlotOverall(18.0, 2.0)
        extrude(amount=ROOF_T + 1.2, mode=Mode.SUBTRACT)

    return hood.part


def build_reference_pcb():
    """True-to-datasheet Rev 4.0 PCB reference model (exact 90-degree corners) for 3D zero-collision check."""
    with BuildPart() as pcb:
        with BuildSketch(Plane.XY.offset(PCB_Z_BOT)):
            Rectangle(PCB_L, PCB_W)
        extrude(amount=PCB_T)
        # Exact Ø2.70mm mounting holes (H1..H4)
        with Locations([(pcb_x(px), pcb_y(py), PCB_Z_BOT - 0.2) for px, py in PCB_HOLES]):
            Cylinder(radius=1.35, height=PCB_T + 0.4, align=(Align.CENTER, Align.CENTER, Align.MIN), mode=Mode.SUBTRACT)
        # J_HOST_USBC (Amphenol 12401610E4-2A: 9.2 x 10.5 x 3.28mm, mouth flush at Y=48.0 -> center Y=42.75)
        with Locations([(pcb_x(20.0), pcb_y(42.75), PCB_Z_TOP)]):
            Box(9.2, 10.5, 3.28, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # J_HDMI_IN (HDMI-001: 15.0 x 11.1 x 6.1mm, protrudes 2.0mm past Y=0 -> Y=[-2.0..9.1], center Y=3.55)
        with Locations([(pcb_x(14.5), pcb_y(3.55), PCB_Z_TOP)]):
            Box(15.0, 11.1, 6.10, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # J_TGT_USBC (TYPE-C-31-M-12: 8.94 x 7.35 x 3.26mm, protrudes 1.4mm past Y=0 -> Y=[-1.4..5.95], center Y=2.28)
        with Locations([(pcb_x(33.5), pcb_y(2.28), PCB_Z_TOP)]):
            Box(8.94, 7.35, 3.26, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # J_ATX_4P vertical 1x4P SMD header (10.16 x 2.5 x 9.2mm)
        with Locations([(pcb_x(49.0), pcb_y(6.2), PCB_Z_TOP)]):
            Box(10.16, 2.5, 9.20, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # SW_BOOT & SW_RST (5.3 x 5.3 x 1.8mm)
        for bx in (44.2, 53.6):
            with Locations([(pcb_x(bx), pcb_y(42.2), PCB_Z_TOP)]):
                Box(5.3, 5.3, 1.8, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # U_VIDEO (MS2130), U_HUB3 (GL3510), U_MCU (CH32V203)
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

    bottom = build_bottom_base()
    export_stl(bottom, str(out_dir / "omnikvm_rev4_bottom.stl"), tolerance=0.02, angular_tolerance=0.1)
    export_step(bottom, str(out_dir / "omnikvm_rev4_bottom.step"))

    top = build_top_hood()
    export_stl(top, str(out_dir / "omnikvm_rev4_top.stl"), tolerance=0.02, angular_tolerance=0.1)
    export_step(top, str(out_dir / "omnikvm_rev4_top.step"))

    pcb_ref = build_reference_pcb()
    export_stl(pcb_ref, str(out_dir / "ref_pcb_rev4.stl"), tolerance=0.05, angular_tolerance=0.2)

    print(f"Rev 4.1 Pocket Precision CAD exports written to: {out_dir}")
    print(f"  Envelope: {OUTER_L:.1f} x {OUTER_W:.1f} x {TOTAL_H:.1f} mm (+1.4mm local ATX pin collar)")
    print(f"  Cavity:   {INNER_L:.1f} x {INNER_W:.1f} mm (±{PCB_CLEAR:.2f}mm snug PCB fit)")
    print(f"  Screws:   4x NVMe M2 (M2x3/4/5mm) -> Ø5.2mm bottom counterbore, Ø1.75mm self-tapping pilot")
    print(f"  PCB Lock: 4x SOLID Ø2.42mm top-hood pins through Ø2.70mm PCB holes into bottom sockets")


if __name__ == "__main__":
    main()
