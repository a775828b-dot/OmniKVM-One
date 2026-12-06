"""Build script for OmniKVM-One Rev 4.0 CH32V203C8T6 Dual-USB Firmware."""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parents[1]
TOOLS = REPO / ".tools"
SDK = TOOLS / "ch32v20x" / "EVT" / "EXAM"
USBD_DRV = SDK / "USB" / "USBD" / "SimulateCDC" / "User" / "USBLIB" / "USB-Driver"
BUILD_DIR = ROOT / "build"


def find_gcc() -> Path:
    candidates = list((TOOLS / "gcc").rglob("riscv-none-elf-gcc.exe"))
    if candidates:
        return candidates[0]
    found = shutil.which("riscv-none-elf-gcc")
    if found:
        return Path(found)
    raise FileNotFoundError("riscv-none-elf-gcc not found in .tools/gcc or PATH")


def run(cmd: list[str]) -> None:
    print("+", " ".join(cmd))
    res = subprocess.run(cmd, check=False)
    if res.returncode != 0:
        sys.exit(res.returncode)


def main() -> None:
    gcc = find_gcc()
    bin_dir = gcc.parent
    objcopy = bin_dir / "riscv-none-elf-objcopy.exe"
    size_tool = bin_dir / "riscv-none-elf-size.exe"

    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    obj_dir = BUILD_DIR / "obj"
    obj_dir.mkdir(parents=True, exist_ok=True)

    includes = [
        ROOT,
        ROOT / "usb_host",
        ROOT / "usb_target",
        SDK / "SRC" / "Core",
        SDK / "SRC" / "Peripheral" / "inc",
        USBD_DRV / "inc",
    ]

    c_sources = [
        ROOT / "main.c",
        ROOT / "system_ch32v20x.c",
        ROOT / "ch32v20x_it.c",
        # Host A USBD CDC
        ROOT / "usb_host" / "hw_config.c",
        ROOT / "usb_host" / "usb_desc.c",
        ROOT / "usb_host" / "usb_endp.c",
        ROOT / "usb_host" / "usb_istr.c",
        ROOT / "usb_host" / "usb_prop.c",
        ROOT / "usb_host" / "usb_pwr.c",
        # Official WCH USBD Driver
        USBD_DRV / "src" / "usb_core.c",
        USBD_DRV / "src" / "usb_init.c",
        USBD_DRV / "src" / "usb_int.c",
        USBD_DRV / "src" / "usb_mem.c",
        USBD_DRV / "src" / "usb_regs.c",
        USBD_DRV / "src" / "usb_sil.c",
        # Target B USBFS HID
        ROOT / "usb_target" / "usbfs_desc.c",
        ROOT / "usb_target" / "usbfs_hid.c",
        # WCH Core + Minimal Peripherals
        SDK / "SRC" / "Core" / "core_riscv.c",
        SDK / "SRC" / "Peripheral" / "src" / "ch32v20x_rcc.c",
        SDK / "SRC" / "Peripheral" / "src" / "ch32v20x_gpio.c",
        SDK / "SRC" / "Peripheral" / "src" / "ch32v20x_exti.c",
        SDK / "SRC" / "Peripheral" / "src" / "ch32v20x_misc.c",
        SDK / "SRC" / "Peripheral" / "src" / "ch32v20x_tim.c",
    ]

    asm_sources = [
        ROOT / "startup_ch32v20x_D6.S",
    ]

    common_flags = [
        "-march=rv32imac_zicsr_zifencei",
        "-mabi=ilp32",
        "-msmall-data-limit=8",
        "-Os",
        "-ffunction-sections",
        "-fdata-sections",
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-DCH32V20x_D6",
        "-DHSE_VALUE=24000000U",
        "-DDEBUG=0",
    ]
    inc_flags = [f"-I{p}" for p in includes]

    objs: list[Path] = []
    for idx, src in enumerate(asm_sources):
        obj = obj_dir / f"asm_{idx}_{src.stem}.o"
        run([str(gcc), *common_flags, *inc_flags, "-c", str(src), "-o", str(obj)])
        objs.append(obj)

    for idx, src in enumerate(c_sources):
        obj = obj_dir / f"c_{idx}_{src.stem}.o"
        run([str(gcc), *common_flags, "-std=gnu11", *inc_flags, "-c", str(src), "-o", str(obj)])
        objs.append(obj)

    elf = BUILD_DIR / "omnikvm_ch32v203.elf"
    bin_file = BUILD_DIR / "omnikvm_ch32v203.bin"
    hex_file = BUILD_DIR / "omnikvm_ch32v203.hex"
    map_file = BUILD_DIR / "omnikvm_ch32v203.map"
    ld_script = SDK / "SRC" / "Ld" / "Link.ld"

    run([
        str(gcc),
        "-march=rv32imac_zicsr_zifencei",
        "-mabi=ilp32",
        "-nostartfiles",
        "--specs=nano.specs",
        "--specs=nosys.specs",
        "-Wl,--gc-sections",
        f"-Wl,-Map={map_file}",
        "-T", str(ld_script),
        *[str(o) for o in objs],
        "-o", str(elf),
    ])

    run([str(objcopy), "-O", "binary", str(elf), str(bin_file)])
    run([str(objcopy), "-O", "ihex", str(elf), str(hex_file)])
    run([str(size_tool), str(elf)])
    print(f"\nSUCCESS: {bin_file} ({bin_file.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
