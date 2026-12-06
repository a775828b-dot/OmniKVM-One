"""
OmniKVM-One Rev 3.0 — One-Click Onboard MS2130 SPI Flash Programmer CLI

Uses the onboard ESP32-S3 + SN74CBTLV3257 bus mux to program the blank W25Q16 SPI Flash
attached to MS2130 directly over Host A's single USB-C cable — ZERO external programmer!

Usage:
  python software/flash_ms2130.py --demo --firmware dummy.bin
  python software/flash_ms2130.py --port COM5 --firmware YuzukiLOHCCPro.bin
"""

from __future__ import annotations
import argparse
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from omnikvm.device import OmniKVMDevice


def flash_ms2130_bytes(device: OmniKVMDevice, fw_bytes: bytes) -> dict:
    if not fw_bytes or len(fw_bytes) > 2 * 1024 * 1024:
        raise ValueError("Invalid MS2130 firmware size (must be 1B .. 2MB)")

    expected_crc = zlib.crc32(fw_bytes) & 0xFFFFFFFF
    begin_res = device.ms_flash_begin()
    if not begin_res.get("ok"):
        raise RuntimeError(f"ms_flash_begin failed: {begin_res}")

    # 1. Erase 4KB sectors covering firmware length
    sector_size = 4096
    for addr in range(0, len(fw_bytes), sector_size):
        r = device.backend.send_command({"cmd": "ms_flash_erase", "addr": addr})
        if not r.get("ok"):
            raise RuntimeError(f"Sector erase failed at 0x{addr:06X}: {r}")

    # 2. Program 256-byte pages
    page_size = 256
    for addr in range(0, len(fw_bytes), page_size):
        chunk = fw_bytes[addr:addr + page_size]
        r = device.backend.send_command({"cmd": "ms_flash_write", "addr": addr, "hex": chunk.hex()})
        if not r.get("ok"):
            raise RuntimeError(f"Page write failed at 0x{addr:06X}: {r}")

    # 3. Hardware readback CRC32 verification
    ver = device.backend.send_command({"cmd": "ms_flash_verify", "len": len(fw_bytes)})
    got_crc = int(ver.get("crc32", "0x0"), 16)
    if not ver.get("ok") or got_crc != expected_crc:
        raise RuntimeError(f"CRC mismatch! expected=0x{expected_crc:08X}, got=0x{got_crc:08X}")

    # 4. Release SPI bus back to MS2130 and power-cycle MS2130 fresh
    end_res = device.ms_flash_end()
    return {
        "ok": True,
        "jedec_id": begin_res.get("jedec_id"),
        "bytes_written": len(fw_bytes),
        "crc32": f"0x{got_crc:08X}",
        "status": end_res,
    }


def main():
    parser = argparse.ArgumentParser(description="Flash onboard W25Q16 MS2130 firmware via ESP32-S3")
    parser.add_argument("--firmware", required=True, help="Path to MS2130 .bin firmware file")
    parser.add_argument("--port", default=None, help="ESP32-S3 serial port (e.g. COM5)")
    parser.add_argument("--demo", action="store_true", help="Run against built-in simulator")
    args = parser.parse_args()

    fw_bytes = Path(args.firmware).read_bytes()
    dev = OmniKVMDevice.create(demo=args.demo or (args.port is None), port=args.port)
    result = flash_ms2130_bytes(dev, fw_bytes)
    print(f"MS2130 Flash SUCCESS: {result}")


if __name__ == "__main__":
    main()
