#!/usr/bin/env python3
"""Build the pinned Whisper v1.5.4 CPU prototype for SPICEOS."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]
ARCHIVE_SHA256 = '06eed84de310fdf5408527e41e863ac3b80b8603576ba0521177464b1b341a3a'
PREFIX = 'whisper.cpp-1.5.4'
C_SOURCES = ('ggml.c', 'ggml-alloc.c', 'ggml-backend.c', 'ggml-quants.c')
HEADERS = ('ggml.h', 'ggml-alloc.h', 'ggml-backend.h', 'ggml-backend-impl.h',
           'ggml-impl.h', 'ggml-quants.h', 'whisper.h')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path, help='upstream v1.5.4 source tar.gz')
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--runtime', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/whisper')
    options = parser.parse_args()
    archive = options.archive.resolve()
    if hashlib.sha256(archive.read_bytes()).hexdigest() != ARCHIVE_SHA256:
        parser.error('archive does not match the pinned v1.5.4 source')
    runtime, sdk, output = (p.resolve() for p in (options.runtime, options.sdk, options.output))
    cxx = runtime / 'cxx'
    if not (cxx / 'libcxx-exec.a').is_file():
        parser.error('build the newlib-cxx target first')
    output.mkdir(parents=True, exist_ok=True)
    source = output / 'source'
    source.mkdir(exist_ok=True)
    with tarfile.open(archive) as tar:
        for name in (*C_SOURCES, *HEADERS, 'whisper.cpp', 'LICENSE'):
            with tar.extractfile(f'{PREFIX}/{name}') as data, (source / name).open('wb') as dest:
                shutil.copyfileobj(data, dest)
    subprocess.run(['patch', '--batch', '-p1', '-i', ROOT / 'apps/whisper/serial.patch'],
                   cwd=source, check=True)

    bin_dir = sdk / 'bin'
    include = runtime / 'sysroot/usr/include'
    libcxx = sdk.parents[1] / 'llvm-project/libcxx'
    resource = Path(subprocess.check_output([bin_dir / 'clang', '-print-resource-dir'],
                                           text=True).strip())
    flags = ['--target=riscv64-unknown-elf', '-march=rv64gxcheri', '-mabi=l64pc128',
             '-mno-relax', '-O2', '-fPIC', '-ffreestanding', '-fno-builtin',
             '-ffunction-sections', '-fdata-sections', '-nostdinc', '-I', source,
             '-I', ROOT / 'apps/whisper', '-iquote', ROOT,
             '-isystem', include, '-isystem', resource / 'include']
    pthread = ['-include', include / 'spiceos/exec_pthread.h']
    objects = []
    for path in (*(source / name for name in C_SOURCES), source / 'whisper.cpp',
                 libcxx / 'src/string.cpp', ROOT / 'apps/whisper/main.c',
                 ROOT / 'apps/whisper/alignment.c', ROOT / 'apps/common/program_header.S'):
        obj = output / f'{path.stem}.o'
        options = flags[:]
        compiler = bin_dir / 'clang'
        if path.suffix == '.cpp':
            compiler = bin_dir / 'clang++'
            options = ['-I', cxx / 'include', '-isystem', libcxx / 'include', *options,
                       '-std=c++23', '-D_DEFAULT_SOURCE', '-fno-exceptions', '-fno-threadsafe-statics',
                       '-fsized-deallocation', '-fuse-cxa-atexit', *pthread,
                       '-include', include / 'stdio.h']
        elif path.name == 'ggml.c':
            options += pthread
        if path.name == 'main.c':
            options += ['-idirafter', ROOT]
        subprocess.run([compiler, *options, '-c', path, '-o', obj], check=True)
        objects.append(obj)
    elf = output / 'whisper.elf'
    subprocess.run([bin_dir / 'clang', *flags, '-nostdlib', '-static', '-fuse-ld=lld',
                    '-T', ROOT / 'apps/common/program.ld', '-Wl,--build-id=none,--gc-sections',
                    *objects, cxx / 'libcxx-exec.a', runtime / 'exec-allocator/libc-exec.a',
                    runtime / 'build/libm.a', '-o', elf], check=True)
    subprocess.run([bin_dir / 'llvm-objcopy', '-O', 'binary', elf, output / 'whisper.bin'],
                   check=True)


if __name__ == '__main__':
    main()
