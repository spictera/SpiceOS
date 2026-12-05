#!/usr/bin/env python3
"""Test physical US/Swedish input translation with host ASan/UBSan."""
from pathlib import Path
import os
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix='keymap-') as directory:
    executable=Path(directory)/'keymap-test'
    subprocess.run(['cc','-fsanitize=address,undefined','-g',str(ROOT/'libraries/keymap/keymap.c'),str(ROOT/'libraries/keymap/tests/keymap_test.c'),'-o',str(executable)],check=True)
    env=os.environ.copy();env['ASAN_OPTIONS']='detect_leaks=0'
    subprocess.run([str(executable)],check=True,env=env)
