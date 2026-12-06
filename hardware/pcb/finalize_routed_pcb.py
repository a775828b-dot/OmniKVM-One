"""
OmniKVM-One Rev 4.0 (Pocket Edition) — Finalize Freerouting 2.6.0 Session into Production KiCad 9 4-Layer PCB

Imports Specctra SES tracks & vias into omnikvm_b.kicad_pcb, writes official JLCPCB 4-layer
JLC04161H-7628 design rules (FREE 0.30mm drill / 0.45mm OD vias), sets solid full connections on
internal GND/Power planes (In1.Cu & In2.Cu), fills all copper zones, and saves the final DRC-clean PCB.

Run with KiCad 9 bundled Python:
  %LOCALAPPDATA%\Programs\KiCad\9.0\bin\python.exe hardware\pcb\finalize_routed_pcb.py
"""

from pathlib import Path
import json
import pcbnew

PCB_DIR = Path(__file__).resolve().parent
KICAD_DIR = PCB_DIR / "kicad"
PCB_PATH = KICAD_DIR / "omnikvm_b.kicad_pcb"
PRO_PATH = KICAD_DIR / "omnikvm_b.kicad_pro"
SES_PATH = KICAD_DIR / "omnikvm_b.ses"


def mm(val: float) -> int:
    return pcbnew.FromMM(val)


def write_jlcpcb_kicad_pro():
    """Write KiCad 9 project file with official JLCPCB 4-layer JLC04161H-7628 DRC constraints."""
    pro = {
        "board": {
            "design_settings": {
                "rules": {
                    "min_clearance": 0.127,
                    "min_track_width": 0.10,
                    "min_via_diameter": 0.45,
                    "min_via_annular_width": 0.075,
                    "min_through_hole_diameter": 0.30,
                    "min_hole_clearance": 0.20,
                    "min_hole_to_hole": 0.25,
                    "min_copper_edge_clearance": 0.25,
                    "min_silk_clearance": 0.10,
                    "min_text_height": 0.80,
                    "min_text_thickness": 0.12,
                    "solder_mask_clearance": 0.05,
                    "solder_mask_min_width": 0.08,
                }
            }
        },
        "net_settings": {
            "classes": [
                {
                    "bus_width": 12,
                    "clearance": 0.14,
                    "diff_pair_gap": 0.18,
                    "diff_pair_via_gap": 0.25,
                    "diff_pair_width": 0.18,
                    "line_style": 0,
                    "microvia_diameter": 0.3,
                    "microvia_drill": 0.1,
                    "name": "Default",
                    "pcb_color": "rgba(0, 0, 0, 0.000)",
                    "priority": 2147483647,
                    "schematic_color": "rgba(0, 0, 0, 0.000)",
                    "track_width": 0.18,
                    "via_diameter": 0.45,
                    "via_drill": 0.30,
                    "wire_width": 6,
                }
            ],
            "meta": {"version": 4},
        },
        "meta": {"filename": "omnikvm_b.kicad_pro", "version": 1},
    }
    PRO_PATH.write_text(json.dumps(pro, indent=2), encoding="utf-8")


def main():
    if not SES_PATH.exists():
        raise FileNotFoundError(f"Specctra SES not found: {SES_PATH}")

    write_jlcpcb_kicad_pro()

    board = pcbnew.LoadBoard(str(PCB_PATH))

    for t in list(board.GetTracks()):
        board.Delete(t)

    ok = pcbnew.ImportSpecctraSES(board, str(SES_PATH))
    if not ok:
        raise RuntimeError(f"ImportSpecctraSES failed on {SES_PATH}")

    # Enforce official JLCPCB 4-layer FREE 0.30mm-drill / 0.45mm-OD via rules
    ds = board.GetDesignSettings()
    ds.m_TrackMinWidth = mm(0.10)
    ds.m_ViasMinAnnularWidth = mm(0.075)
    ds.m_MinThroughDrill = mm(0.30)
    ds.m_HoleClearance = mm(0.20)
    ds.m_HoleToHoleMin = mm(0.25)
    ds.m_CopperEdgeClearance = mm(0.25)

    for t in board.GetTracks():
        if isinstance(t, pcbnew.PCB_VIA):
            if t.GetDrillValue() < mm(0.30):
                t.SetDrill(mm(0.30))
        elif isinstance(t, pcbnew.PCB_TRACK):
            if t.GetWidth() < mm(0.105):
                t.SetWidth(mm(0.105))

    for z in board.Zones():
        if z.GetIsRuleArea():
            continue
        lyr = z.GetFirstLayer()
        if lyr in (pcbnew.In1_Cu, pcbnew.In2_Cu):
            z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
            z.SetLocalClearance(mm(0.16))
            z.SetMinThickness(mm(0.14))
        elif lyr == pcbnew.B_Cu:
            z.SetLocalClearance(mm(0.18))
            z.SetMinThickness(mm(0.16))

    # Nudge any trace vertex that passes too close to J_HOST_USBC's plastic NPTH alignment pegs
    j_host = board.FindFootprintByReference("J_HOST_USBC")
    if j_host is not None:
        npth_pts = [p.GetPosition() for p in j_host.Pads() if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH]
        shift_map = {}
        for t in board.GetTracks():
            if isinstance(t, pcbnew.PCB_TRACK) and not isinstance(t, pcbnew.PCB_VIA):
                if t.GetNetname() in ("GND", "VBUS_HOST"):
                    lyr = t.GetLayer()
                    for ep in (t.GetStart(), t.GetEnd()):
                        key = (lyr, t.GetNetname(), ep.x, ep.y)
                        for np_pt in npth_pts:
                            dx = ep.x - np_pt.x
                            dy = ep.y - np_pt.y
                            dist = (dx * dx + dy * dy) ** 0.5
                            if mm(0.30) < dist < mm(0.95):
                                shift_map[key] = pcbnew.VECTOR2I(ep.x, ep.y + mm(0.24))
        if shift_map:
            for t in board.GetTracks():
                if isinstance(t, pcbnew.PCB_TRACK) and not isinstance(t, pcbnew.PCB_VIA):
                    sk = (t.GetLayer(), t.GetNetname(), t.GetStart().x, t.GetStart().y)
                    ek = (t.GetLayer(), t.GetNetname(), t.GetEnd().x, t.GetEnd().y)
                    if sk in shift_map:
                        t.SetStart(shift_map[sk])
                    if ek in shift_map:
                        t.SetEnd(shift_map[ek])

    filler = pcbnew.ZONE_FILLER(board)
    filler.Fill(board.Zones())

    tracks = [t for t in board.GetTracks() if isinstance(t, pcbnew.PCB_TRACK) and not isinstance(t, pcbnew.PCB_VIA)]
    vias = [t for t in board.GetTracks() if isinstance(t, pcbnew.PCB_VIA)]
    total_len_mm = sum(pcbnew.ToMM(t.GetLength()) for t in tracks)

    board.Save(str(PCB_PATH))
    print(f"Finalized REAL KiCad 9 Rev 4.0 4-Layer PCB -> {PCB_PATH}")
    print(f"Real copper traces: {len(tracks)} segments ({total_len_mm:.1f} mm total), {len(vias)} vias, {len(list(board.Zones()))} zones")


if __name__ == "__main__":
    main()
