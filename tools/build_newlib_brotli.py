#!/usr/bin/env python3
"""Cross-build the pinned Brotli decoder against only the candidate newlib headers."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
from probe_newlib_runtime import FLAGS, ROOT, run


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    args = parser.parse_args()
    sdk = args.sdk.resolve() / 'bin'
    candidate = args.candidate.resolve()
    include = candidate / 'sysroot/usr/include'
    runtime = candidate / 'exec-allocator/libc-exec.a'
    source = ROOT / 'third_party/brotli'
    lock = next(item for item in json.loads((ROOT / 'apps/browser/sources.lock.json').read_text())
                if item['name'] == 'brotli')
    if not runtime.exists():
        parser.error('run make probe-newlib-purecap newlib-exec-allocator first')
    revision = subprocess.check_output(['git', '-C', source, 'rev-parse', 'HEAD'], text=True).strip()
    top = Path(subprocess.check_output(['git', '-C', source, 'rev-parse', '--show-toplevel'], text=True).strip())
    if top.resolve() != source.resolve() or revision != lock['commit']:
        parser.error('Brotli checkout differs from sources.lock.json; fetch the pinned source')
    if subprocess.run(['git', '-C', source, 'diff', '--quiet', 'HEAD', '--', 'c/common', 'c/dec', 'c/include']).returncode:
        parser.error('Brotli sources have local changes; this experiment requires the pinned sources')
    tracked = set(subprocess.check_output(['git', '-C', source, 'ls-files'], text=True).splitlines())
    for part in ('common', 'dec', 'include'):
        for path in (source / 'c' / part).rglob('*'):
            if path.suffix in ('.c', '.h') and str(path.relative_to(source)) not in tracked:
                parser.error(f'untracked source in pinned Brotli input: {path}')
    output = candidate / 'brotli'
    output.mkdir(exist_ok=True)
    resource = Path(subprocess.check_output([sdk / 'clang', '-print-resource-dir'], text=True).strip())
    command = [sdk / 'clang', *FLAGS, '-fPIC', '-DBROTLI_BUILD_PORTABLE', '-nostdinc',
               '-I', include, '-isystem', resource / 'include', '-I', source / 'c/include']
    checks, archives, inputs = {}, {}, {}
    for part, name in (('common', 'brotlicommon'), ('dec', 'brotlidec')):
        objects = []
        for src in sorted((source / 'c' / part).glob('*.c')):
            obj = output / f'{part}-{src.stem}.o'
            check = run([*command, '-c', src, '-o', obj], output / f'{part}-{src.stem}.log')
            checks[str(src.relative_to(source))] = check
            if not check['passed']:
                raise SystemExit(f'Brotli compile failed: {check["log"]}')
            objects.append(obj)
        archive = output / f'lib{name}.a'
        staged = archive.with_suffix('.a.tmp')
        staged.unlink(missing_ok=True)
        subprocess.run([sdk / 'llvm-ar', 'rcs', staged, *objects], check=True)
        staged.replace(archive)
        archives[name] = archive
    for part in ('common', 'dec', 'include'):
        for path in sorted((source / 'c' / part).rglob('*')):
            if path.suffix in ('.c', '.h'):
                inputs[str(path.relative_to(source))] = digest(path)
    defined = subprocess.check_output([sdk / 'llvm-nm', '--defined-only', '--extern-only', '--format=posix',
                                      *archives.values()], text=True)
    undefined = subprocess.check_output([sdk / 'llvm-nm', '--undefined-only', '--format=posix',
                                        *archives.values()], text=True)
    (output / 'symbols.txt').write_text(defined + '\nUndefined references:\n' + undefined)
    counts = Counter(line.split()[0] for line in defined.splitlines() if len(line.split()) >= 3)
    needed = ('BrotliDecoderCreateInstance', 'BrotliDecoderDestroyInstance',
              'BrotliDecoderDecompress', 'BrotliDecoderDecompressStream')
    conflicts = [name for name in ('malloc', 'free', 'calloc', 'realloc', 'memcpy', 'memmove') if counts[name]]
    references = {line.split()[0] for line in undefined.splitlines() if len(line.split()) >= 2}
    passed = all(counts[name] == 1 for name in needed) and not conflicts and {'malloc', 'free', 'memcpy'} <= references
    public = include / 'brotli'
    public.mkdir(exist_ok=True)
    for name in ('decode.h', 'types.h', 'port.h', 'shared_dictionary.h'):
        shutil.copyfile(source / 'c/include/brotli' / name, public / name)
    shutil.copyfile(source / 'LICENSE', output / 'LICENSE.Brotli')
    report = {'passed': passed, 'revision': revision, 'source_url': lock['url'], 'inputs': inputs,
              'runtime_sha256': digest(runtime), 'command': list(map(str, command)), 'checks': checks,
              'archives': {name: {'path': str(path), 'sha256': digest(path)} for name, path in archives.items()},
              'entry_point_definitions': {name: counts[name] for name in needed},
              'libc_definition_conflicts': conflicts, 'undefined_references': sorted(references),
              'license': str(source / 'LICENSE'), 'native_tested': False,
              'scope': 'Decoder/common build and symbol audit only; native evidence comes from test-newlib-brotli.'}
    (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    if not passed:
        raise SystemExit('Brotli symbol audit failed; inspect brotli/report.json')
    print('PASS: pinned Brotli decoder/common archives use the newlib sysroot and external libc allocation')
    print(f'Evidence: {output / "report.json"}')


if __name__ == '__main__':
    main()
