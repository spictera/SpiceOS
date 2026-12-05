#!/usr/bin/env python3
"""Generate an original four-channel ProTracker tune for playback tests/demos."""
import math,struct
from pathlib import Path
def module(title='SPICEOS MOD demo',loop=True,offset=32):
 data=bytearray(1084+1024+128)
 data[:20]=title.encode()[:20].ljust(20,b' ')
 data[20:42]=b'SPICEOS sine wave'.ljust(22,b' ')
 struct.pack_into('>H',data,42,64);data[45]=48
 struct.pack_into('>HH',data,46,offset//2,(128-offset)//2)
 data[950]=1;data[951]=127;data[1080:1084]=b'M.K.'
 for row in range(0,64,8):
  for channel,period in enumerate([428,339,285,856]):
   start=1084+(row*4+channel)*4
   data[start:start+4]=bytes([(period>>8)&15,period&255,0x10,0])
 if loop:data[1084+(63*4)*4+2:1084+(63*4)*4+4]=bytes([11,0])
 for i in range(128):data[2108+i]=round(90*math.sin(2*math.pi*i/32))&255
 return bytes(data)
if __name__=='__main__':
 import argparse
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('output',type=Path);p.add_argument('--title',default='SPICEOS MOD demo');a=p.parse_args();a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_bytes(module(a.title))
