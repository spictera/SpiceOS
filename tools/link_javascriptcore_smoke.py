#!/usr/bin/env python3
"""Link the SpiceOS JavaScriptCore script and collection probe."""
import argparse
from pathlib import Path
import subprocess

from probe_newlib_runtime import FLAGS, ROOT, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--webkit-build', type=Path, required=True)
    parser.add_argument('--header', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--compile-only', action='store_true')
    args = parser.parse_args()

    build = args.webkit_build.resolve()
    runtime = args.candidate.resolve()
    output = args.output.resolve()
    clang = args.sdk.resolve() / 'clang'
    objcopy = clang.with_name('llvm-objcopy')
    sysroot = runtime / 'sysroot/usr'
    output.mkdir(parents=True, exist_ok=True)

    flags = [clang, *FLAGS, '-mno-relax', '-fPIC', '-I', sysroot / 'include',
             '-I', build / 'JavaScriptCore/Headers']
    objects = []
    for name in ('test_newlib_application', 'test_javascriptcore_smoke'):
        obj = output / f'{name}.o'
        log = output / f'{name}.log'
        if not run([*flags, '-DSPICEOS_NEWLIB_JSC_TEST', '-c', ROOT / f'tools/{name}.c',
                    '-o', obj], log)['passed']:
            raise SystemExit(f'Smoke probe compilation failed. See {log}')
        objects.append(obj)
    if args.compile_only:
        return

    query = subprocess.check_output(
        ['ninja', '-C', build, '-t', 'query', 'Source/JavaScriptCore/JavaScriptCoreJIT'], text=True)
    companion = [build / entry for line in query.splitlines() if
                 'JavaScriptCoreJIT.dir/' in (entry := line.strip()) and entry.endswith('.obj')]
    if not companion:
        raise SystemExit('JavaScriptCoreJIT has no companion objects in the configured build')
    libs = [build / 'lib' / f'lib{name}.a' for name in ('JavaScriptCore', 'WTF', 'bmalloc')]
    libs += [sysroot / 'lib' / f'lib{name}.a' for name in ('icui18n', 'icuuc', 'icudata')]
    libs += [runtime / name for name in ('cxx/libcxx-exec.a', 'exec-allocator/libc-exec.a', 'build/libm.a')]
    missing = [path for path in [args.header, *companion, *libs] if not path.is_file()]
    if missing:
        raise SystemExit(f'Build the JavaScriptCore and JavaScriptCoreJIT targets first. Missing {missing[0]}')

    elf = output / 'jsc-smoke.elf'
    link_log = output / 'link.log'
    if not run([clang, *FLAGS, '-mno-relax', '-nostdlib', '-static', '-fPIC', '-fuse-ld=lld',
                '-T', ROOT / 'apps/common/program.ld', '-Wl,--build-id=none,--gc-sections',
                '-Xlinker', '-Map', '-Xlinker', output / 'jsc-smoke.map', args.header.resolve(),
                *objects, *companion, '-Wl,--start-group', *libs, '-Wl,--end-group', '-o', elf],
               link_log)['passed']:
        raise SystemExit(f'Smoke probe link failed. See {link_log}')
    image = output / 'jsc-smoke.bin'
    subprocess.run([objcopy, '-O', 'binary', elf, image], check=True)
    print(image)


if __name__ == '__main__':
    main()
