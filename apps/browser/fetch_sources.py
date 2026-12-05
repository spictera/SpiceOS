#!/usr/bin/env python3
"""Fetch pinned NetSurf sources and apply the native engine extensions safely."""
from pathlib import Path
import json
import subprocess
import hashlib,io,tarfile,urllib.request
ROOT=Path(__file__).resolve().parents[2]
for item in json.loads((ROOT/'apps/browser/sources.lock.json').read_text()):
    path=ROOT/'third_party'/item['name']
    if not path.exists():
        path.mkdir(parents=True)
        subprocess.run(['git','init',str(path)],check=True)
        subprocess.run(['git','-C',str(path),'fetch','--depth','1',item['url'],item['commit']],check=True)
        subprocess.run(['git','-C',str(path),'checkout','--detach','FETCH_HEAD'],check=True)
    actual=subprocess.check_output(['git','-C',str(path),'rev-parse','HEAD'],text=True).strip()
    if actual!=item['commit']:
        raise SystemExit(f"{path} is at {actual}; expected {item['commit']}. Existing checkout left unchanged.")
    generated=item.get('generated')
    if generated and any(not (path/'lib'/name).exists() for name in generated['files']):
        data=urllib.request.urlopen(generated['url'],timeout=60).read()
        if hashlib.sha256(data).hexdigest()!=generated['sha256']:
            raise SystemExit('Generated Unicode table archive checksum mismatch')
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            for name in generated['files']:
                (path/'lib'/name).write_bytes(archive.extractfile(generated['prefix']+name).read())
    print(item['name']+': '+actual)

from apply_patches import apply_patches
apply_patches()
