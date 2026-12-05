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
import re
import shlex
import struct
import subprocess
import sys
from pathlib import Path

CLANG = '/home/daleto/cheri/output/sdk/bin/clang++'
NM = '/home/daleto/cheri/output/sdk/bin/llvm-nm'
OBJDUMP = '/home/daleto/cheri/output/sdk/bin/llvm-objdump'

PREAMBLE = '''#include "PurecapFrameLayout.h"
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
'''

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
    if not lines:
        return []
    parts = shlex.split(lines[-1])
    flags = []
    skip = False
    for p in parts:
        if not started(p):
            continue
        if skip:
            flags.append(p)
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


def started(p):
    return True


def flags_from_layout(build: Path):
    f = build.parent.parent / 'webkit-runtime' / 'layout-flags.json'
    if not f.exists():
        return []
    return [x for x in json.loads(f.read_text())
            if x and not x.endswith(('.cpp', '.o', '.obj.d')) and 'cpp.obj' not in x]


def main(entries_path: Path, build: Path, runtime_dir: Path | None = None,
         extra_flags=None):
    text = entries_path.read_text()
    if 'OFFLINE_ASM_' not in text and 'sizeof(' not in text and 'constValue' not in text:
        print('entries already literal')
        return 0

    tokens = re.findall(TOKEN_RE, text)
    if not tokens:
        print('no symbolic tokens found')
        return 0

    flags = (flags_from_file(build) or flags_from_ninja(build)
             or flags_from_layout(build))
    if extra_flags:
        flags += [f for f in extra_flags if f not in flags]
    if runtime_dir:
        flags += ['-I', str(runtime_dir.resolve())]
    flags += ['-I', str(entries_path.parent)]
    flags.append('-DSTATICALLY_LINKED_EXECUTABLE')

    stub = re.sub(TOKEN_RE.rstrip(r'\s*(?=[,\n])'), '0', text)
    bak = entries_path.with_suffix('.h.bak')
    bak.write_text(text)
    entries_path.write_text(stub)

    decls = '\n'.join(f'extern "C" long long spiceosReplay{i};' for i in range(len(tokens)))
    defs = '\n'.join(f'extern "C" long long spiceosReplay{i} = (long long)({tok});'
                     for i, tok in enumerate(tokens))
    cpp = entries_path.parent / 'spiceos_replay_eval.cpp'
    cpp.write_text(PREAMBLE + '\n' + decls + '\n' + defs + '\n')

    obj = entries_path.parent / 'spiceos_replay_eval.o'
    r = subprocess.run([CLANG, '-O2', '-c', '-o', obj] + flags + [cpp],
                       capture_output=True, text=True)
    entries_path.write_text(bak.read_text())
    bak.unlink()
    if r.returncode != 0:
        print(r.stderr[-4000:])
        return 1

    nm = subprocess.run([NM, obj], capture_output=True, text=True).stdout
    addrs = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2].startswith('spiceosReplay'):
            addrs[parts[2]] = int(parts[0], 16)

    rd = subprocess.run([OBJDUMP, '-s', '-j', '.data', obj],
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
    argv = sys.argv[1:]
    extra = None
    if '--' in argv:
        i = argv.index('--')
        extra = argv[i + 1:]
        argv = argv[:i]
    entries = Path(argv[0])
    build = Path(argv[1]) if len(argv) > 1 else Path('.')
    runtime_dir = Path(argv[2]) if len(argv) > 2 else None
    sys.exit(main(entries, build, runtime_dir, extra))
