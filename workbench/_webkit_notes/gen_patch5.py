from pathlib import Path
import os, subprocess, shutil

root = (str(Path(__file__).resolve().parents[2]) + '')
patch_path = os.path.join(root, 'apps/browser/webkit/patches/spiceos-offset-table-emitter.patch')
upstream = os.path.join(root, 'WebKit/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
layout_patch = os.path.join(root, 'apps/browser/webkit/patches/purecap-jsc-llint-layout-extractor.patch')

# Apply layout patch first to compute anchors against the file CMake actually sees.
tmp = '/tmp/patchbase'
shutil.rmtree(tmp, ignore_errors=True)
os.makedirs(tmp + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', layout_patch],
               cwd=tmp, capture_output=True, text=True)
patched = open(tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read().split('\n')

# Anchor A: experiment branch end. The emitter must be at GLOBAL scope (WTF headers
# cannot be included inside namespace JSC), so close the namespace, emit, reopen it.
for i, l in enumerate(patched):
    if l == '#undef LAYOUT' and patched[i+1] == '' and patched[i+2].strip() == '} // namespace JSC' and patched[i+3] == '#endif':
        a = i
        break
print('anchorA (1-based):', a+1)

replay = [
    '+} // namespace JSC',
    '+',
    '+// asm.rb scans the raw bytes of the linked binary for the offlineasm magic',
    '+// numbers rather than executing the program. Replay the generated table with',
    '+// the entry magic around every value; the purecap experiments keep the table',
    '+// alive in .rodata with the 32-byte purecap layouts it measured. The emitter',
    '+// lives at global scope so the WTF/JavaScriptCore headers it pulls in keep',
    '+// their original namespace nesting.',
    '+#include "PurecapOffsetTableIncludes.h"',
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
    '+',
    '+namespace JSC {',
]

# Hunk A: context a-3..a+4: ('};','',#undef VALUE_KIND,#undef LAYOUT,'','} // namespace JSC','#endif','#else')
ctxA = list(range(a-3, a+5))
oldA = [' ' + patched[k] for k in ctxA]
# insert replay after '#undef LAYOUT' (index 3)
newA = oldA[:4] + replay + oldA[4:]
hunkA = [f'@@ -{a-2},{len(oldA)} +{a-2},{len(newA)} @@'] + newA

# Anchor B: ordinary branch, after the class (aliases visible), before '} // namespace JSC'
for i, l in enumerate(patched):
    if l == '    return offsetExtractorTable;' and patched[i+1] == '}' and patched[i+2] == '':
        b = i
        break
print('anchorB (1-based):', b+1)
assert b > 166

# At global scope the entries' unqualified aliases are unavailable, so the ordinary
# branch emitter includes a global-scope alias block in the shared header. It reuses
# the same emitter body.
replayB = [
    '+} // namespace JSC',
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
    '+',
    '+namespace JSC {',
]
ctxB = list(range(b, b+4))
oldB = [' ' + patched[k] for k in ctxB]
newB = oldB[:-1] + replayB + [oldB[-1]]
hunkB = [f'@@ -{b+1},{len(oldB)} +{b+1},{len(newB)} @@'] + newB

patch = ('--- a/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         '+++ b/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         + '\n'.join(hunkA) + '\n' + '\n'.join(hunkB) + '\n')
open(patch_path, 'w').write(patch)
print('patch written')

tmp2 = '/tmp/patchtest'
shutil.rmtree(tmp2, ignore_errors=True)
os.makedirs(tmp2 + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp2 + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
r1 = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', layout_patch], cwd=tmp2, capture_output=True, text=True)
r2 = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', patch_path], cwd=tmp2, capture_output=True, text=True)
print(r2.stdout.strip(), r2.stderr.strip())
result = open(tmp2 + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read()
print('spiceosOffsetTableRef count:', result.count('spiceosOffsetTableRef'))
