#!/usr/bin/env python3
"""Exercise the native MP3 adapter with ASan/UBSan and generated audio."""
from pathlib import Path
import os,subprocess,tempfile
ROOT=Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix='spiceos-mp3-test-') as directory:
    work=Path(directory);files=[]
    for rate,channels,mode in [(44100,2,'cbr'),(48000,1,'vbr'),(22050,2,'vbr')]:
        file=work/f'{rate}-{"mono" if channels==1 else "stereo"}.mp3'
        subprocess.run(['ffmpeg','-nostdin','-hide_banner','-loglevel','error','-f','lavfi','-i',f'sine=frequency=440:duration=1:sample_rate={rate}','-ac',str(channels),'-c:a','libmp3lame',*(['-b:a','128k'] if mode=='cbr' else ['-q:a','4']),str(file)],check=True)
        files.append(str(file))
    executable=work/'test'
    subprocess.run(['cc','-iquote',str(ROOT),'-fsanitize=address,undefined','-g','-O1',str(ROOT/'apps/mp3player/decoder.c'),str(ROOT/'apps/mp3player/tests/decoder_test.c'),'-o',str(executable)],check=True)
    env=os.environ.copy();env['ASAN_OPTIONS']='detect_leaks=0';env['UBSAN_OPTIONS']='halt_on_error=1'
    subprocess.run([str(executable),*files],check=True,env=env)
