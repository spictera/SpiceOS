from pathlib import Path
import os, subprocess, shutil

root = (str(Path(__file__).resolve().parents[2]) + '')
patch_path = os.path.join(root, 'apps/browser/webkit/patches/spiceos-offset-table-emitter.patch')
upstream = os.path.join(root, 'WebKit/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
layout_patch = os.path.join(root, 'apps/browser/webkit/patches/purecap-jsc-llint-layout-extractor.patch')

lines = open(upstream).read().split('\n')
# The layout-extractor patch inserts the experiment branch right after the license
# comment (upstream line 23-ish) and adds '#endif' at end. The experiment branch is
# BEFORE everything; its "} // namespace JSC\n#endif\n#else" lands after insertion.
# Offsets: layout patch hunk1 inserts at line 26 (+58 lines), so upstream line 24 -> patched 24+58?
# Simpler: apply the earlier patch first, compute anchors in the patched file, then emit
# a patch with line numbers valid against the ORIGINAL by adjusting.

tmp = '/tmp/patchbase'
shutil.rmtree(tmp, ignore_errors=True)
os.makedirs(tmp + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', layout_patch],
               cwd=tmp, capture_output=True, text=True)
patched = open(tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read().split('\n')

# anchor A in patched file
for i, l in enumerate(patched):
    if l == '#undef LAYOUT' and patched[i+1] == '' and patched[i+2].strip() == '} // namespace JSC' and patched[i+3] == '#endif':
        a = i
        break
print('patched anchorA (1-based):', a+1)
# anchor B in patched file = ordinary branch: it shifted too
for i, l in enumerate(patched):
    if l == '    return offsetExtractorTable;' and patched[i+1] == '}' and patched[i+2] == '':
        b = i
        break
print('patched anchorB (1-based):', b+1)

replay = [
    '+// asm.rb scans the raw bytes of the linked binary for the offlineasm magic',
    '+// numbers rather than executing the program. Replay the generated table with',
    '+// the entry magic around every value; the purecap experiments keep the table',
    '+// alive in .rodata with the 32-byte purecap layouts it measured.',
    '+#define OFFLINE_ASM_OFFSETOF(clazz, field) (static_cast<int64_t>(__builtin_offsetof(clazz, field)))',
    '+__attribute__((used)) static const int64_t* const spiceosOffsetTableRef = []() {',
    '+    static const int64_t spiceosOffsetTable[] = {',
    '+        0x2e43fd66, 0x4379bfba, // OFFSET_HEADER_MAGIC',
    '+        0x5c577ac7, 0x0ff5e755, // OFFSET_MAGIC (header entry)',
    '+        0, // configuration index',
    '+#if __has_include("PurecapOffsetTableEntries.h")',
    '+#include "PurecapOffsetTableEntries.h"',
    '+#endif',
    '+    };',
    '+    return spiceosOffsetTable;',
    '+}();',
]

# Hunk A context: a-3..a+4 (#undef VALUE_KIND?, ... keep 5-line head incl '};' blank)
ctxA = list(range(a-3, a+5))
oldA = [' ' + patched[k] for k in ctxA]
# insert replay after '#undef LAYOUT' (index 3 in ctxA)
pos = 4
newA = oldA[:pos] + replay + oldA[pos:]
hunkA = [f'@@ -{a-2},{len(oldA)} +{a-2},{len(newA)} @@'] + newA

# Hunk B context: b..b+3 (return, }, '', } // namespace JSC)
ctxB = list(range(b, b+4))
oldB = [' ' + patched[k] for k in ctxB]
newB = oldB[:-1] + replay + [oldB[-1]]
hunkB = [f'@@ -{b+1},{len(oldB)} +{b+1},{len(newB)} @@'] + newB

patch = ('--- a/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         '+++ b/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         + '\n'.join(hunkA) + '\n' + '\n'.join(hunkB) + '\n')
open(patch_path, 'w').write(patch)
print('patch written')

# verify: apply layout patch then ours
tmp2 = '/tmp/patchtest'
shutil.rmtree(tmp2, ignore_errors=True)
os.makedirs(tmp2 + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp2 + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
r1 = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', layout_patch],
                    cwd=tmp2, capture_output=True, text=True)
r2 = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', patch_path],
                    cwd=tmp2, capture_output=True, text=True)
print(r1.stdout.strip())
print(r2.stdout.strip(), r2.stderr.strip())
result = open(tmp2 + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read()
print('spiceosOffsetTableRef count:', result.count('spiceosOffsetTableRef'))
