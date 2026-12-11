#!/usr/bin/env python3
"""Build SQLite's rollback-journal VFS for the SpiceOS purecap sysroot."""

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from probe_newlib_runtime import FLAGS, ROOT, run


VERSION = '3.46.1'
PATCH = ROOT / f'apps/browser/webkit/patches/sqlite-{VERSION}-spiceos-vfs.patch'


def build_step(command, log, *, cwd=None):
    with log.open('w') as stream:
        result = subprocess.run(command, cwd=cwd, stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f'SQLite build failed. See {log}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True, help='Unmodified SQLite source tree')
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    source, candidate = args.source.resolve(), args.candidate.resolve()
    if not (source / 'VERSION').is_file() or (source / 'VERSION').read_text().strip() != VERSION:
        parser.error(f'provide SQLite {VERSION} sources')
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    sysroot = candidate / 'sysroot/usr'
    if not (sysroot / 'include/spiceos/exec_pthread.h').is_file():
        parser.error('build the SpiceOS newlib adapter first')
    sdk = args.sdk.resolve() / 'bin'
    output = candidate / 'sqlite'
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as directory:
        staging = Path(directory)
        tree = staging / 'source'
        host = staging / 'host'
        host.mkdir()
        shutil.copytree(source, tree, ignore=shutil.ignore_patterns('.git'))
        build_step(['patch', '--batch', '--forward', '--fuzz=0', '-p1', '-i', PATCH],
                   output / 'patch.log', cwd=tree)
        build_step([tree / 'configure', '--disable-tcl'], output / 'configure.log', cwd=host)
        build_step(['make', '-j', str(args.jobs), 'sqlite3.c'], output / 'amalgamation.log', cwd=host)
        obj = staging / 'sqlite3.o'
        archive = staging / 'libsqlite3.a'
        compile_result = run([
            sdk / 'clang', *FLAGS, f'--sysroot={sysroot.parent}', '-isystem', sysroot / 'include',
            '-D_GNU_SOURCE', '-D__SPICEOS__=1', '-DHAVE_MALLOC_H=1', '-DHAVE_MALLOC_USABLE_SIZE=1',
            '-DSQLITE_OMIT_LOAD_EXTENSION', '-DSQLITE_OMIT_WAL', '-DSQLITE_MAX_MMAP_SIZE=0',
            '-DSQLITE_THREADSAFE=1', '-include', 'spiceos/exec_pthread.h',
            '-c', host / 'sqlite3.c', '-o', obj,
        ], output / 'compile.log')
        if not compile_result['passed']:
            raise SystemExit(f'SQLite compile failed. See {compile_result["log"]}')
        subprocess.run([sdk / 'llvm-ar', 'rcs', archive, obj], check=True)
        (sysroot / 'lib').mkdir(exist_ok=True)
        for filename in ('sqlite3.h', 'sqlite3ext.h'):
            (host / filename).replace(sysroot / 'include' / filename)
        archive.replace(sysroot / 'lib' / archive.name)
    print(f'Staged SQLite {VERSION} in {sysroot}')


if __name__ == '__main__':
    main()
