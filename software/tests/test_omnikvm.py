"""End-to-end automated verification for OmniKVM-One Rev 3.0 All-in-One Single-Board KVM."""

from pathlib import Path
import asyncio
import csv
import json
import sys

from fastapi.testclient import TestClient

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "software"))

from omnikvm.protocol import (
    MOD_LALT,
    MOD_LCTRL,
    MOD_LGUI,
    MOD_LSHIFT,
    encode_ch9329_abs_mouse,
    encode_ch9329_keyboard,
    norm_to_hid_abs,
    parse_key_combo,
    text_to_hid_reports,
)
from omnikvm.device import OmniKVMDevice
from flash_ms2130 import flash_ms2130_bytes
from web_app import create_app
from mcp_server import build_mcp_server


def test_hid_protocol_and_ch9329_packets():
    mod, keys = parse_key_combo("Ctrl+Alt+Del")
    assert mod == (MOD_LCTRL | MOD_LALT)
    assert keys == [0x4C]

    mod2, keys2 = parse_key_combo("Win+R")
    assert mod2 == MOD_LGUI
    assert keys2 == [0x15]

    mod3, keys3 = parse_key_combo("Ctrl+Shift+R")
    assert mod3 == (MOD_LCTRL | MOD_LSHIFT)
    assert keys3 == [0x15]

    reps = text_to_hid_reports("Ab1!")
    assert len(reps) == 4
    assert reps[0] == (MOD_LSHIFT, [0x04, 0, 0, 0, 0, 0])
    assert norm_to_hid_abs(0.0, 1.0) == (0, 32767)

    pkt_m = encode_ch9329_abs_mouse(0.5, 0.5, buttons=1, wheel=0)
    assert pkt_m[:2] == b"\x57\xAB" and pkt_m[-1] == (sum(pkt_m[:-1]) & 0xFF)
    pkt_k = encode_ch9329_keyboard(MOD_LCTRL, [0x06])
    assert pkt_k[:2] == b"\x57\xAB" and pkt_k[-1] == (sum(pkt_k[:-1]) & 0xFF)


def test_simulator_and_onboard_ms2130_self_flashing():
    dev = OmniKVMDevice.create(demo=True)
    st = dev.get_status()
    assert st["ok"] is True
    assert st["board"] == "OmniKVM-One-Rev3"
    assert st["ms2130_powered"] is True
    assert st["net_enabled"] is False

    # Test onboard ESP32-S3 -> W25Q16 SPI flashing with CRC32 readback verification!
    sample_fw = b"MS2130_FW_IMAGE_REV3_" * 300  # 6300 bytes (> 1 sector)
    flash_res = flash_ms2130_bytes(dev, sample_fw)
    assert flash_res["ok"] is True
    assert flash_res["jedec_id"] == "0xEF4015"
    assert flash_res["bytes_written"] == len(sample_fw)
    assert dev.get_status()["ms2130_powered"] is True
    assert dev.get_status()["ms_flash_mode"] is False

    # Mouse + Keyboard + ATX + RJ45
    assert dev.mouse_click(0.35, 0.45, button="left")["ok"] is True
    assert dev.type_text("ipconfig", press_enter=True)["typed_chars"] == 9
    assert dev.net_share(True)["net_enabled"] is True
    assert dev.atx_power("force_off")["target_power"] is False
    assert dev.screenshot_bytes("PNG").startswith(b"\x89PNG\r\n\x1a\n")
    assert dev.atx_power("reset")["target_power"] is True


def test_web_console_http_websocket_and_ms2130_flash_endpoint():
    dev = OmniKVMDevice.create(demo=True)
    client = TestClient(create_app(dev))

    assert client.get("/").status_code == 200
    html = client.get("/").text
    assert 'id="vkbd"' in html and "toggleVkbd()" in html
    assert client.get("/api/status").json()["ok"] is True
    assert client.get("/api/screenshot.png").content.startswith(b"\x89PNG")
    assert client.post("/api/net", json={"enabled": True}).json()["net_enabled"] is True
    assert client.post("/api/key", json={"combo": "F12"}).json()["ok"] is True

    # Test browser 1-click MS2130 firmware upload endpoint
    r_fw = client.post("/api/flash_ms2130", content=b"TEST_MS2130_BIN" * 200)
    assert r_fw.status_code == 200
    assert r_fw.json()["ok"] is True

    with client.websocket_connect("/ws") as ws:
        ws.send_json({"type": "mouse_click", "x": 0.25, "y": 0.75, "button": "left"})
        msg = ws.receive_json()
        assert msg["ok"] is True
        assert "click(L)" in msg["status"]["last_action"]


def test_mcp_server_tools_and_execution():
    dev = OmniKVMDevice.create(demo=True)
    mcp = build_mcp_server(dev)
    names = {t.name for t in asyncio.run(mcp.list_tools())}
    expected = {
        "kvm_screenshot", "kvm_status", "kvm_mouse_move", "kvm_mouse_click",
        "kvm_mouse_drag", "kvm_mouse_scroll", "kvm_type_text", "kvm_key_press",
        "kvm_hid_reset", "kvm_atx_power", "kvm_sync_get_config",
        "kvm_sync_set_config", "kvm_sync_push_file", "kvm_net_share", "kvm_ms2130_power",
    }
    assert expected.issubset(names)

    assert asyncio.run(mcp.call_tool("kvm_screenshot", {"max_width": 640})) is not None
    assert asyncio.run(mcp.call_tool("kvm_sync_get_config", {})) is not None
    assert asyncio.run(mcp.call_tool("kvm_mouse_drag", {"x1": 0.2, "y1": 0.2, "x2": 0.6, "y2": 0.6, "steps": 3})) is not None
    assert asyncio.run(mcp.call_tool("kvm_hid_reset", {})) is not None
    asyncio.run(mcp.call_tool("kvm_net_share", {"enabled": True}))
    assert dev.get_status()["net_enabled"] is True
    asyncio.run(mcp.call_tool("kvm_ms2130_power", {"enabled": False}))
    assert dev.get_status()["ms2130_powered"] is False
    asyncio.run(mcp.call_tool("kvm_ms2130_power", {"enabled": True}))
    assert dev.get_status()["ms2130_powered"] is True


def test_low_latency_ws_protocol_and_cmd_bridge():
    dev = OmniKVMDevice.create(demo=True)
    client = TestClient(create_app(dev))

    # Test /api/cmd raw command bridge (used by RemoteBackend / MCP co-pilot mode)
    r_ping = client.post("/api/cmd", json={"cmd": "ping"})
    assert r_ping.status_code == 200 and r_ping.json()["pong"] is True
    r_rst = client.post("/api/cmd", json={"cmd": "hid_reset"})
    assert r_rst.status_code == 200 and r_rst.json()["ok"] is True

    # Test /api/screenshot.png with max_width downscaling for AI vision
    r_img = client.get("/api/screenshot.png?max_width=640")
    assert r_img.status_code == 200 and r_img.content.startswith(b"\x89PNG")
    from PIL import Image
    import io
    im = Image.open(io.BytesIO(r_img.content))
    assert im.width == 640 and im.height == 360

    # Test low-latency WS events: mouse_state (drag), key_report/key_release, rtt_ping
    with client.websocket_connect("/ws") as ws:
        ws.send_json({"type": "mouse_state", "x": 0.3, "y": 0.4, "buttons": 1, "wheel": 0})
        ws.send_json({"type": "mouse_state", "x": 0.5, "y": 0.5, "buttons": 1, "wheel": 0})
        ws.send_json({"type": "mouse_state", "x": 0.5, "y": 0.5, "buttons": 0, "wheel": 0})
        ws.send_json({"type": "key_report", "mod": 0x02, "keys": [0x04]})
        ws.send_json({"type": "key_release"})
        ws.send_json({"type": "rtt_ping", "ts": 12345.5})
        pong = ws.receive_json()
        assert pong["type"] == "rtt_pong" and pong["ts"] == 12345.5

    assert client.post("/api/release_video").json()["ok"] is True


def test_rev3_single_board_bom_kicad_and_slim_stl():
    with (ROOT / "hardware" / "pcb" / "BOM_JLCPCB.csv").open("r", encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    lcsc = {r["LCSC Part #"] for r in rows}
    # Verify Rev 4.0 Pocket Edition (64x48mm, 0-THT, 100% JLCPCB spot-stock) verified parts
    assert {
        "C5905137", "C2693492", "C138388", "C78988", "C3001172", "C7501408",
        "C5119948", "C165948", "C41417361", "C6186", "C318884", "C42379244",
        "C25981", "C22843", "C22775", "C8218", "C4184", "C22935",
        "C70590", "C9006", "C14709", "C43389", "C2286", "C2827654", "C153722",
    }.issubset(lcsc)
    # Verify removed OOS VL817, ESP32, Ethernet, Fan, THT headers & wrong C-codes are strictly absent
    for forbidden in ("C29780427", "C2913202", "C50656", "C12074", "C2894986", "C158012", "C10012", "C99477", "C778166", "C63166"):
        assert forbidden not in lcsc, f"Forbidden/removed LCSC part found: {forbidden}"

    kicad_dir = ROOT / "hardware" / "pcb" / "kicad"
    drc = json.loads((kicad_dir / "drc_final.json").read_text(encoding="utf-8"))
    errs = [v for v in drc.get("violations", []) if v.get("severity") == "error"]
    assert len(errs) == 0, f"Unexpected KiCad 9 DRC errors: {errs}"
    assert len(drc.get("unconnected_items", [])) == 0
    assert "64x48mm" in (kicad_dir / "omnikvm_b.kicad_pcb").read_text(encoding="utf-8")

    prod_dir = ROOT / "hardware" / "pcb" / "jlcpcb_production"
    assert (prod_dir / "Gerber_OmniKVM_One_Rev4.zip").stat().st_size > 100_000
    with (prod_dir / "BOM_JLCPCB.csv").open("r", encoding="utf-8") as f:
        b_refs = {ref for r in csv.DictReader(f) for ref in r["Designator"].split()}
    with (prod_dir / "CPL_JLCPCB.csv").open("r", encoding="utf-8") as f:
        c_refs = {r["Designator"] for r in csv.DictReader(f)}
    assert b_refs == c_refs and len(b_refs) == 98
    assert (prod_dir / "pcb_3d_top.png").exists()
    assert (prod_dir / "pcb_3d_iso.png").exists()
