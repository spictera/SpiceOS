#!/usr/bin/env python3
"""Check the native custom-property fixture's expected values in Chromium."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile
from urllib.parse import quote
ROOT=Path(__file__).resolve().parent.parent
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--chrome',default='google-chrome')
parser.add_argument('--no-sandbox',action='store_true')
args=parser.parse_args()
html=(ROOT/'apps/browser/tests/variables.html').read_text()
for width in (500,700):
    with tempfile.TemporaryDirectory(prefix='browser-variables-reference-') as directory:
        command=['node',str(ROOT/'tools/browser_chromium_reference.mjs'),'--url','data:text/html,'+quote(html),'--out',directory,'--width',str(width),'--height','300','--settle','0','--chrome',args.chrome]
        if args.no_sandbox:command.append('--no-sandbox')
        subprocess.run(command,check=True)
        nodes={n['id']:n for n in json.loads((Path(directory)/'layout.json').read_text())['elements'] if n['id']}
        expected={'uppercase':(0,0,255),'normal':(0,128,0),'priority':(255,0,0),'inline':(0,0,255),'nested':(0,0,255),'invalid':(171,205,239),'bad':(171,205,239),'cycle':(0,0,255),'fallbackcycle':(255,0,0),'initial':(0,0,255),'inherit':(0,128,0),'order':(255,0,0),'reverse':(0,0,255) if width==700 else (18,52,86)}
        for name,color in expected.items():
            assert nodes[name]['style']['color']=='rgb(%d, %d, %d)'%color,(name,nodes[name]['style']['color'],color)
        assert nodes['normal']['style']['width']=='72px'
        assert nodes['normal']['style']['display']==('block' if width==700 else 'flex')
        assert nodes['nested']['style']['marginLeft']=='4px'
print('PASS: Chromium agrees on custom-property cascade, inheritance, media, fallback, cycles and invalid values')
