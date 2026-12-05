#!/usr/bin/env python3
"""Create the FAT USB image read by the QEMU installer firmware."""

import argparse
from pathlib import Path
import subprocess
from tempfile import NamedTemporaryFile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kernel", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--mcopy", default="mcopy")
    args = parser.parse_args()
    if args.kernel.resolve() == args.output.resolve():
        parser.error("the USB image and kernel must be separate files")
    temporary = None
    try:
        with NamedTemporaryFile(dir=args.output.parent, delete=False) as image:
            temporary = Path(image.name)
            megabytes = (args.kernel.stat().st_size + (1 << 20) - 1) // (1 << 20)
            image.truncate(max(64, megabytes + 32) << 20)
        subprocess.run(["mkfs.fat", "-n", "SPICEOS_SETUP", temporary], check=True)
        subprocess.run([args.mcopy, "-i", temporary, args.kernel, "::INSTALL.ELF"], check=True)
        temporary.replace(args.output)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
