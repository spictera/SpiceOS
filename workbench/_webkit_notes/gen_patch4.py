from pathlib import Path
import os, subprocess, shutil

root = (str(Path(__file__).resolve().parents[2]) + '')
patch_path = os.path.join(root, 'apps/browser/webkit/patches/spiceos-offset-table-emitter.patch')
upstream = os.path.join(root, 'WebKit/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
layout_patch = os.path.join(root, 'apps/browser/webkit/patches/purecap-jsc-llint-layout-extractor.patch')

# Apply layout patch first to get correct anchors and alias visibility.
tmp = '/tmp/patchbase'
shutil.rmtree(tmp, ignore_errors=True)
os.makedirs(tmp + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', layout_patch],
               cwd=tmp, capture_output=True, text=True)
patched = open(tmp + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read().split('\n')

# Anchor B: ordinary branch, AFTER the class definition (aliases visible).
for i, l in enumerate(patched):
    if l == '    return offsetExtractorTable;' and patched[i+1] == '}' and patched[i+2] == '':
        b = i
        break
print('anchorB (1-based):', b+1)
assert b > 166

# Anchor A: experiment branch end.
for i, l in enumerate(patched):
    if l == '#undef LAYOUT' and patched[i+1] == '' and patched[i+2].strip() == '} // namespace JSC' and patched[i+3] == '#endif':
        a = i
        break
print('anchorA (1-based):', a+1)

replay = [
    '+// asm.rb scans the raw bytes of the linked binary for the offlineasm magic',
    '+// numbers rather than executing the program. Replay the generated table with',
    '+// the entry magic around every value; the purecap experiments keep the table',
    '+// alive in .rodata with the 32-byte purecap layouts it measured.',
    '+// This emitter precedes the extractor class in the ordinary branch, so it',
    '+// re-declares the extractor aliases it needs for __builtin_offsetof.',
    '+namespace JSC { class ArgumentValueProfile; }',
    '+using WTF::FixedVector;',
    '+using ArgumentValueProfileFixedVector = WTF::FixedVector<struct JSC::ArgumentValueProfile>;',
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

# Experiment branch replays entries via offsets that need the class; those entries
# include CodeBlock etc. which are incomplete here. So the experiment-branch copy
# only replays header magic, config index, and primitive (non-offset) entries is NOT
# possible offline. Instead: define the emitter in the experiment branch WITHOUT the
# entries (magic header only is insufficient for asm.rb; it requires >=1 config with
# full offsets). Therefore the experiment branch should NOT carry its own emitter;
# instead the assembler replays come from the ordinary-branch object. But asm.rb only
# scans ONE file (the extractor binary) which contains both branches? No - purecap
# build compiles ONLY the experiment branch. So the emitter in the experiment branch
# must include the full entries. The aliases for FixedVector types exist in WTF and
# JSC types are complete because PurecapCallFrameStorage.h pulls the needed headers?
# CodeBlock etc. are NOT included in the experiment branch. So include the same
# headers the ordinary branch includes. We add the includes right here (after
# PurecapCallFrameStorage.h) - heavy but correct.
replay = [
    '+// asm.rb scans the raw bytes of the linked binary for the offlineasm magic',
    '+// numbers rather than executing the program. Replay the generated table with',
    '+// the entry magic around every value; the purecap experiments keep the table',
    '+// alive in .rodata with the 32-byte purecap layouts it measured.',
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
]

ctxA = list(range(a-3, a+5))
oldA = [' ' + patched[k] for k in ctxA]
pos = 4
newA = oldA[:pos] + replay + oldA[pos:]
hunkA = [f'@@ -{a-2},{len(oldA)} +{a-2},{len(newA)} @@'] + newA

ctxB = list(range(b, b+4))
oldB = [' ' + patched[k] for k in ctxB]
newB = oldB[:-1] + replay + [oldB[-1]]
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
