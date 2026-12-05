import os
os.chdir('/home/daleto/apricote/sasos/kernel/apps/browser/webkit/patches')
header = [
    '--- a/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp',
    '+++ b/Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp',
]
replay = [
    '+// asm.rb scans the raw bytes of the linked binary for the offlineasm magic',
    '+// numbers rather than executing the program. Replay the generated table with',
    '+// the entry magic around every value; the purecap experiments keep the table',
    '+// alive in .rodata with the 32-byte purecap layouts it measured.',
    '+#define OFFLINE_ASM_OFFSETOF(clazz, field) (static_cast<int64_t>(__builtin_offsetof(clazz, field)))',
    '+__attribute__((used)) static const int64_t* const sasosOffsetTableRef = []() {',
    '+    static const int64_t sasosOffsetTable[] = {',
    '+        0x2e43fd66, 0x4379bfba, // OFFSET_HEADER_MAGIC',
    '+        0x5c577ac7, 0x0ff5e755, // OFFSET_MAGIC (header entry)',
    '+        0, // configuration index',
    '+#if __has_include("PurecapOffsetTableEntries.h")',
    '+#include "PurecapOffsetTableEntries.h"',
    '+#endif',
    '+    };',
    '+    return sasosOffsetTable;',
    '+}();',
]
ctx = [' };', ' ', ' #undef VALUE_KIND', ' #undef LAYOUT']
after = [' ', ' } // namespace JSC', ' #endif', ' #else']
hunkA = ['@@ -73,8 +94,24 @@'] + ctx + replay + after
ctxB = ['     return offsetExtractorTable;', ' }', ' ']
afterB = [' } // namespace JSC']
hunkB = ['@@ -119,4 +142,20 @@'] + ctxB + replay + afterB
open('sasos-offset-table-emitter.patch', 'w').write('\n'.join(header + hunkA + hunkB) + '\n')
print('written')
