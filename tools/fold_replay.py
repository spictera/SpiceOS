"""Fold symbolic offlineasm replay tokens into literals.

PurecapOffsetTableEntries.h replays entries of LLIntDesiredOffsets.h. Layout
probe entries are literal; OFFLINE_ASM_*/constValue*/sizeof() entries are
symbolic and need the full JSC header set. asm.rb never executes the extractor
binary — the values only need to exist as .rodata bytes — so we evaluate the
tokens natively: compile a small eval TU with the extractor's exact compile
flags (from the existing ninja build; fall back to the layout-compile flags,
which are freestanding) and rewrite the entries header with the folded values.

Flags are discovered in this order:
  1. <build>/.spiceos-fold-flags.json written by configure_webkit_spiceos.py
  2. the ninja command for the LLIntOffsetsExtractor object
  3. webkit-runtime/layout-flags.json (freestanding layout probe flags)
"""
import json
import os
import pathlib
import re
import shlex
import struct
import subprocess
import sys
from pathlib import Path

CLANG = '/home/daleto/cheri/output/sdk/bin/clang++'
NM = '/home/daleto/cheri/output/sdk/bin/llvm-nm'
OBJDUMP = '/home/daleto/cheri/output/sdk/bin/llvm-objdump'

PREAMBLE = (
    # Mirror upstream LLIntOffsetsExtractor.cpp: the offset table is evaluated
    # inside a member function of JSC::LLIntOffsetsExtractor so private member
    # offsets stay addressable, and the FixedVector/Vector aliases are class
    # members exactly as upstream declares them. The class is defined after
    # the JSC headers below; no forward declaration is needed here.
    # Redefining private/protected (below) breaks libc++ headers that
    # legitimately redeclare members with changed access. Pre-include the
    # standard-library pieces the JSC headers need, then restore the macros.
    # stdio.h must come before exec_pthread.h so the FILE typedef the spiceos
    # headers reference is established once, in C, matching what libc++'s
    # cstdio using-declarations expect.
    '#pragma push_macro("private")\n'
    '#pragma push_macro("protected")\n'
    '#undef private\n'
    '#undef protected\n'
    '#include <stdio.h>\n'
    '#include <spiceos/exec_pthread.h>\n'
    '#include <ranges>\n'
    '#include <string>\n'
    '#include <string.h>\n'
    '#include <string_view>\n'
    '#include <tuple>\n'
    '#include <memory>\n'
    '#include <utility>\n'
    '#include <type_traits>\n'
    '#pragma pop_macro("private")\n'
    '#pragma pop_macro("protected")\n'
    '#define private public\n'
    '#define protected public\n'
    '#include \"ArithProfile.h\"\n'
    '#include \"ArrayProfile.h\"\n'
    '#include \"BytecodeIndices.h\"\n'
    '#include \"BytecodeStructs.h\"\n'
    '#include \"CodeBlock.h\"\n'
    '#include \"CommonSlowPaths.h\"\n'
    '#include \"ControlFlowProfiler.h\"\n'
    '#include \"DirectArguments.h\"\n'
    '#include \"DirectEvalExecutable.h\"\n'
    '#include \"EvalExecutable.h\"\n'
    '#include \"Exception.h\"\n'
    '#include \"GetByIdMetadata.h\"\n'
    '#include \"Heap.h\"\n'
    '#include \"IndirectEvalExecutable.h\"\n'
    '#include \"Interpreter.h\"\n'
    '#include \"JSArray.h\"\n'
    '#include \"JSArrayBufferView.h\"\n'
    '#include \"JSCPtrTag.h\"\n'
    '#include \"JSCast.h\"\n'
    '#include \"JSCellInlines.h\"\n'
    '#include \"JSFunction.h\"\n'
    '#include \"JSGlobalObject.h\"\n'
    '#include \"JSInternalFieldObjectImpl.h\"\n'
    '#include \"JSLexicalEnvironment.h\"\n'
    '#include \"JSModuleRecord.h\"\n'
    '#include \"JSObject.h\"\n'
    '#include \"JSPropertyNameEnumerator.h\"\n'
    '#include \"JSString.h\"\n'
    '#include \"JSTypeInfo.h\"\n'
    '#include \"JSWebAssemblyArrayInlines.h\"\n'
    '#include \"JSWebAssemblyInstance.h\"\n'
    '#include \"JumpTable.h\"\n'
    '#include \"LLIntData.h\"\n'
    '#include \"LLIntOfflineAsmConfig.h\"\n'
    '#include \"MarkedSpace.h\"\n'
    '#include \"MaxFrameExtentForSlowPathCall.h\"\n'
    '#include \"NativeExecutable.h\"\n'
    '#include \"PinballCompletion.h\"\n'
    '#include \"PinballHandlerContext.h\"\n'
    '#include \"PrivateFieldPutKind.h\"\n'
    '#include \"ProtoCallFrame.h\"\n'
    '#include \"PutByIdFlags.h\"\n'
    '#include \"ShadowChicken.h\"\n'
    '#include \"Structure.h\"\n'
    '#include \"StructureChain.h\"\n'
    '#include \"TypeProfiler.h\"\n'
    '#include \"TypeProfilerLog.h\"\n'
    '#include \"VM.h\"\n'
    '#include \"ValueProfile.h\"\n'
    '#include \"WasmCallingConvention.h\"\n'
    '#include \"WasmIPIntGenerator.h\"\n'
    '#include \"WasmIPIntSlowPaths.h\"\n'
    '#include \"Watchdog.h\"\n'
    '#include \"WebAssemblyBuiltin.h\"\n'
    '#include \"WebAssemblyFunction.h\"\n'
    '#include <stdio.h>\n'
    '#include <wtf/FastTLS.h>\n'
    '#include <wtf/TZoneMallocInlines.h>\n'
    '#include <wtf/text/StringImpl.h>\n'
    'using namespace JSC;\n'
    'using namespace WTF;\n'
    '#define OFFLINE_ASM_OFFSETOF(clazz, field) (static_cast<int64_t>(OBJECT_OFFSETOF(clazz, field)))\n'
    '#define OFFLINE_ASM_SIZEOF(clazz) (static_cast<int64_t>(sizeof(clazz)))\n'
    '#define OFFLINE_ASM_CONST(expr) (static_cast<int64_t>(expr))\n'
    # The aliases must exist before the offset table is parsed. The folded
    # definitions are file-scope initialized variables, so the type aliases
    # live at global scope (inside namespace JSC, re-exported below) for
    # unqualified use in the defs. JSInternalFieldObjectImpl stays qualified
    # in the folded token (it is a template).
    'namespace JSC {\n'
    # The purecap branch never defines CallFrame::CallerFrameAndPC; supply a
    # standalone struct with the legacy layout for the two direct offset
    # entries (callerFrame at 0, returnPC at 8).
    '    struct CallerFrameAndPC {\n'
    '        CallFrame* callerFrame;\n'
    '        void* returnPC;\n'
    '    };\n'
    'class LLIntOffsetsExtractor {\n'
    'public:\n'
    '    // WTF::Vector grants friendship to this exact class for its private\n'
    '    // m_buffer field, so the folded offset entry must name the alias\n'
    '    // through here rather than a global re-alias (a using-alias to a\n'
    '    // member type is ill-formed and a bare Vector would collide with\n'
    '    // the WTF template injected name).\n'
    '    using Vector = WTF::Vector<int>;\n'
    '    static const int64_t* dummy();\n'
    '};\n'
    '} // namespace JSC\n'
    # File-scope type aliases for unqualified use in the folded defs. Access
    # is moot: this TU compiles with private=public, so WTF::FixedVector's
    # private m_storage is addressable through the global alias directly.
    'using ArgumentValueProfileFixedVector = WTF::FixedVector<ArgumentValueProfile>;\n'
    'using BinaryArithProfileFixedVector = WTF::FixedVector<BinaryArithProfile>;\n'
    'using UnaryArithProfileFixedVector = WTF::FixedVector<UnaryArithProfile>;\n'
    'using UnlinkedSimpleJumpTableFixedVector = WTF::FixedVector<UnlinkedSimpleJumpTable>;\n'
    'using UnlinkedStringJumpTableFixedVector = WTF::FixedVector<UnlinkedStringJumpTable>;\n'
    'using Int32FixedVector = WTF::FixedVector<int32_t>;\n'
    'using Int64FixedVector = WTF::FixedVector<uint64_t>;\n'
    'using VoidPointerFixedVector = WTF::FixedVector<void*>;\n'
    'using CallerFrameAndPC = JSC::CallerFrameAndPC;\n'
    # The replay tokens reference the constValue*/offsetValue* scalars that
    # upstream's generated LLIntDesiredOffsets.h defines at file scope inside
    # namespace JSC. Include the folded copy (same legacy-tag folding as the
    # defs) after the class scope so those constexpr names are visible; the
    # include guards on the matching OFFLINE_ASM_* combo the flags supply.
    '#include "LLIntDesiredOffsetsFolded.h"\n'
    # The body mirrors upstream: the table is built inside a member function
    # of the extractor class so private member offsets and the header's own
    # constValue declarations stay visible.
    # Each token becomes a file-scope initialized definition written after the
    # JSC headers via %(defs)s. A relocatable object carries .data contents for
    # initialized definitions, so objdump can read the evaluated values; a
    # runtime-filled static array in .bss cannot.
)

EXTRACTOR_ALIASES = (
    # All aliases now live in PREAMBLE ahead of the folded offset table.
)

# The purecap value record removes the legacy 64-bit JSValue bit tags and the
# half-word Register aliases, but the offset table replays them as plain scalar
# entries for asm.rb. Replay the pinned upstream numeric values verbatim so the
# generated table matches the conventional configuration bit for bit.
LEGACY_VALUE_TAGS = {
    'JSValue::UndefinedTag': 0x8,
    'JSValue::OtherTag': 0x2,
    'JSValue::ValueEmpty': 0x0,
    'JSValue::ValueFalse': 0x6,
    'JSValue::ValueTrue': 0x7,
    'JSValue::ValueUndefined': 0xa,
    'JSValue::ValueNull': 0x2,
    # Purecap JSValue drops the masked-tag constants; the conventional ABI
    # numbers them from the 64-bit layout (host bits above value bits).
    'JSValue::LowestOfHighBits': '(1LL << 47)',
    'JSValue::NotCellMask': '((1LL << 47) - 1)',
    'JSValue::NumberTag': '(3LL << 47)',
    # Purecap Register drops the half-word aliases; upstream keeps the
    # low word at slot zero and the high word immediately after it.
    'LowWordOffset': '0',
    'HighWordOffset': '8',
    # Purecap rope strings keep the first fiber in an aligned pointer field
    # and expose it as a snapshot; asm.rb only needs the legacy field name
    # resolved to the same slot.
    'JSString, m_fiber': 'JSString, m_fiberSnapshot',
    'JSRopeString, m_fiber': 'JSRopeString, m_fiberSnapshot',
    'JSString::m_fiber': 'JSString::m_fiberSnapshot',
    'JSRopeString::m_fiber': 'JSRopeString::m_fiberSnapshot',
    'm_fiber': 'm_fiberSnapshot',
    # Purecap ProtoCallFrame keeps a typed argument count instead of the
    # packed argCountAndCodeOriginValue word.
    'ProtoCallFrame, argCountAndCodeOriginValue': 'ProtoCallFrame, m_argumentCountIncludingThis',
    'ProtoCallFrame::argCountAndCodeOriginValue': 'ProtoCallFrame::m_argumentCountIncludingThis',
    'argCountAndCodeOriginValue': 'm_argumentCountIncludingThis',
    # Purecap CallFrame drops the conventional prologue helper and the
    # CallerFrameAndPC struct (the managed header replaces it). asm.rb only
    # needs the legacy numeric values: the prologue is one caller pointer and
    # one return PC, so headerSizeInRegisters is 2 and returnPC sits at 8.
    'CallFrame::headerSizeInRegisters': '2',
    'headerSizeInRegisters': 'callerFrameAndPCSize',
    # constValue782: sizeof(CallerFrameAndPC) on the legacy 64-bit ABI.
    'sizeof(CallerFrameAndPC)': '16',
    # The upstream generated table names WTF::Vector<int> bare ('Vector').
    # Rewrite those entries through JSC::LLIntOffsetsExtractor, the exact
    # class WTF's friend grants name (m_buffer lives in VectorBufferBase).
    # The upstream generated table names WTF::Vector<int> bare ('Vector').
    # Rewrite those entries through JSC::LLIntOffsetsExtractor, the exact
    # class WTF's friend grants name (m_buffer lives in VectorBufferBase).
    # The lookbehind keeps an already-qualified name from being rewritten
    # again, which earlier produced a doubly qualified type.
    'Vector, m_buffer': 'JSC::LLIntOffsetsExtractor::Vector, m_buffer',
    'Vector, m_size': 'JSC::LLIntOffsetsExtractor::Vector, m_size',
    'Vector, m_capacity': 'JSC::LLIntOffsetsExtractor::Vector, m_capacity',
    'Vector)': 'JSC::LLIntOffsetsExtractor::Vector)',
    'JSInternalFieldObjectImpl, ': 'JSC::JSInternalFieldObjectImpl<>, ',
    'JSInternalFieldObjectImpl)': 'JSC::JSInternalFieldObjectImpl<>)',
}


def fold_legacy_value_tags(text: str) -> str:
    # Longest names first so e.g. 'LowWordOffset' cannot splice a longer
    # identifier like 'HighWordOffset' into an accidental match.
    for name in sorted(LEGACY_VALUE_TAGS, key=len, reverse=True):
        # A bare type name is only rewritten from outside an existing
        # qualification; otherwise a second pass would nest the qualifier.
        lookbehind = r'(?<![A-Za-z0-9_:])' if name.startswith('Vector') else r'\b'
        text = re.sub(rf'{lookbehind}{re.escape(name)}\b', str(LEGACY_VALUE_TAGS[name]), text)
    return text


def fold_desired_offsets_header(entries_path: Path) -> Path:
    """Return a patched LLIntDesiredOffsets.h the eval TU can include.

    The generated header names purecap-removed legacy JSValue tags and
    Register aliases directly. Rewrite those scalar tokens into their pinned
    upstream values in a sibling copy so the PREAMBLE include picks up the
    folded names while the JSC build keeps the original.
    """
    original = entries_path.parent / 'LLIntDesiredOffsets.h'
    patched = entries_path.parent / 'LLIntDesiredOffsetsFolded.h'
    if not original.is_file():
        raise RuntimeError(f'missing {original}; configure the JSC build first')
    text = original.read_text()
    folded = fold_legacy_value_tags(text)
    if folded != text:
        patched.write_text(folded)
    return patched if folded != text else original

TOKEN_RE = (r'((?:OFFLINE_ASM_(?:OFFSETOF|SIZEOF|CONST)\([^;]*?\))'
            r'|(?:sizeof\([A-Za-z_][A-Za-z0-9_:]*\))'
            r'|(?:constValue[0-9]+))\s*(?=[,\n])')


def flags_from_file(build: Path):
    f = build / '.spiceos-fold-flags.json'
    if f.exists():
        return [x for x in json.loads(f.read_text()) if x]
    return []


def flags_from_ninja(build: Path):
    target = ('Source/JavaScriptCore/CMakeFiles/LLIntOffsetsExtractor.dir/'
              'llint/LLIntOffsetsExtractor.cpp.obj')
    r = subprocess.run(['ninja', '-t', 'commands', target], cwd=build,
                       capture_output=True, text=True)
    lines = [l for l in r.stdout.split('\n')
             if 'clang++' in l and '-c' in l and 'LLIntOffsetsExtractor.cpp' in l]
    if lines:
        return _flags_from_command(lines[-1])
    # Newer CMake/Ninja emits the compile inside an rsp file or via a rule
    # variable; fall back to reading the build.ninja statement directly.
    nj = build / 'build.ninja'
    if nj.is_file():
        text = nj.read_text()
        m = re.search(rf'build {re.escape(target)}:[^\n]*\n(.*?)(?=\nbuild |\n# )',
                      text, re.S)
        if m:
            block = m.group(1)
            d = re.search(r'DEFINES = (.*)', block)
            f = re.search(r'FLAGS = (.*)', block)
            inc = re.search(r'INCLUDES = (.*)', block)
            return _flags_from_command(
                (f.group(1) if f else '') + ' ' + (d.group(1) if d else '')
                + ' ' + (inc.group(1) if inc else ''))
    return []


def _flags_from_command(cmd: str):
    parts = shlex.split(cmd)
    flags = []
    skip = False
    for p in parts:
        if skip:
            skip = False
            continue
        if p in ('-MF', '-MT', '-o'):
            skip = True
            continue
        if p.startswith(('-MF', '-MT')) or (p.startswith('-o') and len(p) > 2):
            continue
        if p in ('-c', '-MD'):
            continue
        if p.endswith(('.cpp.obj', '.cpp', '.o', '.obj.d')):
            continue
        flags.append(p)
    return flags


def flags_from_layout(build: Path):
    f = build.parent.parent / 'webkit-runtime' / 'layout-flags.json'
    if not f.exists():
        return []
    return [x for x in json.loads(f.read_text())
            if x and not x.endswith(('.cpp', '.o', '.obj.d')) and 'cpp.obj' not in x]


def main(entries_path: Path, build: Path, runtime_dir: Path | None = None,
         extra_flags=None):
    if not entries_path.is_file():
        print(f'missing {entries_path}; configure must generate it first')
        return 1
    text = fold_legacy_value_tags(entries_path.read_text())
    # Patched offset header the eval TU includes; the entries replay text got
    # the same legacy-tag folding above so defs and the header agree.
    folded_header = fold_desired_offsets_header(entries_path)
    if 'OFFLINE_ASM_' not in text and 'sizeof(' not in text and 'constValue' not in text:
        print('entries already literal')
        return 0

    tokens = re.findall(TOKEN_RE, text)
    if not tokens:
        print('no symbolic tokens found')
        return 0

    flags = (flags_from_ninja(build) or flags_from_file(build)
             or flags_from_layout(build))
    extra_flags = list(extra_flags or [])
    flags = flags + [f for f in extra_flags if f not in flags]
    # PurecapFrameLayout.h is generated in the webkit-runtime directory by the
    # previous stage. The ninja/extractor flags cover it via the layout probe
    # include order, but the fold eval TU compiles standalone, so keep the
    # runtime directory on the include path regardless of which flag set won.
    runtime_include = (runtime_dir or
                       (build.parent.parent / 'webkit-runtime')).resolve()
    if not (runtime_include / 'PurecapFrameLayout.h').is_file():
        raise RuntimeError(f'missing {runtime_include / "PurecapFrameLayout.h"}; '
                           'run make webkit-runtime first')
    flags += ['-I', str(runtime_include)]
    flags += ['-I', str(entries_path.parent), '-I', str(build.parent/'JavaScriptCore/headers'), '-I', str(build/'JavaScriptCore/headers')]
    # JSC_PUBLIC_HEADERS_DIR: upstream <JavaScriptCore/...> include directory.
    # Prefer the PrivateHeaders copy, which is always populated; the Headers
    # tree is only materialized in Apple-style builds.
    import os
    headers_root = os.environ.get('JSC_PUBLIC_HEADERS_DIR')
    if not headers_root:
        for candidate in (build/'JavaScriptCore/PrivateHeaders', build/'JavaScriptCore/Headers'):
            if (candidate/'JavaScriptCore').is_dir():
                headers_root = str(candidate)
                break
    if headers_root:
        headers_root = pathlib.Path(headers_root)
        # A kept checkout subtree below can otherwise win over the staged copy.
        # clang searches -I in order, so put staged patched headers first.
        flags += ['-I', str(runtime_include / 'overlay' / 'Source' / 'JavaScriptCore'),
                  '-I', str(runtime_include / 'overlay' / 'Source' / 'WTF')]
        # Header files include both "X.h" (sibling) and <JavaScriptCore/X.h>
        # (framework path) styles; the root supplies the framework prefix, the
        # inner directory supplies sibling lookups.
        flags += ['-I', str(headers_root),
                  '-I', str(headers_root/'JavaScriptCore'),
                  '-isystem', str(headers_root/'JavaScriptCore'),
                  '-I', str(build/'WTF/Headers'), '-I', str(build/'bmalloc/Headers')]
        # Some headers (BytecodeDumper.h etc.) are plain checkout files that
        # the VFS overlay resolves for the layout probe but that no copied
        # headers tree carries. source-include/<Project> is a flattened shadow
        # tree of every checkout header (built by configure_webkit_spiceos.py),
        # plus the real subdirectories for flat ("X.h") lookups.
        # IMPORTANT: keep these -I entries AFTER any -ivfsoverlay already in
        # flags — clang resolves through the overlay first, so remapped ports
        # (JSCJSValue.h, FixedVector.h ...) win over the raw checkout files.
        src_root = build.parent / 'source-include'
        flags += ['-I', str(src_root)]
        for proj in ('JavaScriptCore', 'WTF'):
            proj_base = build.parent / 'source' / 'Source' / proj
            if not proj_base.is_dir():
                proj_base = build.parent / 'source' / 'Source' / proj
            if proj_base.is_dir():
                for root, dirs, files in os.walk(proj_base):
                    if '/.git' in root:
                        dirs[:] = []
                        continue
                    if any(x.endswith('.h') for x in files):
                        flags += ['-I', str(root)]
        # The ported runtime headers live in webkit-runtime/overlay; mount them
        # ahead of the checkout subtrees so purecap variants shadow upstream.
        flags += ['-I', str(runtime_include / 'overlay' / 'Source' / 'JavaScriptCore'),
                  '-I', str(runtime_include / 'overlay' / 'Source' / 'WTF')]
    flags.append('-DSTATICALLY_LINKED_EXECUTABLE')
    # The JSC build defines _POSIX_C_SOURCE; without it the newlib feature
    # defaults hide strnlen and friends that WTF's headers assume.
    if not any(f.startswith('-D_POSIX_C_SOURCE') for f in flags):
        flags.append('-D_POSIX_C_SOURCE=200809L')
    # CHERI purecap targets report __SIZEOF_POINTER__ == 16; WTF's PlatformCPU
    # only knows 4/8. The layout probe and the JSC build both compile with the
    # experiments that keep the 64-bit address model, so mirror them here.
    flags += ['-DJSC_PURECAP_VALUE_EXPERIMENT=1', '-DJSC_PURECAP_JSVALUE_EXPERIMENT=1',
              '-DJSC_PURECAP_REGISTER_EXPERIMENT=1', '-DJSC_PURECAP_FRAME_EXPERIMENT=1']
    # __SIZEOF_POINTER__ is a builtin; -D cannot change it. Force the 64-bit
    # address model through the CPU(X) guards WTF honors:
    flags += ['-DWTF_CPU_ADDRESS64=1', '-DWTF_CPU_REGISTER64=1', '-DWTF_CPU_64BIT=1', '-D__LP64__=1']
    # The offlineasm offset extractor builds in the C_LOOP interpreter config;
    # LLIntDesiredOffsets.h guards constValue/offsetValue definitions behind
    # the matching OFFLINE_ASM_* combo, so mirror the extractor's defines.
    # Pin the full measured combo explicitly: bmalloc's BPlatform derives
    # GIGACAGE_ENABLED/LARGE_TYPED_ARRAYS from __linux__, which the SPICEOS
    # sysroot does not define, so leaving them derived would desynchronize the
    # fold TU from the extractor's replayed table.
    flags += ['-DENABLE_C_LOOP=1', '-DENABLE_WEBASSEMBLY=0', '-DJIT_ENABLED=0',
              '-DENABLE_JIT=0',
              '-DOFFLINE_ASM_C_LOOP=1',
              '-DOFFLINE_ASM_GIGACAGE_ENABLED=0',
              '-DOFFLINE_ASM_LARGE_TYPED_ARRAYS=1',
              '-DOFFLINE_ASM_ADDRESS64=1',
              '-DOFFLINE_ASM_WEBASSEMBLY=0',
              '-DOFFLINE_ASM_ASSERT_ENABLED=0',
              '-DOFFLINE_ASM_TRACING=0',
              '-DOFFLINE_ASM_JIT_CAGE=0',
              '-DOFFLINE_ASM_JIT=0']

    obj = entries_path.parent / 'spiceos_replay_eval.o'
    cpp = entries_path.parent / 'spiceos_replay_eval.cpp'
    total = 0
    for _ in range(4):
        tokens = re.findall(TOKEN_RE, text)
        if not tokens:
            break
        stub = re.sub(TOKEN_RE, '0', text)
        bak = entries_path.with_suffix('.h.bak')
        bak.write_text(text)
        entries_path.write_text(stub)

        # Each token folds into a file-scope initialized definition, so the
        # object's .data section carries the evaluated value directly. The
        # PREAMBLE's file-scope type aliases make the FixedVector/CallerFrameAndPC
        # names visible at file scope (the private=public macro keeps class
        # member offsets addressable).
        defs = '\n'.join(f'extern "C" long long spiceosReplay{i} = (long long)({tok});'
                         for i, tok in enumerate(tokens))
        cpp.write_text((PREAMBLE % {'count': len(tokens)})
                       + '\nusing namespace JSC;\n' + defs + '\n')

        r = subprocess.run([CLANG, '-O2', '-c', '-o', obj] + flags + [cpp],
                           capture_output=True, text=True)
        entries_path.write_text(bak.read_text())
        bak.unlink()
        if r.returncode != 0:
            # Keep every attempt's complete log; a later attempt may fail on a
            # different token set, so the last log alone can hide the failing
            # entry that a previous attempt would have diagnosed.
            log = entries_path.parent / 'spiceos-fold-replay.log'
            with open(log, 'a') as f:
                f.write('\n===== attempt =====\n')
                f.write(r.stderr)
            print(f'eval TU failed; log: {log}')
            return 1

        nm = subprocess.run([NM, obj], capture_output=True, text=True).stdout
        # Keep the symbol's type: with -fdata-sections each folded value lives
        # in its own .data.spiceosReplayN/.bss.spiceosReplayN section, so a single
        # '-j .data' dump misses everything. Recover per-symbol section names
        # and dump each one.
        addrs = {}
        sections = {}
        for line in nm.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[2].startswith('spiceosReplay'):
                addrs[parts[2]] = int(parts[0], 16)
                sections[parts[2]] = parts[1]

        def section_type_to_name(t):
            # nm lowercase = weak (BSS-ish); uppercase D = data.
            if t in ('D', 'R'):
                return f'.data.{t}'
            return None

        # With -fdata-sections every folded value lives in its own
        # .data.spiceosReplayN/.bss.spiceosReplayN section, and each section's
        # dump restarts at address 0 — so map values per section, keyed by
        # symbol, instead of one global bytemap.
        values = {}
        for i, tok in enumerate(tokens):
            sym = f'spiceosReplay{i}'
            if sym not in addrs:
                print(f'missing symbol {sym}')
                return 1
            if sections.get(sym) in ('B', 'b'):
                # bss => zero-initialized, the value is legitimately 0.
                values[tok] = 0
                continue
            rd = subprocess.run([OBJDUMP, '-s', '-j', f'.data.{sym}', obj],
                                capture_output=True, text=True).stdout
            data = bytearray(8)
            for line in rd.splitlines():
                m = re.match(r'\s*([0-9a-f]+)\s((?:[0-9a-f]{2,8} ){1,4})', line)
                if not m:
                    continue
                base = int(m.group(1), 16)
                raw = bytes.fromhex(m.group(2).replace(' ', ''))
                for k, b in enumerate(raw):
                    if base + k < 8:
                        data[base + k] = b
            values[tok] = struct.unpack('<q', bytes(data))[0]



        for tok, v in values.items():
            text = text.replace(tok + ',', f'{v},')
        entries_path.write_text(text)
        total += len(values)
    cpp.unlink()
    print(f'folded {total} symbolic replay tokens into literals')
    return 0


if __name__ == '__main__':
    argv = sys.argv[1:]
    extra = None
    if '--' in argv:
        i = argv.index('--')
        extra = argv[i + 1:]
        argv = argv[:i]
    entries = Path(argv[0])
    build = Path(argv[1]) if len(argv) > 1 else entries.parent.parent.parent.parent / 'build'
    runtime_dir = Path(argv[2]) if len(argv) > 2 else (build.parent.parent / 'webkit-runtime').resolve()
    sys.exit(main(entries, build, runtime_dir, extra))
