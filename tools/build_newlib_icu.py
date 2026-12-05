#!/usr/bin/env python3
"""Build static ICU common and i18n libraries for the SPICEOS purecap sysroot."""
import argparse
import json
from pathlib import Path
import shlex
import shutil
import tarfile
import tempfile

from build_newlib_icu_data import ARCHIVE_SHA256, LOCALE_PATCH, VERSION, digest
from probe_newlib_runtime import ROOT, run


PUTIL_PATCH = ROOT/'apps/browser/webkit/patches/icu-78.3-spiceos-putil.patch'


def ninja_path(path):
    return str(path).replace('$', '$$').replace(' ', '$ ').replace(':', '$:')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--archive', type=Path, default=ROOT/'build/runtime/icu-source/icu4c-78.3-sources.tgz')
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    archive, candidate = args.archive.resolve(), args.candidate.resolve()
    if not archive.is_file() or digest(archive) != ARCHIVE_SHA256:
        parser.error(f'provide the pinned ICU {VERSION} release archive at {archive}')
    if args.jobs < 1 or not shutil.which('ninja'):
        parser.error('a positive job count and Ninja are required')
    cxx = json.loads((candidate/'cxx/report.json').read_text())
    if not cxx['passed']:
        parser.error('build the target libc++ profile first')
    output = candidate/'icu'
    output.mkdir(exist_ok=True)
    patch_hashes = {patch.name: digest(patch) for patch in (LOCALE_PATCH, PUTIL_PATCH)}
    tree = output/f'source-{patch_hashes[LOCALE_PATCH.name][:16]}'
    if not tree.exists():
        with tempfile.TemporaryDirectory(dir=output) as directory:
            extracted = Path(directory)/'icu'
            with tarfile.open(archive) as package:
                package.extractall(directory, filter='data')
            result = run(['patch', '--batch', '--fuzz=0', extracted/'source/common/unicode/locid.h',
                          LOCALE_PATCH], output/'locale-patch.log')
            if not result['passed']:
                raise SystemExit(f'ICU Locale patch failed: {result["log"]}')
            extracted.rename(tree)
    source = tree/'source'
    platform = output/f'platform-{patch_hashes[PUTIL_PATCH.name][:16]}'
    if not platform.exists():
        with tempfile.TemporaryDirectory(dir=output) as directory:
            staging = Path(directory)/'platform'
            staging.mkdir()
            putil = staging/'putil.cpp'
            shutil.copyfile(source/'common/putil.cpp', putil)
            result = run(['patch', '--batch', '--fuzz=0', putil, PUTIL_PATCH], output/'putil-patch.log')
            if not result['passed']:
                raise SystemExit(f'ICU SPICEOS platform patch failed: {result["log"]}')
            staging.rename(platform)
    sdk = args.sdk.resolve()/'bin'
    # ICU data is linked from the checked-in release package. SPICEOS has no mmap
    # or host filesystem access through ICU's own platform layer.
    flags = [f for f in cxx['command'] if f != '-MD']
    flags += ['-DU_STATIC_IMPLEMENTATION', '-DUCONFIG_NO_FILE_IO=1', '-I', str(source/'common')]
    lines = [
        'rule compile',
        f'  command = {shlex.join(flags).replace("$", "$$")} $icu_flags -MMD -MF $out.d -c $in -o $out',
        '  depfile = $out.d',
        '  deps = gcc',
        'rule archive',
        f'  command = {shlex.quote(str(sdk/"llvm-ar"))} rcs $out $in',
    ]
    libraries = {}
    for component, library, macro in (
        ('common', 'libicuuc.a', 'U_COMMON_IMPLEMENTATION'),
        ('i18n', 'libicui18n.a', 'U_I18N_IMPLEMENTATION'),
    ):
        directory = source/component
        objects = []
        (output/component).mkdir(exist_ok=True)
        for name in (directory/'sources.txt').read_text().splitlines():
            if not name:
                continue
            path = directory/name
            obj = f'{component}/{path.stem}.o'
            objects.append(obj)
            component_flags = [f'-D{macro}', '-I', str(directory)]
            if component == 'common' and name in ('putil.cpp', 'icuplug.cpp'):
                component_flags.append('-DU_ENABLE_DYLOAD=0')
            if component == 'common' and name == 'putil.cpp':
                path = platform/name
                component_flags += ['-D__SPICEOS__=1', '-DU_HAVE_TZSET=0',
                                    '-DU_HAVE_TIMEZONE=0', '-DU_HAVE_TZNAME=0']
            lines.append(f'build {obj}: compile {ninja_path(path)}')
            lines.append(f'  icu_flags = {shlex.join(component_flags)}')
        lines.append(f'build {library}: archive {" ".join(objects)}')
        libraries[library] = len(objects)
    (output/'build.ninja').write_text('\n'.join(lines)+'\n')
    check = run(['ninja', '-k', '0', '-j', str(args.jobs), *libraries], output/'build.log', cwd=output)
    report = {'passed': check['passed'], 'version': VERSION, 'source_sha256': ARCHIVE_SHA256,
              'patches': patch_hashes, 'units': libraries, 'build': check}
    if check['passed']:
        sysroot = candidate/'sysroot/usr/lib'
        sysroot.mkdir(parents=True, exist_ok=True)
        for name in libraries:
            staged = sysroot/f'{name}.tmp'
            shutil.copyfile(output/name, staged)
            staged.replace(sysroot/name)
        report['archives'] = {name: digest(sysroot/name) for name in libraries}
    (output/'report.json').write_text(json.dumps(report, indent=2)+'\n')
    if not check['passed']:
        raise SystemExit(f'ICU cross-build failed: {check["log"]}')
    print(f'PASS: ICU {VERSION} target uc and i18n archives. Evidence: {output/"report.json"}')


if __name__ == '__main__':
    main()
