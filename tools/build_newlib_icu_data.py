#!/usr/bin/env python3
"""Stage ICU's pinned public headers and static data for the SPICEOS sysroot."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import tarfile
import tempfile

from probe_newlib_runtime import FLAGS, ROOT, run


VERSION = '78.3'
ARCHIVE_SHA256 = '3a2e7a47604ba702f345878308e6fefeca612ee895cf4a5f222e7955fabfe0c0'
DATA_PATH = 'icu/source/data/in/icudt78l.dat'
HEADER_DIRS = {'icu/source/common/unicode', 'icu/source/i18n/unicode'}
LOCALE_PATCH = ROOT/'apps/browser/webkit/patches/icu-78.3-purecap-locale.patch'
COMMON_DIR = Path('icu/source/common')


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--archive', type=Path, default=ROOT/'build/runtime/icu-source/icu4c-78.3-sources.tgz')
    parser.add_argument('--probe-sources', action='store_true',
                        help='compile Locale and unified cache with the target libc++ profile')
    args = parser.parse_args()
    archive, sdk = args.archive.resolve(), args.sdk.resolve()
    if not archive.is_file():
        parser.error(f'provide the ICU {VERSION} release archive at {archive}')
    if digest(archive) != ARCHIVE_SHA256:
        parser.error(f'{archive} does not match the pinned ICU {VERSION} release')

    candidate = args.candidate.resolve()
    output = candidate/'icu-data'
    output.mkdir(parents=True, exist_ok=True)
    sysroot = candidate/'sysroot/usr'
    with tempfile.TemporaryDirectory(dir=output) as directory:
        work = Path(directory)
        headers = work/'unicode'
        headers.mkdir()
        common = work/'common'
        common.mkdir()
        data = work/'icudt78l.dat'
        with tarfile.open(archive, 'r|gz') as package:
            for member in package:
                path = Path(member.name)
                if not member.isfile():
                    continue
                if member.name == DATA_PATH:
                    target = data
                elif str(path.parent) in HEADER_DIRS and path.suffix == '.h':
                    target = headers/path.name
                elif args.probe_sources and path.parent == COMMON_DIR and (
                        path.suffix == '.h' or path.name in ('locid.cpp', 'unifiedcache.cpp')):
                    target = common/path.name
                else:
                    continue
                with package.extractfile(member) as source, target.open('wb') as destination:
                    shutil.copyfileobj(source, destination)
        if not data.is_file() or not all((headers/name).is_file() for name in ('uvernum.h', 'ucol.h', 'ustring.h')):
            raise SystemExit('ICU archive is missing the expected data or headers')
        with data.open('rb') as stream:
            header = stream.read(16)
        if header[2:4] != b'\xda\x27' or header[8:12] != b'\0\0\x02\0' or header[12:16] != b'CmnD':
            raise SystemExit('ICU data is not the expected little-endian common data package')

        source = work/'icudata.S'
        source.write_text(
            '.section .rodata.icudata,"a",@progbits\n.balign 16\n'
            '.globl icudt78_dat\n.type icudt78_dat,@object\nicudt78_dat:\n'
            '.incbin "icudt78l.dat"\n.size icudt78_dat, .-icudt78_dat\n'
        )
        library = work/'libicudata.a'
        probe = work/'probe.c'
        probe.write_text('extern const unsigned char icudt78_dat[];\n'
                         'int main(void) { return icudt78_dat[2] != 0xda; }\n')
        tools = sdk/'bin'
        commands = {
            'locale-patch': ['patch', '--batch', '--fuzz=0', headers/'locid.h', LOCALE_PATCH],
            'compile': [tools/'clang', *FLAGS, '-c', source.name, '-o', 'icudata.o'],
            'archive': [tools/'llvm-ar', 'rcs', library.name, 'icudata.o'],
            'link': [tools/'clang', *FLAGS, '-nostdlib', '-fuse-ld=lld',
                     '-Wl,-e,main,--gc-sections', probe.name, library.name, '-o', 'probe.elf'],
        }
        if args.probe_sources:
            cxx = json.loads((candidate/'cxx/report.json').read_text())
            if not cxx['passed']:
                raise SystemExit('build the target libc++ profile first')
            for name in ('locid', 'unifiedcache'):
                commands[name] = [*cxx['command'], '-DU_COMMON_IMPLEMENTATION', '-DU_STATIC_IMPLEMENTATION',
                                  '-I', work, '-c', common/f'{name}.cpp', '-o', f'{name}.o']
        checks = {}
        for name, command in commands.items():
            checks[name] = run(command, output/f'{name}.log', cwd=work)
            if not checks[name]['passed']:
                raise SystemExit(f'ICU data {name} failed: {checks[name]["log"]}')

        (sysroot/'lib').mkdir(parents=True, exist_ok=True)
        shutil.copytree(headers, sysroot/'include/unicode', dirs_exist_ok=True)
        library.replace(sysroot/'lib'/library.name)
        (work/'probe.elf').replace(output/'probe.elf')
        report = {
            'version': VERSION, 'source_sha256': ARCHIVE_SHA256, 'data_sha256': digest(data),
            'locale_patch_sha256': digest(LOCALE_PATCH),
            'archive_sha256': digest(sysroot/'lib'/library.name), 'headers': len(list(headers.iterdir())),
            'checks': checks, 'scope': 'Target data archive and public headers, with link-only and optional source probes',
        }
        (output/'report.json').write_text(json.dumps(report, indent=2)+'\n')
    print(f'PASS: ICU {VERSION} target data archive and public headers. Evidence: {output/"report.json"}')


if __name__ == '__main__':
    main()
