#!/usr/bin/env python3
"""Stage Cairo and Pixman for the SpiceOS software graphics port."""

import argparse
import hashlib
import os
from pathlib import Path
import tarfile
import tempfile

from probe_newlib_runtime import FLAGS, ROOT, run


PIXMAN = ('pixman-0.46.4', 'd09c44ebc3bd5bee7021c79f922fe8fb2fb57f7320f55e97ff9914d2346a591c')
CAIRO = ('cairo-1.18.4', '445ed8208a6e4823de1226a74ca319d3600e83f6369f99b14265006599c32ccb')


def unpack(archive, staging, package):
    name, expected = package
    with archive.open('rb') as stream:
        if hashlib.file_digest(stream, 'sha256').hexdigest() != expected:
            raise SystemExit(f'Source checksum mismatch for {name}: {archive}')
        stream.seek(0)
        with tarfile.open(fileobj=stream) as source:
            source.extractall(staging, filter='data')
    return staging / name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--pixman-archive', type=Path, required=True)
    parser.add_argument('--cairo-archive', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    candidate = args.candidate.resolve()
    sdk = args.sdk.resolve() / 'bin'
    sysroot = candidate / 'sysroot'
    target = sysroot / 'usr'
    libc = candidate / 'exec-allocator/libc-exec.a'
    libm = candidate / 'build/libm.a'
    inputs = (libc, libm, target / 'include/spiceos/exec_pthread.h',
              target / 'lib/pkgconfig/freetype2.pc', target / 'lib/pkgconfig/zlib.pc')
    missing = [str(path) for path in inputs if not path.is_file()]
    if missing:
        parser.error('stage the SpiceOS runtime, FreeType, and zlib first. Missing ' + ', '.join(missing))

    output = candidate / 'webcore-cairo'
    output.mkdir(exist_ok=True)
    c_flags = [*FLAGS, '-fPIC', '-D__SPICEOS__=1', '-D_GNU_SOURCE',
               '-isystem', str(target / 'include'), '-include', 'spiceos/exec_pthread.h']
    link_flags = [*FLAGS[:3], '-nostdlib', '-fuse-ld=lld', '-Wl,-e,main',
                  '-Wl,--gc-sections', str(libc), str(libm)]
    cross = output / 'graphics.cross'
    cross.write_text(f"""[binaries]
c = {str(sdk / 'clang')!r}
ar = {str(sdk / 'llvm-ar')!r}
strip = {str(sdk / 'llvm-strip')!r}
pkg-config = 'pkg-config'

[host_machine]
system = 'spiceos'
cpu_family = 'riscv64'
cpu = 'riscv64'
endian = 'little'

[properties]
needs_exe_wrapper = true
sys_root = {str(sysroot)!r}
pkg_config_libdir = {str(target / 'lib/pkgconfig')!r}

[built-in options]
c_args = {c_flags!r}
c_link_args = {link_flags!r}
default_library = 'static'
prefix = '/usr'
libdir = 'lib'
""")

    def checked(command, label):
        result = run(command, output / f'{label}.log', env={**os.environ, 'PKG_CONFIG_PATH': ''})
        if not result['passed']:
            raise SystemExit(f'{label} failed. See {result["log"]}')

    with tempfile.TemporaryDirectory(dir=output) as directory:
        staging = Path(directory)
        pixman = unpack(args.pixman_archive, staging, PIXMAN)
        cairo = unpack(args.cairo_archive, staging, CAIRO)
        patch = ROOT / 'apps/browser/webkit/patches/cairo-1.18.4-typed-pointer-atomics.patch'
        checked(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-d', cairo, '-i', patch], 'cairo-patch')
        alignment = ROOT / 'apps/browser/webkit/patches/cairo-1.18.4-pool-alignment.patch'
        checked(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-d', cairo, '-i', alignment], 'cairo-pool-patch')
        cairo_options = ['-Dfreetype=enabled']
        if (target / 'lib/pkgconfig/fontconfig.pc').is_file():
            cairo_options.append('-Dfontconfig=enabled')
        if (target / 'lib/pkgconfig/libpng.pc').is_file():
            cairo_options.append('-Dpng=enabled')
        for source, options in (
            (pixman, ['-Dtests=disabled', '-Ddemos=disabled']),
            (cairo, cairo_options),
        ):
            build = staging / f'{source.name}-build'
            checked(['meson', 'setup', build, source, '--cross-file', cross,
                     '--buildtype', 'release', '-Dauto_features=disabled', *options], f'{source.name}-configure')
            checked(['meson', 'compile', '-C', build, '-j', str(args.jobs)], f'{source.name}-build')
            checked(['meson', 'install', '-C', build, '--no-rebuild', '--destdir', sysroot], f'{source.name}-install')
    print(f'Staged Cairo and Pixman in {target}')


if __name__ == '__main__':
    main()
