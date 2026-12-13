#!/usr/bin/env python3
"""Cross-build the image codec libraries required by SpiceOS WebCore."""

import argparse
import hashlib
import os
from pathlib import Path
import shlex
import tarfile
import tempfile

from probe_newlib_runtime import FLAGS, ROOT, run


CODECS = (
    ('libpng-1.6.59', '86a3e4b501f7f50e392c4e456ea158893e9a595b1c63eb88c7bb9f6cf8772dad',
     ('-DPNG_SHARED=OFF', '-DPNG_TESTS=OFF', '-DPNG_TOOLS=OFF', '-DPNG_HARDWARE_OPTIMIZATIONS=OFF')),
    ('libjpeg-turbo-3.2.1', 'c27ad72a68da151177929aa969ae773a2da5ac2af9ce946079314fdac8cece7f',
     ('-DENABLE_SHARED=OFF', '-DWITH_TOOLS=OFF', '-DWITH_TESTS=OFF', '-DWITH_SIMD=OFF', '-DWITH_TURBOJPEG=OFF')),
    ('libwebp-1.6.0', 'e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564',
     ('-DWEBP_ENABLE_SIMD=OFF', '-DWEBP_USE_THREAD=OFF',
      *('-DWEBP_BUILD_' + feature + '=OFF' for feature in (
          'ANIM_UTILS', 'CWEBP', 'DWEBP', 'GIF2WEBP', 'IMG2WEBP', 'VWEBP',
          'WEBPINFO', 'LIBWEBPMUX', 'WEBPMUX', 'EXTRAS')))),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/apricote/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--archives', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')

    sdk = args.sdk.resolve()
    candidate = args.candidate.resolve()
    sysroot = candidate / 'sysroot'
    target = sysroot / 'usr'
    if not (target / 'lib/libz.a').is_file():
        parser.error('stage the SpiceOS runtime and target zlib first')

    output = candidate / 'image-codecs'
    output.mkdir(exist_ok=True)
    compiler = sdk / 'bin/clang'
    resource_dir = sdk / 'lib/clang/17/include'
    flags = shlex.join([*FLAGS, '-nostdinc', '-isystem', str(resource_dir),
                        '-isystem', str(target / 'include'), '-D_GNU_SOURCE'])
    common = [
        '-G', 'Ninja', '-DCMAKE_SYSTEM_NAME=Generic',
        '-DCMAKE_SYSTEM_PROCESSOR=riscv64', '-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY',
        f'-DCMAKE_C_COMPILER={compiler}', f'-DCMAKE_AR={sdk / "bin/llvm-ar"}',
        f'-DCMAKE_RANLIB={sdk / "bin/llvm-ranlib"}', f'-DCMAKE_SYSROOT={sysroot}',
        f'-DCMAKE_C_FLAGS={flags}', f'-DCMAKE_FIND_ROOT_PATH={sysroot}',
        f'-DCMAKE_PREFIX_PATH={target}',
        '-DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER', '-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY',
        '-DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY', '-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY',
        '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_POSITION_INDEPENDENT_CODE=ON',
        '-DCMAKE_INSTALL_PREFIX=/usr', '-DCMAKE_INSTALL_LIBDIR=lib', '-DBUILD_SHARED_LIBS=OFF',
    ]

    def checked(command, label, env=None):
        result = run(command, output / f'{label}.log', env=env)
        if not result['passed']:
            raise SystemExit(f'{label} failed. See {result["log"]}')

    with tempfile.TemporaryDirectory(dir=output) as temp:
        staging = Path(temp)
        for name, checksum, options in CODECS:
            archive = args.archives / f'{name}.tar.gz'
            with archive.open('rb') as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != checksum:
                    raise SystemExit(f'Source checksum mismatch for {archive}')
                stream.seek(0)
                with tarfile.open(fileobj=stream) as source:
                    source.extractall(staging, filter='data')
            build = staging / f'{name}-build'
            checked(['cmake', '-S', staging / name, '-B', build, *common, *options], f'{name}-configure')
            checked(['cmake', '--build', build, '--parallel', str(args.jobs)], f'{name}-build')
            checked(['cmake', '--install', build, '--prefix', '/usr'],
                    f'{name}-install', env={**os.environ, 'DESTDIR': str(sysroot)})
            if name.startswith('libpng-'):
                # The generic CMake target installs libpng.a, while libpng.pc
                # uses the versioned Unix library name.
                png_archive = target / 'lib/libpng16.a'
                if not png_archive.exists():
                    png_archive.symlink_to('libpng.a')

    print(f'Staged PNG, JPEG, and WebP in {target}')


if __name__ == '__main__':
    main()
