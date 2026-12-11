#!/usr/bin/env python3
"""Build the bundled FreeType for the SpiceOS purecap sysroot."""

import argparse
import os
from pathlib import Path
import shlex

from probe_newlib_runtime import FLAGS, ROOT, run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    candidate = args.candidate.resolve()
    sdk = args.sdk.resolve() / 'bin'
    sysroot = candidate / 'sysroot'
    target = sysroot / 'usr'
    if not (target / 'include/stdio.h').is_file():
        parser.error('stage the SpiceOS newlib sysroot first')
    if not all(path.is_file() for path in (target / 'include/zlib.h', target / 'lib/libz.a')):
        parser.error('stage the target zlib headers and archive first')

    output = candidate / 'freetype'
    output.mkdir(exist_ok=True)
    build = output / 'build'
    flags = shlex.join([*FLAGS, '-isystem', str(target / 'include'), '-D__SPICEOS__=1'])
    configure = [
        'cmake', '--fresh', '-G', 'Ninja', '-S', ROOT / 'third_party/freetype', '-B', build,
        '-DCMAKE_SYSTEM_NAME=Generic', '-DCMAKE_SYSTEM_PROCESSOR=riscv64',
        '-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY',
        f'-DCMAKE_C_COMPILER={sdk / "clang"}',
        f'-DCMAKE_AR={sdk / "llvm-ar"}', f'-DCMAKE_RANLIB={sdk / "llvm-ranlib"}',
        f'-DCMAKE_SYSROOT={sysroot}', f'-DCMAKE_FIND_ROOT_PATH={sysroot}',
        f'-DCMAKE_PREFIX_PATH={target}',
        '-DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY', '-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY',
        '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_C_FLAGS={flags}',
        '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', '-DCMAKE_INSTALL_PREFIX=/usr',
        '-DCMAKE_INSTALL_LIBDIR=lib', '-DBUILD_SHARED_LIBS=OFF',
        '-DFT_REQUIRE_ZLIB=ON', '-DFT_DISABLE_BZIP2=ON', '-DFT_DISABLE_PNG=ON',
        '-DFT_DISABLE_HARFBUZZ=ON', '-DFT_DISABLE_BROTLI=ON',
    ]

    steps = (
        ('configure', configure, None),
        ('build', ['cmake', '--build', build, '--parallel', str(args.jobs)], None),
        ('install', ['cmake', '--install', build], {**os.environ, 'DESTDIR': str(sysroot)}),
    )
    for name, command, env in steps:
        result = run(command, output / f'{name}.log', env=env)
        if not result['passed']:
            raise SystemExit(f'FreeType {name} failed. See {result["log"]}')
    print(f'Staged FreeType in {target}')


if __name__ == '__main__':
    main()
