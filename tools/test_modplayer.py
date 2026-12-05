#!/usr/bin/env python3
"""Native MOD decoding and relocatable program validation under ASan/UBSan."""
from pathlib import Path
import os,subprocess,tempfile
from generate_mod_fixture import module
ROOT=Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix='modplayer-test-') as directory:
 path=Path(directory);(path/'demo.mod').write_bytes(module())
 subprocess.run(['cc','-iquote',str(ROOT),'-fsanitize=address,undefined','-g','-O1',str(ROOT/'apps/modplayer/decoder.c'),str(ROOT/'apps/modplayer/tests/decoder_test.c'),'-o',str(path/'test')],check=True)
 env=os.environ.copy();env['ASAN_OPTIONS']='detect_leaks=0';env['UBSAN_OPTIONS']='halt_on_error=1'
 subprocess.run([str(path/'test'),str(path/'demo.mod')],check=True,env=env)
