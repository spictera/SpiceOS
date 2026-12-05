from pathlib import Path
import os, subprocess, shutil
root = (str(Path(__file__).resolve().parents[2]) + '')
patches = os.path.join(root, 'apps/browser/webkit/patches')
overlay_src = os.path.join(root, 'build/runtime/newlib-purecap/webkit-runtime/overlay/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
upstream = os.path.join(root, 'WebKit/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')

# Simulate patch application to verify
tmp = '/tmp/patchtest'
shutil.rmtree(tmp, ignore_errors=True)
os.makedirs(tmp + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
r = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i',
                    patches + '/spiceos-offset-table-emitter.patch'],
                   cwd=tmp, capture_output=True, text=True)
print(r.stdout)
print(r.stderr)
