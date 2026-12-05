#!/usr/bin/env python3
"""Embed the reviewed CA subset without network access."""
from pathlib import Path
import json
base=Path(__file__).resolve().parent
text=(base/'roots.pem').read_text()
(base/'roots.h').write_text('/* Generated from roots.pem; Mozilla certificate data, MPL-2.0. */\nstatic const char browser_roots[]=\n'+''.join(json.dumps(line+'\n')+'\n' for line in text.splitlines())+';\n')
