from pathlib import Path
"""Make PurecapOffsetTableIncludes.h mirror the extractor's own include list.

The replay emitter appended to LLIntOffsetsExtractor.cpp currently re-includes
the full extractor header set AFTER the translation unit already included them
through a different path (PrivateHeaders vs source tree). Both are real files
with distinct inodes, so #pragma once cannot dedup them -> redefinitions.

Fix: the emitter needs NOTHING from JSC. The offset entries it replays are
already-evaluated literals produced by the layout probe, and asm.rb only scans
raw bytes for magic numbers. So the emitter block is rewritten to:
  - not include PurecapOffsetTableIncludes.h at all
  - emit the literals directly via PurecapOffsetTableEntries.h
and build_webkit_runtime.py stops generating the includes header.
"""
import os, subprocess, shutil

ROOT = (str(Path(__file__).resolve().parents[2]) + '')
patch_path = os.path.join(ROOT, 'apps/browser/webkit/patches/spiceos-offset-table-emitter.patch')

emitter = '''// asm.rb scans the raw bytes of the linked binary for the offlineasm magic
// numbers rather than executing the program. The layout probe already measured
// the purecap frame layout and staged it as PurecapOffsetTableEntries.h with
// literal values, so replaying it needs no JSC headers at all: only the magic
// framing asm.rb greps for.
#if __has_include("PurecapOffsetTableEntries.h")
__attribute__((used)) static const int64_t* const spiceosOffsetTableRef = []() {
    static const int64_t spiceosOffsetTable[] = {
        0x2e43fd66, 0x4379bfba, // OFFSET_HEADER_MAGIC
        0x5c577ac7, 0x0ff5e755, // OFFSET_MAGIC (header entry)
        0, // configuration index
#include "PurecapOffsetTableEntries.h"
    };
    return spiceosOffsetTable;
}();
#endif'''

# Anchor at the tail of the post-chain file ('    return 0;' ... '#endif').
chain = '/tmp/patchchain/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp'
lines = open(chain).read().split('\n')
idx = max(i for i, l in enumerate(lines) if l == '    return 0;')
ctx = lines[idx:idx+6]
print('anchor line (1-based):', idx+1, 'ctx:', [c[:40] for c in ctx])

emitter_lines = emitter.split('\n')
hunk = [f'@@ -{idx+1},{len(ctx)} +{idx+1},{len(ctx)+len(emitter_lines)} @@']
hunk += [' ' + c for c in ctx]
hunk += ['+' + l for l in emitter_lines]
patch = ('--- a/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         '+++ b/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         + '\n'.join(hunk) + '\n')
open(patch_path, 'w').write(patch)
print('patch written')

# Verify against the full patch chain.
tmp = '/tmp/patchverify'
shutil.rmtree(tmp, ignore_errors=True)
os.makedirs(tmp)
shutil.copytree('/tmp/patchchain/Source', tmp + '/Source')
r = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', os.path.abspath(patch_path)],
                   cwd=tmp, capture_output=True, text=True)
print(r.stdout.strip(), r.stderr.strip())
result = open(tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read()
print('emitter count:', result.count('spiceosOffsetTableRef'))
