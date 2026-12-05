"""Evaluate symbolic offlineasm replay tokens into literals.

PurecapOffsetTableEntries.h currently replays every entry of
LLIntDesiredOffsets.h's offsetExtractorTable. Layout-probe entries are already
literal, but OFFLINE_ASM_OFFSETOF/SIZEOF/CONST expr entries are symbolic and
would drag the whole JSC header set into the replay TU (causing duplicate
#-include redefinitions). asm.rb never executes the extractor binary, so the
values only need to exist as .rodata bytes. Evaluate them with the native
compiler here and rewrite the entries header with literals.
"""
import re
import struct
import subprocess
import sys
from pathlib import Path


def main(entries_path: Path, cflags):
    text = entries_path.read_text()
    if 'OFFLINE_ASM_' not in text:
        print('entries already literal')
        return 0

    # collect symbolic tokens
    tokens = re.findall(r'(OFFLINE_ASM_(?:OFFSETOF|SIZEOF|CONST)\([^;]*?\))\s*,', text)
    if not tokens:
        print('no symbolic tokens found')
        return 0

    # one translation unit defining the needed names as extern variables, so a
    # native compiler folds each expression with the real JSC headers.
    decls = '\n'.join(f'extern "C" long long spiceosReplay{i};' for i in range(len(tokens)))
    defs = '\n'.join(f'extern "C" long long spiceosReplay{i} = (long long)({tok});'
                     for i, tok in enumerate(tokens))
    cpp = entries_path.parent / 'spiceos_replay_eval.cpp'
    cpp.write_text('#include "PurecapOffsetTableEntries.h"\n' + decls + '\n' + defs + '\n')

    # temporarily strip the symbolic entries so the eval TU sees only literals
    # (avoids needing OFFLINE_ASM_* macros): replace each token with 0 for the
    # eval pass, then re-evaluate.
    stub = re.sub(r'OFFLINE_ASM_(?:OFFSETOF|SIZEOF|CONST)\([^;]*?\)', '0', text)
    entries_path.with_suffix('.h.bak').write_text(text)
    entries_path.write_text(stub)

    r = subprocess.run(['/home/daleto/cheri/output/sdk/bin/clang++',
                        '-std=c++20', '-S', '-o', '/dev/null'] + list(cflags)
                       + ['-DSTATICALLY_LINKED_EXECUTABLE', cpp], capture_output=True, text=True)
    entries_path.write_text(entries_path.with_suffix('.h.bak').read_text())
    entries_path.with_suffix('.h.bak').unlink()
    if r.returncode != 0:
        print(r.stderr[:4000])
        return 1

    # Not an executable path: use constexpr folding via -emit-llvm and read
    # global initializers instead. Simpler: compile to object with -O2 and read
    # .data values for each spiceosReplay symbol.
    obj = entries_path.parent / 'spiceos_replay_eval.o'
    r = subprocess.run(['/home/daleto/cheri/output/sdk/bin/clang++',
                        '-std=c++20', '-O2', '-c', '-o', obj] + list(cflags)
                       + ['-DSTATICALLY_LINKED_EXECUTABLE', cpp], capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stderr[:4000])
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
    # parse hexdump into byte map
    bytemap = {}
    for line in rd.splitlines():
        m = re.match(r'\s*([0-9a-f]+)\s((?:[0-9a-f]{2,8} ){1,4})', line)
        if not m:
            continue
        base = int(m.group(1), 16)
        hexdata = m.group(2).replace(' ', '')
        for k, b in enumerate(bytes.fromhex(hexdata)):
            bytemap[base + k] = b

    values = {}
    for i, tok in enumerate(tokens):
        sym = f'spiceosReplay{i}'
        if sym not in addrs:
            print(f'missing symbol {sym}')
            return 1
        a = addrs[sym]
        values[tok] = struct.unpack('<q', bytes(bytemap.get(a + k, 0) for k in range(8)))[0]

    for tok, v in tokens and values.items():
        text = text.replace(tok + ',', f'{v},')
    entries_path.write_text(text)
    obj.unlink()
    cpp.unlink()
    print(f'folded {len(values)} symbolic replay tokens into literals')
    return 0


if __name__ == '__main__':
    sys.exit(main(Path(sys.argv[1]), sys.argv[2:]))
