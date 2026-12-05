#!/usr/bin/env python3
"""Stage the pinned WAMR source from the official release archive."""
import hashlib
import os
from pathlib import Path
import sys
import tarfile
import tempfile
import urllib.request

VERSION = "WAMR-2.4.4"
SHA256 = "03ad51037f06235577b765ee042a462326d8919300107af4546719c35525b298"
URL = f"https://codeload.github.com/bytecodealliance/wasm-micro-runtime/tar.gz/refs/tags/{VERSION}"


def main():
    archive, dest = map(Path, sys.argv[1:])
    archive.parent.mkdir(parents=True, exist_ok=True)
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not archive.exists():
        with urllib.request.urlopen(URL, timeout=60) as response:
            data = response.read()
        if hashlib.sha256(data).hexdigest() != SHA256:
            raise SystemExit("WAMR archive checksum mismatch")
        with tempfile.NamedTemporaryFile(dir=archive.parent, delete=False) as stream:
            stream.write(data)
        os.replace(stream.name, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        raise SystemExit("WAMR archive checksum mismatch")
    if (dest / ".version").exists() and (dest / ".version").read_text() == VERSION:
        return
    with tempfile.TemporaryDirectory(dir=dest.parent) as staging:
        with tarfile.open(archive) as source:
            source.extractall(staging, filter="data")
        tree, = Path(staging).iterdir()
        (tree / ".version").write_text(VERSION)
        tree.rename(dest)


if __name__ == "__main__":
    main()
