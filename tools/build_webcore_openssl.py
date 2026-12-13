#!/usr/bin/env python3
"""Stage the OpenSSL backend for SpiceOS WebCore and PAL."""

import argparse
import hashlib
import os
from pathlib import Path
import shlex
import tarfile
import tempfile

from probe_newlib_runtime import FLAGS, ROOT, run


VERSION = '3.5.10'
CHECKSUM = '809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')

    sdk = args.sdk.resolve()
    candidate = args.candidate.resolve()
    sysroot = candidate / 'sysroot'
    target_headers = sysroot / 'usr/include'
    if not (target_headers / 'spiceos/exec_entropy.h').is_file():
        parser.error('stage the SpiceOS newlib runtime first')

    output = candidate / 'openssl'
    output.mkdir(exist_ok=True)
    flags = [*FLAGS[:3], '-O2', f'--sysroot={sysroot}', '-nostdinc',
             '-isystem', str(sdk / 'lib/clang/17/include'),
             '-isystem', str(target_headers), '-D__SPICEOS__=1',
             '-D_GNU_SOURCE', '-DNO_SYSLOG', '-include', 'spiceos/exec_pthread.h']
    env = {**os.environ, 'CC': str(sdk / 'bin/clang'), 'AR': str(sdk / 'bin/llvm-ar'),
           'RANLIB': str(sdk / 'bin/llvm-ranlib'), 'CFLAGS': shlex.join(flags)}

    def checked(command, label, directory):
        result = run(command, output / f'stage-{label}.log', cwd=directory, env=env)
        if not result['passed']:
            raise SystemExit(f'OpenSSL {label} failed. See {result["log"]}')

    with tempfile.TemporaryDirectory(dir=output) as temp:
        staging = Path(temp)
        with args.archive.open('rb') as stream:
            if hashlib.file_digest(stream, 'sha256').hexdigest() != CHECKSUM:
                raise SystemExit(f'Source checksum mismatch for {args.archive}')
            stream.seek(0)
            with tarfile.open(fileobj=stream) as archive:
                archive.extractall(staging, filter='data')
        source = staging / f'openssl-{VERSION}'
        patch = ROOT / f'apps/browser/webkit/patches/openssl-{VERSION}-spiceos.patch'
        checked(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', patch], 'patch', source)
        build = staging / 'target'
        build.mkdir()
        checked(['perl', source / 'Configure', 'linux-generic64',
                 'no-asm', 'no-shared', 'no-dso', 'no-sock', 'no-dgram', 'no-async',
                 'no-tests', 'no-apps', 'no-module', 'no-quic', 'no-ui-console',
                 'no-posix-io', 'no-afalgeng', '--with-rand-seed=getrandom',
                 '--prefix=/usr', '--libdir=lib'], 'configure', build)
        checked(['make', '-j', str(args.jobs), 'build_libs'], 'build', build)
        checked(['make', 'install_dev', f'DESTDIR={sysroot}'], 'install', build)

    print(f'Staged OpenSSL {VERSION} in {sysroot / "usr"}')


if __name__ == '__main__':
    main()
