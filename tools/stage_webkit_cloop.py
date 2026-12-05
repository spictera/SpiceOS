#!/usr/bin/env python3
'''Stage the C-loop Ruby backend without modifying the WebKit checkout.'''
import subprocess
from pathlib import Path

def stage_cloop(source, destination):
    from build_webkit_runtime import REVISION
    relative = 'Source/JavaScriptCore/offlineasm/cloop.rb'
    original = source / relative
    pinned = subprocess.check_output(['git', '-C', str(source), 'show', f'{REVISION}:{relative}'])
    if original.read_bytes() != pinned:
        raise RuntimeError('cloop.rb differs from pinned WebKit revision')
    patch = Path(__file__).resolve().parent.parent / 'apps/browser/webkit/patches/purecap-cloop-index-scale.patch'
    # patch writes to stdout only; neither the checkout nor an existing staged
    # source file is changed by this operation.
    result = subprocess.run(['patch', '--batch', '--silent', '-o', '-', str(original)],
                            input=patch.read_bytes(), capture_output=True, check=True)
    destination.mkdir(parents=True, exist_ok=True)
    staged = destination / 'cloop.rb'
    staged.write_bytes(result.stdout)
    return staged, patch
