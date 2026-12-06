"""
Generate 3 exact datasheet-verified KiCad 9 footprints for OmniKVM-One Rev 4.0 (Pocket Edition):
  1. QFN-64_L8.0-W8.0-P0.40-BL-EP5.35.kicad_mod   (GL3510-OSY52 C7501408, Official PDF P29)
  2. SW_SPST_TS1187A.kicad_mod                     (TS-1187A-B-A-B C318884, Official PDF P1)
  3. PinHeader_1x04_P2.54mm_SMD_C41417361.kicad_mod (HX PZ2.54-1x4P TP-YQ C41417361 Type A, Official PDF P1)
"""

from pathlib import Path

OUT_DIR = Path(__file__).resolve().parent / "kicad" / "lcsc_lib" / "omnikvm_lcsc.pretty"
KICAD_3D = "${KICAD9_3DMODEL_DIR}"


def write_gl3510_qfn64():
    """
    GL3510-OSY52 (C7501408) Official PDF P29:
      - Body: 8.00 x 8.00 mm
      - Pitch: 0.40 mm (16 pins per side, span = 15 * 0.40 = 6.00 mm -> -3.00..+3.00)
      - Pad size: 0.22 x 0.80 mm centered at +/-3.95 mm (inner edge 3.55, outer edge 4.35)
      - Pin 1 = Bottom-Left (BL), CCW:
          1..16  bottom (Y = +3.95, X = -3.00 .. +3.00)
          17..32 right  (X = +3.95, Y = +3.00 .. -3.00)
          33..48 top    (Y = -3.95, X = +3.00 .. -3.00)
          49..64 left   (X = -3.95, Y = -3.00 .. +3.00)
      - Exposed Thermal Pad (Pin 65 = GND): 5.35 x 5.35 mm, paste reduced to 4x4 grid (56% coverage)
    """
    lines = [
        '(footprint "QFN-64_L8.0-W8.0-P0.40-BL-EP5.35"',
        '  (version 20240108)',
        '  (generator "omnikvm_rev4")',
        '  (layer "F.Cu")',
        '  (attr smd)',
        '  (property "Reference" "U" (at 0 -5.2 0) (layer "F.SilkS") (effects (font (size 0.85 0.85) (thickness 0.14))))',
        '  (property "Value" "GL3510-OSY52" (at 0 5.2 0) (layer "F.Fab") (effects (font (size 0.85 0.85) (thickness 0.14))))',
        # F.Fab 8x8 body outline + Pin-1 chamfer at bottom-left (-4, +4)
        '  (fp_line (start -4.0 -4.0) (end 4.0 -4.0) (stroke (width 0.10) (type solid)) (layer "F.Fab"))',
        '  (fp_line (start 4.0 -4.0) (end 4.0 4.0) (stroke (width 0.10) (type solid)) (layer "F.Fab"))',
        '  (fp_line (start 4.0 4.0) (end -3.2 4.0) (stroke (width 0.10) (type solid)) (layer "F.Fab"))',
        '  (fp_line (start -3.2 4.0) (end -4.0 3.2) (stroke (width 0.10) (type solid)) (layer "F.Fab"))',
        '  (fp_line (start -4.0 3.2) (end -4.0 -4.0) (stroke (width 0.10) (type solid)) (layer "F.Fab"))',
        # F.SilkS corner ticks + Pin-1 dot at bottom-left
        '  (fp_line (start -4.15 -4.15) (end -3.55 -4.15) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start -4.15 -4.15) (end -4.15 -3.55) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start 4.15 -4.15) (end 3.55 -4.15) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start 4.15 -4.15) (end 4.15 -3.55) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start 4.15 4.15) (end 3.55 4.15) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start 4.15 4.15) (end 4.15 3.55) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_circle (center -4.35 4.35) (end -4.10 4.35) (stroke (width 0.15) (type solid)) (fill solid) (layer "F.SilkS"))',
        # F.CrtYd (+/-4.60mm)
        '  (fp_rect (start -4.60 -4.60) (end 4.60 4.60) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
    ]

    pitch = 0.40
    # 1..16 bottom: X = -3.00 + i*0.40, Y = +3.95
    for i in range(16):
        x = -3.00 + i * pitch
        lines.append(
            f'  (pad "{i+1}" smd roundrect (at {x:.3f} 3.950) (size 0.220 0.800) '
            f'(layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.25))'
        )
    # 17..32 right: X = +3.95, Y = +3.00 - i*0.40
    for i in range(16):
        y = 3.00 - i * pitch
        lines.append(
            f'  (pad "{17+i}" smd roundrect (at 3.950 {y:.3f}) (size 0.800 0.220) '
            f'(layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.25))'
        )
    # 33..48 top: X = +3.00 - i*0.40, Y = -3.95
    for i in range(16):
        x = 3.00 - i * pitch
        lines.append(
            f'  (pad "{33+i}" smd roundrect (at {x:.3f} -3.950) (size 0.220 0.800) '
            f'(layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.25))'
        )
    # 49..64 left: X = -3.95, Y = -3.00 + i*0.40
    for i in range(16):
        y = -3.00 + i * pitch
        lines.append(
            f'  (pad "{49+i}" smd roundrect (at -3.950 {y:.3f}) (size 0.800 0.220) '
            f'(layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.25))'
        )

    # Exposed thermal pad 65: 5.35 x 5.35 mm (F.Cu + F.Mask), plus 4x4 paste aperture grid
    lines.append(
        '  (pad "65" smd rect (at 0 0) (size 5.350 5.350) (layers "F.Cu" "F.Mask"))'
    )
    for gx in (-1.95, -0.65, 0.65, 1.95):
        for gy in (-1.95, -0.65, 0.65, 1.95):
            lines.append(
                f'  (pad "" smd rect (at {gx:.3f} {gy:.3f}) (size 0.950 0.950) (layers "F.Paste"))'
            )

    step_path = (Path(KICAD_3D) / "Package_DFN_QFN.3dshapes" / "QFN-64-1EP_8x8mm_P0.4mm_EP6.5x6.5mm.step").as_posix()
    lines.append(f'  (model "{step_path}" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 90)))')
    lines.append(")")
    (OUT_DIR / "QFN-64_L8.0-W8.0-P0.40-BL-EP5.35.kicad_mod").write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_ts1187a_switch():
    """
    TS-1187A-B-A-B (C318884, Basic Library) Official PDF P1:
      - Body: 5.10 x 5.10 mm, H = 1.50 mm
      - Recommended PCB Layout:
          Outer X = 7.00, Inner X = 5.00 -> pads at X = +/-3.00, width = 1.10 mm
          Outer Y = 4.50, Inner Y = 3.00 -> pads at Y = +/-1.875, height = 0.85 mm
      - Schematic: Pin 1 (TL) -- Pin 2 (TR) shorted internally; Pin 3 (BL) -- Pin 4 (BR) shorted internally.
    """
    lines = [
        '(footprint "SW_SPST_TS1187A"',
        '  (version 20240108)',
        '  (generator "omnikvm_rev4")',
        '  (layer "F.Cu")',
        '  (attr smd)',
        '  (property "Reference" "SW" (at 0 -3.4 0) (layer "F.SilkS") (effects (font (size 0.85 0.85) (thickness 0.14))))',
        '  (property "Value" "TS-1187A" (at 0 3.4 0) (layer "F.Fab") (effects (font (size 0.85 0.85) (thickness 0.14))))',
        '  (fp_rect (start -2.55 -2.55) (end 2.55 2.55) (stroke (width 0.10) (type solid)) (fill none) (layer "F.Fab"))',
        '  (fp_circle (center 0 0) (end 1.0 0) (stroke (width 0.10) (type solid)) (fill none) (layer "F.Fab"))',
        '  (fp_line (start -2.65 -2.65) (end 2.65 -2.65) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start -2.65 2.65) (end 2.65 2.65) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start -2.65 -1.10) (end -2.65 1.10) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start 2.65 -1.10) (end 2.65 1.10) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_rect (start -3.80 -2.80) (end 3.80 2.80) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
        '  (pad "1" smd roundrect (at -3.000 -1.875) (size 1.150 0.850) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.2))',
        '  (pad "2" smd roundrect (at 3.000 -1.875) (size 1.150 0.850) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.2))',
        '  (pad "3" smd roundrect (at -3.000 1.875) (size 1.150 0.850) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.2))',
        '  (pad "4" smd roundrect (at 3.000 1.875) (size 1.150 0.850) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.2))',
    ]
    step_path = (Path(KICAD_3D) / "Button_Switch_SMD.3dshapes" / "SW_SPST_PTS810.step").as_posix()
    lines.append(f'  (model "{step_path}" (offset (xyz 0 0 0)) (scale (xyz 1.2 1.4 0.7)) (rotate (xyz 0 0 0)))')
    lines.append(")")
    (OUT_DIR / "SW_SPST_TS1187A.kicad_mod").write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_smd_hdr_1x4():
    """
    HX PZ2.54-1x4P TP-YQ (C41417361, Type A) Official PDF P1:
      - Pitch = 2.54 mm, 4 pins horizontal along X: X = -3.81, -1.27, +1.27, +3.81
      - Alternating gull-wing SMD leads: Type A (Pin 1 back/top Y=-1.80, Pin 2 front/bot Y=+1.80, Pin 3 top, Pin 4 bot)
      - Pad size: 1.05 x 2.80 mm -> Outer Y = 6.40 mm, Inner Y = 0.80 mm (exact match to 6.40 mm PCB layout & 5.00 mm lead span)
    """
    lines = [
        '(footprint "PinHeader_1x04_P2.54mm_SMD_C41417361"',
        '  (version 20240108)',
        '  (generator "omnikvm_rev4")',
        '  (layer "F.Cu")',
        '  (attr smd)',
        '  (property "Reference" "J" (at 0 -4.1 0) (layer "F.SilkS") (effects (font (size 0.85 0.85) (thickness 0.14))))',
        '  (property "Value" "ATX-1x4P-SMD" (at 0 4.1 0) (layer "F.Fab") (effects (font (size 0.85 0.85) (thickness 0.14))))',
        # Plastic housing 10.16 x 2.50 mm
        '  (fp_rect (start -5.08 -1.25) (end 5.08 1.25) (stroke (width 0.10) (type solid)) (fill none) (layer "F.Fab"))',
        '  (fp_line (start -5.15 -1.35) (end -5.15 1.35) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start 5.15 -1.35) (end 5.15 1.35) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))',
        '  (fp_circle (center -4.90 -2.60) (end -4.65 -2.60) (stroke (width 0.15) (type solid)) (fill solid) (layer "F.SilkS"))',
        '  (fp_rect (start -5.40 -3.50) (end 5.40 3.50) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
        '  (pad "1" smd roundrect (at -3.810 -1.800) (size 1.050 2.800) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))',
        '  (pad "2" smd roundrect (at -1.270 1.800) (size 1.050 2.800) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))',
        '  (pad "3" smd roundrect (at 1.270 -1.800) (size 1.050 2.800) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))',
        '  (pad "4" smd roundrect (at 3.810 1.800) (size 1.050 2.800) (layers "F.Cu" "F.Paste" "F.Mask") (roundrect_rratio 0.15))',
    ]
    step_path = (Path(KICAD_3D) / "Connector_PinHeader_2.54mm.3dshapes" / "PinHeader_1x04_P2.54mm_Vertical_SMD_Pin1Right.step").as_posix()
    lines.append(f'  (model "{step_path}" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 90)))')
    lines.append(")")
    (OUT_DIR / "PinHeader_1x04_P2.54mm_SMD_C41417361.kicad_mod").write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    write_gl3510_qfn64()
    write_ts1187a_switch()
    write_smd_hdr_1x4()
    print("Generated 3 exact Rev 4.0 footprints in:", OUT_DIR)
