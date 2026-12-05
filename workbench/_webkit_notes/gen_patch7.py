from pathlib import Path
import os

os.chdir((str(Path(__file__).resolve().parents[2]) + '/apps/browser/webkit/patches'))
emitter = '''// asm.rb scans the raw bytes of the linked binary for the offlineasm magic
// numbers rather than executing the program. Replay the measured frame-layout
// table (.spiceos_frame_layout) as an offlineasm offsets section: wrap each 48
// byte entry in the OFFSET_HEADER_MAGIC/OFFSET_MAGIC prologue so asm.rb finds
// it in the raw bytes of the object file. The replay only needs the entry
// section symbols, not the whole JSC runtime.
#if __has_include("PurecapOffsetTableIncludes.h")
#include "PurecapOffsetTableIncludes.h"
#endif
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
}();'''.split('\n')

header = [
    '--- a/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp',
    '+++ b/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp',
]
# Context: tail of file (both branches end with '}','' possibly '#endif'). The chain copy
# showed: idx 185 'return 0;' 186 '}' 187 '' 188 '' ... '#endif'. Anchor with 6 ctx lines.
ctx = ['     return 0;', ' }', ' ', ' ', ' ', ' #endif // defined(__CHERI_PURE_CAPABILITY__)']
hunk = ['@@ -183,6 +183,%d @@' % (6 + len(emitter))]
hunk += [' ' + c for c in ctx]
hunk += ['+' + l for l in emitter]

patch = '\n'.join(header + hunk) + '\n'
open('spiceos-offset-table-emitter.patch', 'w').write(patch)
print(patch)
