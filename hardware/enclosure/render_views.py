"""
Verify Rev 4.0 Pocket STL geometry (watertightness, volume, dimensions) and render
a crisp 4-panel Z-buffered VTK studio sheet directly from the real STL meshes.
"""

from pathlib import Path
import json
import numpy as np
import trimesh
import vtk
from PIL import Image, ImageDraw, ImageFont


def load_stl_actor(path: Path, color_rgb: tuple, offset=(0.0, 0.0, 0.0), specular=0.25):
    reader = vtk.vtkSTLReader()
    reader.SetFileName(str(path))
    reader.Update()

    normals = vtk.vtkPolyDataNormals()
    normals.SetInputConnection(reader.GetOutputPort())
    normals.SetFeatureAngle(35.0)
    normals.SplittingOn()
    normals.ComputePointNormalsOn()
    normals.ComputeCellNormalsOff()
    normals.Update()

    mapper = vtk.vtkPolyDataMapper()
    mapper.SetInputConnection(normals.GetOutputPort())

    actor = vtk.vtkActor()
    actor.SetMapper(mapper)
    actor.SetPosition(*offset)
    prop = actor.GetProperty()
    prop.SetColor(*color_rgb)
    prop.SetAmbient(0.22)
    prop.SetDiffuse(0.76)
    prop.SetSpecular(specular)
    prop.SetSpecularPower(28.0)
    return actor


def render_panel(actors_spec, cam_pos, focal, view_up, size=(760, 560)):
    ren = vtk.vtkRenderer()
    ren.SetBackground(0.085, 0.102, 0.135)
    ren.SetBackground2(0.045, 0.055, 0.075)
    ren.GradientBackgroundOn()

    for spec in actors_spec:
        ren.AddActor(load_stl_actor(**spec))

    ren.AutomaticLightCreationOff()
    for pos, col, inten in [
        ((150, -170, 190), (1.0, 0.99, 0.96), 0.95),
        ((-170, 130, 120), (0.78, 0.86, 1.0), 0.55),
        ((0, 0, -150), (0.55, 0.62, 0.72), 0.30),
    ]:
        lt = vtk.vtkLight()
        lt.SetLightTypeToSceneLight()
        lt.SetPosition(*pos)
        lt.SetFocalPoint(*focal)
        lt.SetColor(*col)
        lt.SetIntensity(inten)
        ren.AddLight(lt)

    cam = ren.GetActiveCamera()
    cam.SetPosition(*cam_pos)
    cam.SetFocalPoint(*focal)
    cam.SetViewUp(*view_up)
    cam.SetViewAngle(28.0)
    ren.ResetCameraClippingRange()

    win = vtk.vtkRenderWindow()
    win.SetOffScreenRendering(1)
    win.SetSize(size[0], size[1])
    win.SetMultiSamples(4)
    win.AddRenderer(ren)
    win.Render()

    w2i = vtk.vtkWindowToImageFilter()
    w2i.SetInput(win)
    w2i.SetInputBufferTypeToRGB()
    w2i.ReadFrontBufferOff()
    w2i.Update()

    vtk_img = w2i.GetOutput()
    w, h, _ = vtk_img.GetDimensions()
    arr = np.flipud(np.frombuffer(vtk_img.GetPointData().GetScalars(), dtype=np.uint8).reshape(h, w, 3))
    win.Finalize()
    return Image.fromarray(arr)


def get_font(size: int):
    for fp in ["C:/Windows/Fonts/msyhbd.ttc", "C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/simhei.ttf"]:
        if Path(fp).exists():
            return ImageFont.truetype(fp, size)
    return ImageFont.load_default()


def main():
    out_dir = Path(__file__).resolve().parent / "output"
    files = {
        "bottom": out_dir / "omnikvm_rev4_bottom.stl",
        "top": out_dir / "omnikvm_rev4_top.stl",
        "pcb": out_dir / "ref_pcb_rev4.stl",
    }

    report = {}
    for name, p in files.items():
        m = trimesh.load_mesh(str(p))
        ext = [round(float(x), 2) for x in m.extents]
        vol = round(float(m.volume) / 1000.0, 2)
        report[name] = {
            "file": p.name,
            "watertight": bool(m.is_watertight),
            "volume_cm3": vol,
            "est_resin_g": round(vol * 1.15, 1),
            "triangles": int(len(m.faces)),
            "extents_mm": ext,
        }
        print(f"[{name:7s}] watertight={m.is_watertight}  size={ext} mm  vol={vol} cm3 (~{round(vol*1.15,1)}g)  tris={len(m.faces)}")

    for req in ("bottom", "top"):
        assert report[req]["watertight"], f"STL {req} is NOT watertight!"
        assert report[req]["volume_cm3"] > 1.0, f"STL {req} has invalid volume!"

    (out_dir / "stl_verification_report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")

    c_bot = (0.24, 0.27, 0.33)
    c_top = (0.31, 0.35, 0.43)
    c_pcb = (0.07, 0.56, 0.47)

    panels = [
        (
            "① 口袋超薄合盖（被控端 B 面：HDMI + USB-C + 顶置 4 针杜邦口）",
            render_panel(
                [{"path": files["bottom"], "color_rgb": c_bot}, {"path": files["top"], "color_rgb": c_top}],
                cam_pos=(78, -112, 62), focal=(0, 0, 8), view_up=(0, 0, 1)
            ),
        ),
        (
            "② 宿主机 A 面（USB3 Type-C + 顶部散热栅 + LED/BOOT/RST 孔）",
            render_panel(
                [{"path": files["bottom"], "color_rgb": c_bot}, {"path": files["top"], "color_rgb": c_top}],
                cam_pos=(-84, 110, 62), focal=(0, 0, 8), view_up=(0, 0, 1)
            ),
        ),
        (
            "③ 极简两件套爆炸图（下盖 + 64×48mm Rev4 PCB + 顶盖）",
            render_panel(
                [
                    {"path": files["bottom"], "color_rgb": c_bot, "offset": (0, 0, 0)},
                    {"path": files["pcb"], "color_rgb": c_pcb, "offset": (0, 0, 12)},
                    {"path": files["top"], "color_rgb": c_top, "offset": (0, 0, 26)},
                ],
                cam_pos=(102, -134, 92), focal=(0, 0, 20), view_up=(0, 0, 1)
            ),
        ),
        (
            "④ 下盖内部俯视（四角 M2.5 三明治螺柱 · 100% 精准对位）",
            render_panel(
                [{"path": files["bottom"], "color_rgb": (0.29, 0.33, 0.40)}],
                cam_pos=(0, -20, 145), focal=(0, 0, 6), view_up=(0, 1, 0)
            ),
        ),
    ]

    pw, ph = 760, 560
    pad, header_h, cap_h = 18, 62, 34
    canvas = Image.new("RGB", (pw * 2 + pad * 3, ph * 2 + cap_h * 2 + pad * 3 + header_h), (11, 14, 20))
    draw = ImageDraw.Draw(canvas)
    f_title = get_font(22)
    f_cap = get_font(16)

    tot_vol = round(report["bottom"]["volume_cm3"] + report["top"]["volume_cm3"], 1)
    tot_g = round(report["bottom"]["est_resin_g"] + report["top"]["est_resin_g"], 1)
    draw.text(
        (pad, 18),
        f"OmniKVM-One Rev 4.0 Pocket 超薄两件套外壳（70 × 54 × 15.2 mm · 仅 {tot_vol} cm³ / ~{tot_g}g）",
        fill=(241, 245, 249),
        font=f_title,
    )

    for idx, (label, img) in enumerate(panels):
        col, row = idx % 2, idx // 2
        x0 = pad + col * (pw + pad)
        y0 = header_h + pad + row * (ph + cap_h + pad)
        draw.rounded_rectangle([x0 - 1, y0 - 1, x0 + pw + 1, y0 + ph + cap_h + 1], radius=10, outline=(45, 55, 72), width=2)
        canvas.paste(img, (x0, y0 + cap_h))
        draw.rectangle([x0, y0, x0 + pw, y0 + cap_h], fill=(22, 27, 36))
        draw.text((x0 + 12, y0 + 7), label, fill=(226, 232, 240), font=f_cap)

    out_png = out_dir / "omnikvm_rev4_cad_renders.png"
    canvas.save(str(out_png))
    print(f"Rendered Rev 4.0 Pocket VTK CAD image: {out_png}")


if __name__ == "__main__":
    main()
