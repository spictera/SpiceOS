#!/usr/bin/env python3
"""Fetch pinned browser sources and stage generated upstream tables."""

import argparse
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile
import urllib.request

from apply_patches import apply_patches

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from checkout_dependency import checkout


def stage_tables(path, generated):
    if not generated or all((path / "lib" / name).is_file() for name in generated["files"]):
        return
    with urllib.request.urlopen(generated["url"], timeout=60) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != generated["sha256"]:
        raise SystemExit("Generated Unicode table archive checksum mismatch")
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        for name in generated["files"]:
            target = path / "lib" / name
            if not target.exists():
                with archive.extractfile(generated["prefix"] + name) as source:
                    target.write_bytes(source.read())


def main():
    sources = json.loads((ROOT / "apps/browser/sources.lock.json").read_text())
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("names", nargs="*", choices=[item["name"] for item in sources])
    args = parser.parse_args()
    for item in sources:
        name = item["name"]
        if args.names and name not in args.names:
            continue
        path = ROOT / "third_party" / name
        generated = item.get("generated")
        checkout(path, item["url"], item["commit"], lambda tree: stage_tables(tree, generated))
        actual = subprocess.check_output(["git", "-C", str(path), "rev-parse", "HEAD"], text=True).strip()
        if actual != item["commit"]:
            raise SystemExit(f"{path} is at {actual}; expected {item['commit']}. Existing checkout left unchanged.")
        stage_tables(path, generated)
        print(f"{name}: {actual}")
    if not args.names:
        apply_patches()


if __name__ == "__main__":
    main()
