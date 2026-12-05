#!/usr/bin/env python3
"""Embed the guest DOM bootstrap without C trigraph ambiguities."""
from pathlib import Path
import json
root=Path(__file__).resolve().parent
text=(root/'dom_bootstrap.js').read_text()
(root/'dom_bootstrap.h').write_text('/* Generated from dom_bootstrap.js. */\nconst char BrowserDOMBootstrap[]=\n'+''.join(json.dumps(line).replace('?',r'\?')+'\n' for line in text.splitlines(True))+';\n')
