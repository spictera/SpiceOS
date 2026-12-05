#!/usr/bin/env python3
"""Native FreeType font loading/rasterization under ASan and UBSan."""
from pathlib import Path
import os,subprocess,tempfile,struct,zlib
from concurrent.futures import ThreadPoolExecutor
ROOT=Path(__file__).resolve().parent.parent
FT_SOURCES='base/ftbase.c base/ftinit.c base/ftdebug.c base/ftglyph.c base/ftbitmap.c base/ftmm.c base/ftfstype.c truetype/truetype.c sfnt/sfnt.c cff/cff.c psaux/psaux.c pshinter/pshinter.c psnames/psnames.c smooth/smooth.c gzip/ftgzip.c'.split()
def woff(data):
    count=struct.unpack_from('>H',data,4)[0];directory=[];tables=bytearray();offset=44+20*count
    for i in range(count):
        tag,checksum,start,length=struct.unpack_from('>4sIII',data,12+16*i)
        raw=data[start:start+length];compressed=zlib.compress(raw)
        if len(compressed)>=len(raw):compressed=raw
        directory.append(struct.pack('>4sIIII',tag,offset,len(compressed),length,checksum))
        tables+=compressed;pad=(-len(compressed))%4;tables+=bytes(pad);offset+=len(compressed)+pad
    header=struct.pack('>4s4sIHHIHHIIIII',b'wOFF',data[:4],offset,count,0,len(data),1,0,0,0,0,0,0)
    return header+b''.join(directory)+tables
with tempfile.TemporaryDirectory(prefix='browser-fonts-') as temporary:
    work=Path(temporary);font=ROOT/'assets/fonts/DejaVuSans.ttf';(work/'fixture.woff').write_bytes(woff(font.read_bytes()))
    (work/'fixture.woff2').write_bytes((ROOT/'apps/browser/tests/fixtures/dejavu-sans.woff2').read_bytes())
    sources=[ROOT/'third_party/fribidi/lib'/s for s in 'fribidi-bidi.c fribidi-bidi-types.c fribidi-brackets.c fribidi-mirroring.c fribidi-run.c'.split()]+[ROOT/'third_party/freetype/src'/s for s in FT_SOURCES]+[ROOT/'apps/browser/freetype/system.c',ROOT/'apps/browser/font_engine.c',ROOT/'apps/browser/tests/font_test.c']+list((ROOT/'third_party/brotli/c/common').glob('*.c'))+list((ROOT/'third_party/brotli/c/dec').glob('*.c'))
    flags=['-I'+str(ROOT/'apps/browser/fribidi'),'-I'+str(ROOT/'third_party/fribidi/lib'),'-DHAVE_STDLIB_H=1','-DHAVE_STRING_H=1','-DSTDC_HEADERS=1','-iquote',str(ROOT),'-I'+str(ROOT/'third_party/freetype/include'),'-I'+str(ROOT/'third_party/brotli/c/include'),'-DBROTLI_BUILD_PORTABLE','-DFT2_BUILD_LIBRARY','-DFT_CONFIG_MODULES_H="apps/browser/freetype/modules.h"','-DFT_CONFIG_OPTIONS_H="apps/browser/freetype/options.h"','-DFT_CONFIG_STANDARD_LIBRARY_H="apps/browser/freetype/stdlib.h"','-g','-O1','-fsanitize=address,undefined']
    def compile_one(item):
        index,source=item;obj=work/(str(index)+'.o');subprocess.run(['cc',*flags,'-c',str(source),'-o',str(obj)],check=True);return str(obj)
    with ThreadPoolExecutor(max_workers=4) as pool:objects=list(pool.map(compile_one,enumerate(sources)))
    hb=work/'harfbuzz.o'
    subprocess.run(['c++','-DHB_TINY','-fno-exceptions','-fno-rtti','-std=c++17','-O1','-g','-fsanitize=address,undefined','-c',str(ROOT/'third_party/harfbuzz/src/harfbuzz.cc'),'-o',str(hb)],check=True)
    objects.append(str(hb))
    executable=work/'test';subprocess.run(['c++','-fsanitize=address,undefined',*objects,'-o',str(executable)],check=True)
    env=os.environ.copy();env.update(ASAN_OPTIONS='detect_leaks=0',UBSAN_OPTIONS='halt_on_error=1')
    subprocess.run([str(executable),str(font),str(work/'fixture.woff'),str(work/'fixture.woff2')],env=env,check=True)
