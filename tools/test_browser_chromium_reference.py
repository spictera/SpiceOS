#!/usr/bin/env python3
"""Check the Chromium reference recorder against a deterministic local document."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile
from urllib.parse import quote

ROOT = Path(__file__).resolve().parent.parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--chrome', default='google-chrome')
parser.add_argument('--no-sandbox', action='store_true')
args = parser.parse_args()
html = '''<!doctype html><style>
body{margin:0}:root{--accent:rgb(12,34,56)}
#grid{display:grid;grid-template-columns:100px 100px;gap:10px}
#first{color:var(--accent)}#first::before{content:"Reference"}
#stretch{display:flex;flex-direction:column;width:160px}#flexitem{display:inline;height:12px}
#row{display:flex;gap:8px}#rfirst,#rsecond{display:inline;width:70px;height:40px}
</style><div id="grid"><div id="first">One</div><div id="second">Two</div></div>
<div id="stretch"><span id="flexitem"></span></div>
<div id="row"><span id="rfirst">One</span> \n <span id="rsecond">Two</span></div>'''
with tempfile.TemporaryDirectory(prefix='chromium-reference-test-') as directory:
    command = ['node', str(ROOT/'tools/browser_chromium_reference.mjs'),
               '--url', 'data:text/html,'+quote(html), '--out', directory,
               '--chrome', args.chrome, '--width', '320', '--height', '200', '--settle', '0']
    if args.no_sandbox:
        command.append('--no-sandbox')
    subprocess.run(command, check=True)
    snapshot = json.loads((Path(directory)/'layout.json').read_text())
    nodes = {node['id']: node for node in snapshot['elements'] if node['id']}
    assert snapshot['viewport']['width'] == snapshot['viewport']['clientWidth'] == 320
    assert snapshot['viewport']['height'] == 200
    assert nodes['first']['style']['color'] == 'rgb(12, 34, 56)'
    assert nodes['second']['rect']['x'] == 110
    assert nodes['first']['before']['content'] == '"Reference"'
    assert nodes['flexitem']['style']['display'] == 'block'
    assert nodes['flexitem']['rect']['width'] == 160
    assert nodes['rsecond']['rect']['x']-nodes['rfirst']['rect']['x'] == 78
    assert (Path(directory)/'screenshot.png').read_bytes().startswith(b'\x89PNG\r\n\x1a\n')
    assert 'id="grid"' in (Path(directory)/'document.html').read_text()
print('PASS: exact viewport, custom-property values, grid geometry, generated content and capture artifacts')
