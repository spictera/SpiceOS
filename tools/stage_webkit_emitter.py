"""Stage the purecap LLInt offset-table emitter next to the pinned checkout.

Two things are emitted after the upstream translation unit:

* the managed frame/register/value layout section that the layout probe reads,
  guarded by JSC_PURECAP_LAYOUT_EXTRACTOR_EXPERIMENT; and
* a replay table for asm.rb. asm.rb only greps the linked object's data section
  for its magic framing, so replaying needs no JSC headers, only the folded
  values from PurecapOffsetTableEntries.h (written by configure with
  --build-jsc and filled by tools/fold_replay.py).

Both are purecap-only; a conventional build is byte-identical to upstream.

Usage:
    python3 tools/stage_webkit_emitter.py --overlay build/runtime/newlib-purecap/webkit-runtime/overlay
"""
import argparse
from pathlib import Path

RELATIVE = Path('Source/JavaScriptCore/llint/LLIntOffsetsExtractor.cpp')

APPENDED_AFTER_MAIN = '''
#if defined(__CHERI_PURE_CAPABILITY__)
// The managed frame, register and value records are the contract between the
// interpreter entry, asm.rb and the typed allocator. The layout probe links
// this object and dumps the section; the values are asserted, not assumed.
#if defined(JSC_PURECAP_LAYOUT_EXTRACTOR_EXPERIMENT)
#include "PurecapCallFrameStorage.h"

namespace JSC {

// Namespace-scope struct: PurecapEncodedJSValue befriends exactly this type,
// so the typed value record's private members are readable here.
struct PurecapInterpreterLayout {

struct Entry {
    char name[40];
    uint64_t value;
};
static_assert(sizeof(Entry) == 48 && offsetof(Entry, value) == 40);

#define LAYOUT(name, expression) { #name, expression }
#define VALUE_KIND(name, kind) LAYOUT(name, static_cast<uint64_t>(EncodedJSValue::Kind::kind))

__attribute__((used, section(".spiceos_frame_layout")))
static inline const Entry entries[] = {
    LAYOUT(REGISTER_BYTES, sizeof(Register)),
    LAYOUT(REGISTER_ALIGNMENT, alignof(Register)),
    LAYOUT(FRAME_HEADER_BYTES, sizeof(PurecapCallFrameHeader)),
    LAYOUT(FRAME_HEADER_ALIGNMENT, alignof(PurecapCallFrameHeader)),
    LAYOUT(CALLER_FRAME_OFFSET, offsetof(PurecapCallFrameHeader, callerFrame)),
    LAYOUT(RETURN_PC_OFFSET, offsetof(PurecapCallFrameHeader, returnPC)),
    LAYOUT(CODE_BLOCK_OFFSET, offsetof(PurecapCallFrameHeader, codeBlock)),
    LAYOUT(CALLEE_OFFSET, offsetof(PurecapCallFrameHeader, callee)),
    LAYOUT(ARGUMENT_COUNT_OFFSET, offsetof(PurecapCallFrameHeader, argumentCountIncludingThis)),
    LAYOUT(CALL_SITE_INDEX_OFFSET, offsetof(PurecapCallFrameHeader, callSiteIndex)),
    LAYOUT(VALUE_BYTES, sizeof(EncodedJSValue)),
    LAYOUT(VALUE_ALIGNMENT, alignof(EncodedJSValue)),
    LAYOUT(VALUE_KIND_OFFSET, offsetof(EncodedJSValue, m_kind)),
    LAYOUT(VALUE_PAYLOAD_OFFSET, offsetof(EncodedJSValue, m_payload)),
    VALUE_KIND(VALUE_KIND_EMPTY, Empty),
    VALUE_KIND(VALUE_KIND_DELETED, Deleted),
    VALUE_KIND(VALUE_KIND_UNDEFINED, Undefined),
    VALUE_KIND(VALUE_KIND_NULL, Null),
    VALUE_KIND(VALUE_KIND_BOOLEAN, Boolean),
    VALUE_KIND(VALUE_KIND_INT32, Int32),
    VALUE_KIND(VALUE_KIND_DOUBLE, Double),
    VALUE_KIND(VALUE_KIND_CELL, Cell),
    VALUE_KIND(VALUE_KIND_STRONG_FREE_LIST_LINK, StrongFreeListLink),
    VALUE_KIND(VALUE_KIND_SCRIBBLED, Scribbled),
    VALUE_KIND(VALUE_KIND_NATIVE_CALLEE, NativeCallee),
};

#undef VALUE_KIND
#undef LAYOUT

}; // struct PurecapInterpreterLayout

} // namespace JSC
#endif

// asm.rb scans the raw bytes of the linked object rather than executing the
// program. The generated symbolic table names members and tags that the purecap
// profile removes, so replay the folded literals instead. The header is only
// present in a configured build; the layout probe supplies folded values
// through a sibling copy without compiling this array.
#if __has_include("PurecapOffsetTableEntries.h") && !defined(SPICEOS_LAYOUT_PROBE_ONLY)
// --gc-sections discards unreferenced data even with __attribute__((used));
// SHF_GNU_RETAIN (the retain attribute) is what lld honors.
static const int64_t spiceosOffsetTable[] __attribute__((used, retain, section(".spiceos_offsets_table"))) = {
#include "PurecapOffsetTableEntries.h"
};
#endif
#endif
'''

MAIN_END = '    return 0;\n}\n'
INCLUDE_TABLE = '#include "LLIntDesiredOffsets.h"\n'
DUMMY_TAIL = ('// compiler to kindly step aside and yield to our best intentions.\n'
              + INCLUDE_TABLE
              + '    return offsetExtractorTable;\n')
PURECAP_DUMMY_TAIL = ('// compiler to kindly step aside and yield to our best intentions.\n'
                      '#if defined(__CHERI_PURE_CAPABILITY__)\n'
                      '    // Purecap replays the folded table appended after main(); the\n'
                      '    // symbolic table names members and tags this profile removes.\n'
                      '    return nullptr;\n'
                      '#else\n'
                      + INCLUDE_TABLE
                      + '    return offsetExtractorTable;\n'
                      '#endif\n')

HERE = Path(__file__).resolve().parent.parent


def emit(text: str) -> str:
    if text.count(MAIN_END) != 1:
        raise SystemExit('LLIntOffsetsExtractor.cpp no longer ends main() as expected')
    if text.count(DUMMY_TAIL) != 1:
        raise SystemExit('LLIntOffsetsExtractor.cpp no longer has the expected symbolic table')
    text = text.replace(DUMMY_TAIL, PURECAP_DUMMY_TAIL)
    return text.replace(MAIN_END, MAIN_END + APPENDED_AFTER_MAIN)


def source(webkit: Path) -> str:
    """Return the staged translation unit for a pinned checkout."""
    return emit((webkit / RELATIVE).read_text())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--webkit', type=Path, default=HERE / 'build/webkit-jsc-source')
    parser.add_argument('--overlay', type=Path, required=True)
    args = parser.parse_args()
    target = args.overlay.resolve() / RELATIVE
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(source(args.webkit.resolve()))
    print(f'staged {target}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
