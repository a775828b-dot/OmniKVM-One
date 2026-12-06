"""
Resilient batch-fetcher for official LCSC / EasyEDA KiCad symbols, exact SMD footprints,
and 3D models for every component in BOM_JLCPCB.csv via easyeda2kicad.
"""

from pathlib import Path
import csv
import json
import subprocess
import sys


def run_fetch(cli: Path, code: str, lib_prefix: Path, with_3d: bool = True, timeout_s: int = 40):
    args = [str(cli), "--symbol", "--footprint"]
    if with_3d:
        args.append("--3d")
    args.extend([f"--lcsc_id={code}", f"--output={lib_prefix}", "--overwrite"])
    try:
        p = subprocess.run(args, capture_output=True, text=True, timeout=timeout_s)
        return p.returncode == 0, (p.stdout + "\n" + p.stderr).strip()
    except subprocess.TimeoutExpired:
        return False, f"TIMEOUT ({timeout_s}s)"


def main():
    pcb_dir = Path(__file__).resolve().parent
    lib_dir = pcb_dir / "kicad" / "lcsc_lib"
    lib_dir.mkdir(parents=True, exist_ok=True)
    lib_prefix = lib_dir / "omnikvm_lcsc"
    rep_path = lib_dir / "fetch_report.json"

    prev = {}
    if rep_path.exists():
        try:
            prev = json.loads(rep_path.read_text(encoding="utf-8"))
        except Exception:
            prev = {}

    with (pcb_dir / "BOM_JLCPCB.csv").open("r", encoding="utf-8") as f:
        rows = list(csv.DictReader(f))

    seen = set()
    codes = []
    for r in rows:
        c = r["LCSC Part #"].strip()
        if c.startswith("C") and c not in seen:
            seen.add(c)
            codes.append((c, r["Comment"], r["Designator"]))

    cli = Path(sys.executable).parent / "easyeda2kicad.exe"
    if not cli.exists():
        cli = Path(sys.executable).parent / "easyeda2kicad"

    results = dict(prev)
    for code, comment, desig in codes:
        if results.get(code, {}).get("ok"):
            print(f"[SKIP] {code:10s} ({desig[:16]:16s}) {comment}")
            continue
        ok, out = run_fetch(cli, code, lib_prefix, with_3d=True, timeout_s=35)
        has_3d = ok
        if not ok:
            # Retry symbol + footprint only (fast, no large 3D STEP timeout)
            ok, out2 = run_fetch(cli, code, lib_prefix, with_3d=False, timeout_s=25)
            out = out + " | retry_no3d: " + out2
            has_3d = False
        results[code] = {
            "comment": comment,
            "designator": desig,
            "ok": ok,
            "has_3d": has_3d,
            "tail": out.splitlines()[-2:] if out else [],
        }
        rep_path.write_text(json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
        tag = "OK3D" if has_3d else ("OK  " if ok else "FAIL")
        print(f"[{tag}] {code:10s} ({desig[:16]:16s}) {comment}", flush=True)

    ok_cnt = sum(1 for c, _, _ in codes if results.get(c, {}).get("ok"))
    print(f"\nDONE: {ok_cnt}/{len(codes)} official LCSC parts ready in {lib_dir}", flush=True)


if __name__ == "__main__":
    main()
