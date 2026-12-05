from pathlib import Path
import os, subprocess, shutil, hashlib

root = (str(Path(__file__).resolve().parents[2]) + '')
patch_path = os.path.join(root, 'apps/browser/webkit/patches/spiceos-offset-table-emitter.patch')
upstream = os.path.join(root, 'WebKit/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')

lines = open(upstream).read().split('\n')
# locate anchors
# A: experiment branch end: "#undef LAYOUT" then blank then "} // namespace JSC" then "#endif" then "#else"
for i, l in enumerate(lines):
    if l == '#undef LAYOUT' and lines[i+1] == '' and lines[i+2].strip() == '} // namespace JSC' and lines[i+3] == '#endif':
        a = i  # 0-based index of '#undef LAYOUT'
        break
print('anchorA line(1-based):', a+1)
# B: ordinary branch: "    return offsetExtractorTable;" then "}" then blank then "} // namespace JSC"
for i, l in enumerate(lines):
    if l == '    return offsetExtractorTable;' and lines[i+1] == '}' and lines[i+2] == '':
        b = i
        break
print('anchorB line(1-based):', b+1)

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

def hunk(start_idx, end_idx):
    """start_idx, end_idx 0-based inclusive context range in upstream."""
    n = end_idx - start_idx + 1
    old = [ ' ' + lines[k] for k in range(start_idx, end_idx+1) ]
    new = list(old)
    # insert replay before the last context line
    return n, old, new

# Hunk A: context = #undef LAYOUT .. #else (lines a..a+4)
ctxA = list(range(a, a+5))
oldA = [' ' + lines[k] for k in ctxA]
newA = oldA[:-1] + replay + [oldA[-1]]
hunkA = [f'@@ -{a+1},{len(oldA)} +{a+1},{len(newA)} @@'] + newA

# Hunk B: context = return .. "} // namespace JSC" (b..b+3)
ctxB = list(range(b, b+4))
oldB = [' ' + lines[k] for k in ctxB]
newB = oldB[:-1] + replay + [oldB[-1]]
hunkB = [f'@@ -{b+1},{len(oldB)} +{b+1},{len(newB)} @@'] + newB

patch = ('--- a/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         '+++ b/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         + '\n'.join(hunkA) + '\n' + '\n'.join(hunkB) + '\n')
open(patch_path, 'w').write(patch)
print('patch written')

# verify
tmp = '/tmp/patchtest'
shutil.rmtree(tmp, ignore_errors=True)
os.makedirs(tmp + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
r = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', patch_path],
                   cwd=tmp, capture_output=True, text=True)
print(r.stdout, r.stderr)
result = open(tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read()
print('spiceosOffsetTableRef count:', result.count('spiceosOffsetTableRef'))
