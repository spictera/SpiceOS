#!/usr/bin/env python3
"""Build CHERI QEMU's M-mode installation firmware from an upstream U-Boot archive."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
from tempfile import TemporaryDirectory

OVERLAY = Path(__file__).resolve().parents[1] / "installer" / "uboot" / "spiceosload.c"
BOOT_COMMAND = (
    "if usb start; then if fatload usb 0:0 0x88000000 INSTALL.ELF; "
    "then usb stop; spiceosgo 0x88000000; fi; fi; "
    "virtio scan; if spiceosload 0x88000000; then spiceosgo 0x88000000; fi"
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="upstream U-Boot v2025.10 source archive")
    parser.add_argument("output", type=Path)
    parser.add_argument("--llvm-bin", type=Path, required=True)
    parser.add_argument("--objcopy", default=shutil.which("llvm-objcopy-21") or
                        shutil.which("riscv64-linux-gnu-objcopy"))
    parser.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    args = parser.parse_args()
    with TemporaryDirectory(prefix="spiceos-uboot-") as directory:
        workspace = Path(directory)
        with tarfile.open(args.archive) as source:
            source.extractall(workspace, filter="data")
        sources = list(workspace.glob("u-boot-*/configs/qemu-riscv64_defconfig"))
        if len(sources) != 1:
            parser.error("archive must contain one U-Boot source tree")
        root = sources[0].parents[1]
        shutil.copyfile(OVERLAY, root / "cmd" / OVERLAY.name)
        with (root / "cmd" / "Makefile").open("a") as commands:
            commands.write("\nobj-y += spiceosload.o\n")
        with (root / "lib" / "zlib" / "Makefile").open("a") as zlib:
            zlib.write("\nCFLAGS_zlib.o += -Wno-error=deprecated-non-prototype\n")
        subprocess.run(["make", "qemu-riscv64_defconfig"], cwd=root, check=True)
        config = ["scripts/config", "--file", ".config"]
        for option in ("USB", "USB_XHCI_HCD", "USB_XHCI_PCI", "USB_STORAGE", "CMD_USB",
                       "CMD_ELF", "USE_BOOTCOMMAND"):
            config += ["--enable", option]
        # QEMU starts every hart in its device tree. An early availability
        # mask can omit a hart before U-Boot sends its relocation IPI.
        config += ["--disable", "AVAILABLE_HARTS"]
        config += ["--set-val", "BOOTDELAY", "1", "--set-str", "BOOTCOMMAND", BOOT_COMMAND]
        subprocess.run(config, cwd=root, check=True)
        build = ["make", f"-j{args.jobs}", "CC=clang --target=riscv64-linux-gnu",
                 "LD=ld.lld", "KCFLAGS=-fintegrated-as", "KAFLAGS=-fintegrated-as"]
        for tool in ("ar", "nm", "objdump", "readelf", "strip"):
            build.append(f"{tool.upper()}={args.llvm_bin.resolve() / ('llvm-' + tool)}")
        objcopy = args.objcopy or args.llvm_bin.resolve() / "llvm-objcopy"
        build.append(f"OBJCOPY={objcopy}")
        subprocess.run(build + ["u-boot.bin"], cwd=root, check=True)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(root / "u-boot.bin", args.output)


if __name__ == "__main__":
    main()
