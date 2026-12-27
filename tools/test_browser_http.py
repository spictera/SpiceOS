#!/usr/bin/env python3
"""Test the browser's bounded HTTP parser with fragmented fake transport I/O."""
from pathlib import Path
import os
import gzip
import zlib
import struct
import json
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix='browser-http-') as directory:
    exe=Path(directory)/'test'
    def cbytes(name,data):
        return 'static const unsigned char '+name+'[]={'+','.join(map(str,data))+'};\n'
    text=b'<h1>Gzip page</h1><p>Decoded correctly.</p>'
    def compress(data,level=6,strategy=zlib.Z_DEFAULT_STRATEGY):
        compressor=zlib.compressobj(level,zlib.DEFLATED,31,8,strategy)
        return compressor.compress(data)+compressor.flush()
    extra=b'XY';name=b'page.html\0';comment=b'fixture\0'
    header=b'\x1f\x8b\x08\x1e'+bytes(6)+struct.pack('<H',len(extra))+extra+name+comment
    header+=struct.pack('<H',zlib.crc32(header)&65535)
    compressor=zlib.compressobj(wbits=-15)
    optional=header+compressor.compress(text)+compressor.flush()+struct.pack('<II',zlib.crc32(text),len(text))
    assert (compress(text,0)[10]>>1)&3==0
    assert (compress(text,strategy=zlib.Z_FIXED)[10]>>1)&3==1
    assert (compress(text*120)[10]>>1)&3==2
    fixtures=cbytes('gzip_optional',optional)
    cases=[]
    data_cases=[('stored',compress(text,0),text,0),('fixed',compress(text,strategy=zlib.Z_FIXED),text,0),
                ('dynamic',compress(text*120),text*120,0),('optional',optional,text,0),
                ('concatenated',compress(text)+compress(text),text*2,0),('empty',compress(b''),b'',0),
                ('exact_limit',compress(b'x'*32768),b'x'*32768,0),('expansion_limit',compress(b'x'*32769),None,-23),
                ('bad_size',compress(text)[:-4]+b'xxxx',None,-29),
                ('short_trailer',compress(text)[:-1],None,-29),
                ('bad_header_crc',optional[:4]+b'Z'+optional[5:],None,-29),
                ('bad_crc',compress(text)[:-8]+b'xxxx'+compress(text)[-4:],None,-29)]
    for index,(label,payload,decoded,error) in enumerate(data_cases):
        for framing in ('length', 'chunked', 'close'):
            tag='gzip_'+str(index)+'_'+framing
            headers=b'HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Encoding: gzip\r\n'
            if framing == 'chunked':
                wire=headers+b'Transfer-Encoding: chunked\r\n\r\n'
                for start in range(0,len(payload),11):
                    part=payload[start:start+11];wire+=('%x\r\n'%len(part)).encode()+part+b'\r\n'
                wire+=b'0\r\n\r\n'
            elif framing == 'close':wire=headers+b'\r\n'+payload
            else:wire=headers+('Content-Length: %d\r\n\r\n'%len(payload)).encode()+payload
            fixtures+=cbytes(tag,wire)
            expected='NULL'
            if decoded is not None:
                expected=tag+'_text';fixtures+=cbytes(expected,decoded or b'\0')
            cases.append('{"'+label+'",'+tag+',sizeof('+tag+'),'+str(error)+','+str(len(decoded) if decoded is not None else 0)+','+expected+'},')
    fixtures+='typedef struct {const char *name;const unsigned char *wire;size_t size;int expected;size_t decoded;const unsigned char *text;} GzipHttpCase;\nstatic const GzipHttpCase gzip_http_cases[]={\n'+'\n'.join(cases)+'\n};\n'
    (Path(directory)/'gzip_fixtures.h').write_text(fixtures)
    env=os.environ.copy();env['ASAN_OPTIONS']='detect_leaks=0'
    port=ROOT/'apps/browser/webkit/port/resources'
    for decoder,http,decoder_source,flags,libs in [
        (ROOT/'third_party/uzlib/src',ROOT/'apps/browser/http.c',ROOT/'apps/browser/gzip.c',[],[]),
        (port,port/'SpiceOSHttp.c',port/'SpiceOSGzip.c',['-DTEST_WEBCORE_HTTP'],['-lz']),
    ]:
        subprocess.run(['cc','-fsanitize=address,undefined','-g','-DUZLIB_CONF_PARANOID_CHECKS=1',*flags,
                        '-I'+str(decoder),'-I'+directory,str(http),str(decoder_source),
                        *([] if libs else [str(decoder/'tinflate.c'),str(decoder/'crc32.c'),str(decoder/'adler32.c')]),
                        str(ROOT/'apps/browser/tests/http_test.c'),*libs,'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True,env=env)
