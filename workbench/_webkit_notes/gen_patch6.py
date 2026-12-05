from pathlib import Path
import os, subprocess, shutil

root = (str(Path(__file__).resolve().parents[2]) + '')
patch_path = os.path.join(root, 'apps/browser/webkit/patches/spiceos-offset-table-emitter.patch')
upstream = os.path.join(root, 'WebKit/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
layout_patch = os.path.join(root, 'apps/browser/webkit/patches/purecap-jsc-llint-layout-extractor.patch')

# Strategy: place ONE emitter at the very END of the file, at global scope, guarded
# by a macro that tells us which branch compiled. The ordinary branch ends inside
# 'namespace JSC' at the last line; the experiment branch ends early. In both cases
# appending at end-of-file is valid: close namespace JSC if still open, include the
# alias header (no-op double includes), emit the table.
patched_text = open(upstream).read()

# Determine total line count and tail context
lines = patched_text.split('\n')
# find last '}' // namespace JSC' or '} // namespace WTF'
n = len(lines)
print('total lines:', n, 'tail:', [l for l in lines[-4:]])

emitter = '''
// asm.rb scans the raw bytes of the linked binary for the offlineasm magic
// numbers rather than executing the program. Replay the generated table with
// the entry magic around every value; the purecap experiments keep the table
// alive in .rodata with the 32-byte purecap layouts it measured. The emitter
// is appended at end of file so both the purecap layout-experiment branch and
// the ordinary extractor branch share it, with every alias already declared.
#include "PurecapOffsetTableIncludes.h"
__attribute__((used)) static const int64_t* const spiceosOffsetTableRef = []() {
    static const int64_t spiceosOffsetTable[] = {
        0x2e43fd66, 0x4379bfba, // OFFSET_HEADER_MAGIC
        0x5c577ac7, 0x0ff5e755, // OFFSET_MAGIC (header entry)
        0, // configuration index
#if __has_include("PurecapOffsetTableEntries.h")
#include "PurecapOffsetTableEntries.h"
#endif
    };
    return spiceosOffsetTable;
}();
'''

# Hunk: append after the final line of the file.
last = len(lines)
# context: last 3 lines
ctx = lines[-3:]
old_count = 3
new_count = 3 + emitter.count('\n')  # +1 leading newline line
hunk = [f'@@ -{last-2},{old_count} +{last-2},{new_count} @@']
hunk += [' ' + c for c in ctx]
hunk += ['+' + l for l in emitter.strip('\n').split('\n')]
# trailing newlines in emitter: leading blank line becomes '+' empty; handle:
hunk = [f'@@ -{last-2},{old_count} +{last-2},{old_count + len(emitter.strip(chr(10)).split(chr(10)))} @@']
hunk += [' ' + c for c in ctx]
hunk += ['+' + l for l in ('\n' + emitter).strip('\n').split('\n')]

patch = ('--- a/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         '+++ b/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp\n'
         + '\n'.join(hunk) + '\n')
open(patch_path, 'w').write(patch)
print('patch written')

# verify
tmp2 = '/tmp/patchtest'
shutil.rmtree(tmp2, ignore_errors=True)
os.makedirs(tmp2 + '/Source/JavaScriptCore/llint')
shutil.copyfile(upstream, tmp2 + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')
r = subprocess.run(['patch', '-p1', '--batch', '--forward', '-i', patch_path],
                   cwd=tmp2, capture_output=True, text=True)
print(r.stdout.strip(), r.stderr.strip())
result = open(tmp2 + '/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp').read()
print('spiceosOffsetTableRef count:', result.count('spiceosOffsetTableRef'))
