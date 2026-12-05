#!/usr/bin/env python3
"""Apply native engine extensions without resetting vendored checkouts."""
from pathlib import Path
import subprocess
ROOT = Path(__file__).resolve().parents[2]

def apply_patches():
    for patch in sorted((ROOT/'apps/browser/patches').glob('*.patch')):
        package = patch.name.split('-', 1)[0]
        command = ['git', '-C', str(ROOT/'third_party'/package), 'apply']
        if subprocess.run([*command, '--reverse', '--check', str(patch)], capture_output=True).returncode == 0:
            continue
        check = subprocess.run([*command, '--check', str(patch)], capture_output=True, text=True)
        if check.returncode:
            raise SystemExit(f'{patch.name}: checkout diverges; left unchanged.\n{check.stderr}')
        subprocess.run([*command, str(patch)], check=True)

if __name__ == '__main__':
    apply_patches()
