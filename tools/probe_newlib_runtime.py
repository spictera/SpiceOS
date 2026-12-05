#!/usr/bin/env python3
"""Evaluate pinned upstream newlib for SPICEOS purecap; never install it globally."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import struct
import subprocess
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parent.parent
VERSION = '4.6.0.20260123'
SHA256 = '6ff27e3bf022666f43f7802255be680eeff722ac181b1725d21e2e8318604ee3'
URL = f'https://sourceware.org/pub/newlib/newlib-{VERSION}.tar.gz'
FLAGS = ['--target=riscv64-unknown-elf', '-march=rv64gxcheri', '-mabi=l64pc128',
         '-ffreestanding', '-fno-builtin', '-O2', '-ffunction-sections', '-fdata-sections']


def run(command, log, *, cwd=None, env=None):
    with log.open('w') as stream:
        stream.write(shlex.join(map(str, command)) + '\n')
        stream.flush()
        result = subprocess.run(command, cwd=cwd, env=env, stdout=stream,
                                stderr=subprocess.STDOUT)
    return {'passed': result.returncode == 0, 'exit_code': result.returncode,
            'log': str(log)}



def prepare_purecap_strings(source, cc, resource, logs):
    """Replace the RISC-V string backend with the tested SPICEOS implementations.

    Generated copies belong only to the disposable candidate tree; the source
    of truth stays libc/string.c. Other newlib architectures are untouched.
    """
    shared = (ROOT / 'libc/string.c').read_text()
    machine = source / 'newlib/libc/machine/riscv'
    signatures = {'memcpy': 'void *memcpy(', 'memmove': 'void *memmove(',
                  'memset': 'void *memset(', 'strcmp': 'int strcmp(',
                  'strlen': 'size_t strlen(', 'strcpy': 'char *strcpy(',
                  'memchr': 'void *memchr('}
    generated = []
    for name, signature in signatures.items():
        start = shared.index(signature)
        opening = shared.index('{', start)
        depth, end = 1, opening + 1
        while depth:
            depth += (shared[end] == '{') - (shared[end] == '}')
            end += 1
        text = ('/* Generated from SPICEOS libc/string.c; do not edit. */\n'
                '#include <stddef.h>\n#include <stdint.h>\n'
                'typedef void *CopyPointer __attribute__((may_alias));\n'
                'void *memcpy(void *,const void *,size_t);\n' + shared[start:end] + '\n')
        if name in ('memset', 'strcmp'):
            # Upstream lists these as .S files. Generate purecap assembly with
            # the same compiler, rather than keeping integer-ABI handwritten asm.
            cfile = logs / f'generated-{name}.c'
            cfile.write_text(text)
            result = run([str(cc), *FLAGS, '-nostdinc', '-isystem', resource / 'include',
                '-S', cfile, '-o', machine / f'{name}.S'], logs / f'generate-{name}.log')
            if not result['passed']:
                raise RuntimeError(f'failed to generate purecap {name}')
        else:
            (machine / f'{name}.c').write_text(text)
        generated.append(name)
    for name in ('memcpy-asm.S', 'memmove-asm.S'):
        (machine / name).write_text('/* Copy backend is supplied by the shared purecap C implementation. */\n')
    for name in ('stpcpy.c', 'memrchr.c'):
        portable = (source / 'newlib/libc/string' / name).read_text()
        (machine / name).write_text(portable.replace('#include "local.h"',
            '#include "../../string/local.h"'))
    return {'path': str(ROOT / 'libc/string.c'),
            'sha256': hashlib.sha256(shared.encode()).hexdigest(),
            'generated_machine_functions': generated,
            'portable_upstream_functions': ['stpcpy', 'memrchr']}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--archive', type=Path, help='Use a local official archive (offline)')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--patched', action='store_true', help='Evaluate the experimental SPICEOS purecap foundation patch')
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    output = (args.output or ROOT / ('build/runtime/newlib-purecap' if args.patched else 'build/runtime/newlib')).resolve()
    output.mkdir(parents=True, exist_ok=True)
    logs = output / 'logs'
    logs.mkdir(exist_ok=True)
    sdk = args.sdk.resolve() / 'bin'
    cc = sdk / 'clang'
    resource = Path(subprocess.check_output([cc, '-print-resource-dir'], text=True).strip())
    archive = args.archive.resolve() if args.archive else output / f'newlib-{VERSION}.tar.gz'
    if not archive.exists():
        if args.archive:
            parser.error(f'archive does not exist: {archive}')
        with urllib.request.urlopen(URL, timeout=60) as source, archive.open('wb') as dest:
            shutil.copyfileobj(source, dest)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        parser.error('archive checksum differs from the pinned release')
    cached_archive = output / f'newlib-{VERSION}.tar.gz'
    if archive != cached_archive and not cached_archive.exists():
        shutil.copyfile(archive, cached_archive)
    sources = output / 'sources'
    source = sources / f'newlib-{VERSION}'
    stamp = sources / 'archive.sha256'
    if not stamp.exists():
        if source.exists():
            parser.error('source tree exists without provenance stamp; choose a fresh --output')
        sources.mkdir(exist_ok=True)
        with tarfile.open(archive) as bundle:
            bundle.extractall(sources, filter='data')
        stamp.write_text(SHA256 + '\n')
    elif stamp.read_text().strip() != SHA256:
        parser.error('source provenance stamp differs from the pinned archive')
    patch_metadata = []
    if args.patched:
        for patch_name in ('purecap-foundation.patch','task-reentrancy.patch','purecap-qsort.patch'):
            patch = ROOT / 'libc/newlib/patches' / patch_name
            command = ['patch', '-p1', '--batch', '--forward', '-i', str(patch)]
            dry = subprocess.run([*command, '--dry-run'], cwd=source, capture_output=True)
            if dry.returncode == 0:
                applied = run(command, logs / 'patch.log', cwd=source)
                if not applied['passed']:
                    parser.error('patch application failed; inspect patch.log')
            else:
                reverse = subprocess.run(['patch', '-p1', '--batch', '--reverse', '--dry-run',
                    '-i', str(patch)], cwd=source, capture_output=True)
                if reverse.returncode:
                    parser.error('source does not match either pristine or patched release; choose a fresh output')
            patch_metadata.append({'path': str(patch), 'sha256': hashlib.sha256(patch.read_bytes()).hexdigest()})
        assembly = ROOT / 'libc/riscv/setjmp.S'
        shutil.copyfile(assembly, source / 'newlib/libc/machine/riscv/setjmp.S')
        patch_metadata.append({'path': str(assembly), 'sha256': hashlib.sha256(assembly.read_bytes()).hexdigest()})
        patch_metadata.append(prepare_purecap_strings(source, cc, resource, logs))
    build = output / 'build'
    build.mkdir(exist_ok=True)
    report = {'version': VERSION, 'url': URL, 'sha256': SHA256,
              'compiler': subprocess.check_output([cc, *FLAGS[:3], '--version'], text=True),
              'flags': FLAGS, 'patches': patch_metadata, 'checks': {}, 'ready_for_integration': False,
              'scope': 'Compile/build report only; native subset evidence is recorded separately by the QEMU runner.'}
    checks = report['checks']
    env = os.environ.copy()
    env.update(CC=shlex.join([str(cc), *FLAGS]), AR=str(sdk / 'llvm-ar'),
               RANLIB=str(sdk / 'llvm-ranlib'), CFLAGS='-O2 -ffreestanding -fno-builtin -ffunction-sections -fdata-sections',
               CCAS=shlex.join([str(cc), *FLAGS, '-I', str(build / 'targ-include'),
                   '-I', str(source / 'newlib/libc/include')]))
    checks['configure'] = run([source / 'newlib/configure', '--host=riscv64-unknown-elf',
        '--target=riscv64-unknown-elf', '--disable-multilib', '--disable-dependency-tracking',
        '--disable-newlib-supplied-syscalls', '--enable-newlib-retargetable-locking',
        '--enable-newlib-io-c99-formats', '--enable-newlib-io-long-long',
        f'--prefix={output / "install-not-for-production"}'], logs / 'configure.log', cwd=build, env=env)
    if checks['configure']['passed']:
        checks['target_headers'] = run(['make', 'stmp-targ-include'], logs / 'target-headers.log', cwd=build)
        if checks['target_headers']['passed']:
            include = output / 'sysroot/usr/include'
            shutil.copytree(source / 'newlib/libc/include', include, dirs_exist_ok=True)
            shutil.copytree(build / 'targ-include', include, dirs_exist_ok=True)
            # Newlib headers precede compiler resource headers. The reverse order
            # lets Clang's stdint.h hide failures in newlib's own stdint.h.
            command = [str(cc), *FLAGS, '-nostdinc', '-I', str(include),
                       '-isystem', str(resource / 'include')]
            objects = output / 'probes'
            objects.mkdir(exist_ok=True)
            for name in ['headers', 'layout', 'setjmp', 'offset', 'tls', 'locks'] + (['inttypes'] if args.patched else []):
                checks[name] = run([*command, *(['-fno-data-sections'] if name=='layout' else []), '-c', ROOT / f'libc/newlib/probes/{name}.c',
                    '-o', objects / f'{name}.o'], logs / f'{name}.log')
            if checks['layout']['passed']:
                dump = objects / 'abi-sizes.bin'
                subprocess.run([sdk / 'llvm-objcopy', '--dump-section',
                    f'.rodata={dump}', objects / 'layout.o'], check=True)
                names = ['pointer', 'address', 'size_t', 'time_t', 'off_t', 'reent', 'FILE', 'va_list']
                report['abi_bytes'] = dict(zip(names, struct.unpack('<8I', dump.read_bytes())))
            checks['setjmp_assembly'] = run([*command, '-I',
                source / 'newlib/libc/machine/riscv', '-c',
                source / 'newlib/libc/machine/riscv/setjmp.S', '-o', objects / 'stock-setjmp.o'],
                logs / 'stock-setjmp-assembly.log')
            # Compile the shared replacement independently of newlib header blockers.
            checks['spiceos_strings'] = run([str(cc), *FLAGS, '-nostdinc',
                '-isystem', resource / 'include', '-c', ROOT / 'libc/string.c',
                '-o', objects / 'spiceos-strings.o'], logs / 'spiceos-strings.log')
            checks['library_build'] = run(['make', f'-j{args.jobs}'], logs / 'library-build.log', cwd=build)
    report['required_port_work'] = [
        'Capability-aware intptr_t printf/scanf formats (deliberately unavailable in the foundation patch).',
        'Integrate and test capability-preserving copies and nonlocal jumps throughout the candidate library.',
        'Exec-backed allocator ownership, alignment and reentrant lock hooks.',
        'Per-task _reent/errno lifecycle; compiler TLS support is not scheduler TLS support.',
        'DOS descriptors/stdio, clock and error adapters; unsupported calls must fail honestly.',
        'Native execution tests including tags, varargs, task isolation and concurrency.'
    ]
    report['failed_checks'] = [name for name, result in checks.items() if not result['passed']]
    report_path = output / 'report.json'
    report_path.write_text(json.dumps(report, indent=2) + '\n')
    for name, result in checks.items():
        print(f'{"PASS" if result["passed"] else "FAIL"}: {name}')
    print(f'Evidence: {report_path}')
    print('Not ready for integration: native adapters and execution checks remain.')
    return 1 if report['failed_checks'] else 0


if __name__ == '__main__':
    raise SystemExit(main())
