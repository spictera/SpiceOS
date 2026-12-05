#!/usr/bin/env python3
"""Verify the native rendering fixture's geometry in Chromium."""
import argparse,json,subprocess,tempfile
from pathlib import Path
from browser_test_servers import BrowserServers
ROOT=Path(__file__).resolve().parent.parent
parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--no-sandbox',action='store_true');args=parser.parse_args()
with tempfile.TemporaryDirectory(prefix='native-render-reference-') as directory:
    fixtures=BrowserServers(Path(directory))
    try:
        command=['node',str(ROOT/'tools/browser_chromium_reference.mjs'),'--url','http://127.0.0.1:'+str(fixtures.http)+'/render-engine','--out',directory,'--width','526','--height','264','--settle','0']
        if args.no_sandbox:command.append('--no-sandbox')
        subprocess.run(command,check=True)
        snapshot=json.loads((Path(directory)/'layout.json').read_text());nodes={n['id']:n for n in snapshot['elements'] if n['id']}
        assert nodes['one']['rect']['width']==100 and nodes['two']['rect']['width']==210
        assert nodes['two']['rect']['x']-nodes['one']['rect']['x']==110
        assert nodes['span']['rect']['y']-nodes['one']['rect']['y']==50 and nodes['span']['rect']['width']==320
        assert nodes['one']['before']['display']=='block' and nodes['one']['before']['width']=='30px'
        assert nodes['span']['after']['content']=='"Generated"'
        assert abs(nodes['probe']['rect']['width']-112)<2 and nodes['probe']['rect']['height']==36,nodes['probe']
        assert any(f['family']=='Fixture' and f['status']=='loaded' for f in snapshot['fonts']),snapshot['fonts']
    finally:
        fixtures.close()
print('PASS: Chromium reference agrees on grid tracks/gaps/spans, generated boxes, downloaded font and text width')
