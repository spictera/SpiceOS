#!/usr/bin/env python3
"""Exercise the vendored image decoders and browser adapter under ASan/UBSan."""
from pathlib import Path
import os,subprocess,tempfile,sys
ROOT=Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix='browser-images-') as directory:
    exe=Path(directory)/'test'
    flags=['-fsanitize=address,undefined','-g','-DLV_CONF_INCLUDE_SIMPLE','-DLV_USE_LODEPNG=1',
           '-Dlv_draw_buf_create_ex=BrowserPngBufferCreate','-Dlv_draw_buf_destroy=BrowserPngBufferDestroy','-DLODEPNG_NO_COMPILE_ENCODER','-DLODEPNG_NO_COMPILE_DISK','-DLODEPNG_NO_COMPILE_ALLOCATORS',
           '-DLODEPNG_NO_COMPILE_ERROR_TEXT','-DLODEPNG_NO_COMPILE_ANCILLARY_CHUNKS',
           '-I'+str(ROOT/'workbench/include'),'-I'+str(ROOT/'third_party/lvgl')]
    sources=['apps/browser/image.c','apps/browser/tests/image_test.c','apps/browser/tests/image_host.c','third_party/lvgl/src/libs/lodepng/lodepng.c','apps/browser/jpeg.c']
    subprocess.run(['cc',*flags,*[str(ROOT/p) for p in sources],'-o',str(exe)],check=True)
    env=os.environ.copy();env['ASAN_OPTIONS']='detect_leaks=0';env['UBSAN_OPTIONS']='halt_on_error=1'
    subprocess.run([str(exe),*(sys.argv[1:] or [str(ROOT/'apps/browser/tests/fixtures'/name) for name in ['test.png','test.jpg','large.png','16bit.png','progressive.jpg']])],check=True,env=env)
