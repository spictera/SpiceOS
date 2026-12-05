"""Evaluate symbolic offlineasm replay tokens into literals.

PurecapOffsetTableEntries.h replays entries of LLIntDesiredOffsets.h. The
layout-probe entries are already literal, but OFFLINE_ASM_* entries are
symbolic and would drag the whole JSC header set into the replay TU.
asm.rb never executes the extractor binary; the values only need to exist as
.rodata bytes. Compile a small eval TU with the extractor's exact flags
(compiler folds the constexpr/offsetof expressions) and rewrite the entries
header with the folded literal values.
"""
import re
import struct
import subprocess
import sys
from pathlib import Path


def extractor_flags(build: Path):
    target = 'Source/JavaScriptCore/CMakeFiles/LLIntOffsetsExtractor.dir/llint/LLIntOffsetsExtractor.cpp.obj'
    cmd = subprocess.run(['ninja', '-t', 'commands', target], cwd=build,
                         capture_output=True, text=True).stdout
    lines = [l for l in cmd.split('\n')
             if 'clang++' in l and '-c' in l and 'LLIntOffsetsExtractor.cpp' in l]
        return []

    import shlex
    parts = shlex.split(lines[-1])
    flags = []
    skip = False
    started = False
    for p in parts:
        if not started:
            if p.endswith('clang++'):
                started = True
            continue
        if skip:
            flags.append(p); skip = False
            continue
        if p in ('-MF', '-MT', '-o'):
            skip = True
            continue
        if p.startswith(('-MF', '-MT')) or p.startswith('-o'):
            continue
        if p in ('-c', '-MD'):
            continue
        if p.endswith(('.cpp.obj', '.cpp', '.o', '.obj.d')):
            continue
        flags.append(p)
    flags = [f for f in flags if 'cpp.obj' not in f]
    return flags


def main(entries_path: Path, build: Path, runtime_dir: Path | None = None,
         extra_flags=None):
    text = entries_path.read_text()
    if 'OFFLINE_ASM_' not in text and 'sizeof(' not in text and 'constValue' not in text:
        print('entries already literal')
        return 0

    tokens = re.findall(r'((?:OFFLINE_ASM_(?:OFFSETOF|SIZEOF|CONST)\([^;]*?\))|(?:sizeof\([A-Za-z_][A-Za-z0-9_:]*\))|(?:constValue[0-9]+))\s*(?=[,\n])', text)
    if not tokens:
        print('no symbolic tokens found')
        return 0

    decls = '\n'.join(f'extern "C" long long spiceosReplay{i};' for i in range(len(tokens)))
    defs = '\n'.join(f'extern "C" long long spiceosReplay{i} = (long long)({tok});'
                     for i, tok in enumerate(tokens))
    cpp = entries_path.parent / 'spiceos_replay_eval.cpp'
    # stub out the symbolic entries so the eval TU compiles with literals only
    stub = re.sub(r'((?:OFFLINE_ASM_(?:OFFSETOF|SIZEOF|CONST)\([^;]*?\))|(?:sizeof\([A-Za-z_][A-Za-z0-9_:]*\))|(?:constValue[0-9]+))', '0', text)
    bak = entries_path.with_suffix('.h.bak')
    bak.write_text(text)
    entries_path.write_text(stub)
    preamble = '''
#include "PurecapFrameLayout.h"
#include "FixedVector.h"
#include "UnlinkedCodeBlock.h"
#include "LLIntDesiredOffsets.h"
// offlineasm accessors, same definitions LLIntOffsetsExtractor.cpp uses
#define OFFLINE_ASM_OFFSETOF(clazz, field) (static_cast<int64_t>(__builtin_offsetof(clazz, field)))
#define OFFLINE_ASM_SIZEOF(clazz) (static_cast<int64_t>(sizeof(clazz)))
#define OFFLINE_ASM_CONST(expr) (static_cast<int64_t>(expr))
#define VALUE_PROFILE_MAX_BINS ValueProfile::kMaxNumberOfBins
namespace JSC {
using ArgumentValueProfileFixedVector = WTF::FixedVector<ArgumentValueProfile>;
using BinaryArithProfileFixedVector = WTF::FixedVector<BinaryArithProfile>;
using UnaryArithProfileFixedVector = WTF::FixedVector<UnaryArithProfile>;
using UnlinkedSimpleJumpTableFixedVector = WTF::FixedVector<UnlinkedSimpleJumpTable>;
using UnlinkedStringJumpTableFixedVector = WTF::FixedVector<UnlinkedStringJumpTable>;
using Int32FixedVector = WTF::FixedVector<int32_t>;
using Int64FixedVector = WTF::FixedVector<uint64_t>;
using VoidPointerFixedVector = WTF::FixedVector<void*>;
using CodeBlockExecutableMemoryHandle = void;
struct CallSlot { void* m_calleeOrExecutable; void* m_codeBlock; void* m_callLinkInfo; void* m_lastSeenCallee; };
struct CodeBlock;
}
using namespace JSC;
using namespace WTF;
using UnlinkedStringJumpTableFixedVector = WTF::FixedVector<UnlinkedStringJumpTable>;
'''
    cpp.write_text(preamble + '\n' + decls + '\n' + defs + '\n')

    obj = entries_path.parent / 'spiceos_replay_eval.o'
    flags = list(extra_flags or []) + ['-I', str(entries_path.parent)]
    try:
        ninja_flags = extractor_flags(build)
    except Exception:
        ninja_flags = []
    if ninja_flags:
        # Prefer the extractor's full include set; keep user extras (runtime -I)
        flags = [f for f in ninja_flags] + [f for f in flags if f not in ninja_flags]
    r = subprocess.run(['/home/daleto/cheri/output/sdk/bin/clang++', '-O2', '-c', '-o', obj]
                       + flags + [cpp], capture_output=True, text=True)
    entries_path.write_text(bak.read_text())
    bak.unlink()
    if r.returncode != 0:
        print(r.stderr[-4000:])
        return 1

    nm = subprocess.run(['/home/daleto/cheri/output/sdk/bin/llvm-nm', obj],
                        capture_output=True, text=True).stdout
    addrs = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2].startswith('spiceosReplay'):
            addrs[parts[2]] = int(parts[0], 16)

    rd = subprocess.run(['/home/daleto/cheri/output/sdk/bin/llvm-objdump', '-s', '-j', '.data', obj],
                        capture_output=True, text=True).stdout
    bytemap = {}
    for line in rd.splitlines():
        m = re.match(r'\s*([0-9a-f]+)\s((?:[0-9a-f]{2,8} ){1,4})', line)
        if not m:
            continue
        base = int(m.group(1), 16)
        for k, b in enumerate(bytes.fromhex(m.group(2).replace(' ', ''))):
            bytemap[base + k] = b

    values = {}
    for i, tok in enumerate(tokens):
        sym = f'spiceosReplay{i}'
        if sym not in addrs:
            print(f'missing symbol {sym}')
            return 1
        a = addrs[sym]
        values[tok] = struct.unpack('<q', bytes(bytemap.get(a + k, 0) for k in range(8)))[0]

    for tok, v in values.items():
        text = text.replace(tok + ',', f'{v},')
    entries_path.write_text(text)
    obj.unlink()
    cpp.unlink()
    print(f'folded {len(values)} symbolic replay tokens into literals')
    return 0


if __name__ == '__main__':
    if '--' in sys.argv:
        i = sys.argv.index('--')
        sys.exit(main(Path(sys.argv[1]), Path(sys.argv[2]) if i > 2 else None,
                      None, sys.argv[i+1:]))
    sys.exit(main(Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]) if len(sys.argv) > 3 else None))
