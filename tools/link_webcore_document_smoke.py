#!/usr/bin/env python3
"""Build a loaded SpiceOS application that lays out HTML and paints a WebCore frame with Cairo."""

import argparse
import json
import re
from pathlib import Path
import shlex
import subprocess
import tempfile

from probe_newlib_runtime import FLAGS, ROOT, run


COMPANIONS = ('JavaScriptCoreJIT', 'WebCoreDOMAndRendering', 'WebCoreStyle',
              'WebCoreJSBindings', 'WebCoreInspector')


def font_wrapper():
    renderer = ROOT / 'apps/browser/webkit/renderer.cpp'
    symbol = re.search(r'^#define SPICE_FONT_REQUEST "(_Z\w+)"', renderer.read_text(), re.MULTILINE)
    if not symbol:
        raise SystemExit('Missing WebCore font request symbol')
    return f'-Wl,--wrap={symbol[1]}'


def completion_wrappers():
    header = ROOT / 'apps/browser/webkit/CompletionProfile.h'
    symbols = re.findall(r'^#define SPICE_\w+ "(_Z\w+)"', header.read_text(), re.MULTILINE)
    if len(symbols) != 13:
        raise SystemExit('Missing WebCore completion profiling symbols')
    return [f'-Wl,--wrap={symbol}' for symbol in symbols]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--webkit-build', type=Path, required=True)
    parser.add_argument('--header', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--renderer', action='store_true', help='Build the resident SpiceNet renderer instead of the document probe')
    parser.add_argument('--profile', action='store_true', help='Log renderer timings and newlib realloc counts')
    parser.add_argument('--compile-only', action='store_true')
    args = parser.parse_args()
    if args.profile and not args.renderer:
        parser.error('--profile requires --renderer')
    sdk = args.sdk.resolve() / 'bin'
    runtime = args.candidate.resolve()
    build = args.webkit_build.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    sysroot = runtime / 'sysroot/usr'

    def checked(command, label, directory=None):
        log = output / f'{label}.log'
        if not run(command, log, cwd=directory)['passed']:
            raise SystemExit(f'{label} failed. See {log}')

    entries = json.loads((build / 'compile_commands.json').read_text())
    entry = next((entry for entry in entries if Path(entry['file']).name == 'DNSResolveQueueSpiceOS.cpp'), None)
    if entry is None:
        raise SystemExit('Configure the SpiceOS WebCore build first')
    # Reuse the port's feature flags, generated headers and WebCore prefix.
    command = shlex.split(entry['command'])
    # Keep CMake's forced prefix include and compile it from source so the
    # standalone probe also works while companion objects are being rebuilt.
    if '-include-pch' in command:
        pch = command.index('-include-pch')
        if command[pch - 1] != '-Xclang' or command[pch + 1] != '-Xclang':
            raise SystemExit('Unexpected Clang precompiled header arguments')
        del command[pch - 1:pch + 3]
    # Page initialization requires platform strategies even for offline HTML.
    # Both experimental images currently use WebKit's test platform strategies.
    support = build.parent / 'source/Tools/TestWebKitAPI/Tests/WebCore'
    strategies = output / 'TestPlatformStrategies.o'
    command.append(f'-I{support}')
    command[command.index('-o') + 1] = str(strategies)
    command[command.index('-c') + 1] = str(build.parent / 'source/Source/WebCore/platform/spiceos/test/TestPlatformStrategies.cpp')
    checked(command, 'compile-strategies', entry['directory'])
    probe = output / 'document.o'
    command[command.index('-o') + 1] = str(probe)
    source = 'apps/browser/webkit/renderer.cpp' if args.renderer else 'tools/test_webcore_document_smoke.cpp'
    command[command.index('-c') + 1] = str(ROOT / source)
    if args.profile:
        command.extend(['-DSPICEOS_WEBCORE_PROFILE', '-DSPICEOS_COMPLETION_PROFILE'])
    checked(command, 'compile-document', entry['directory'])
    if args.compile_only:
        return

    companions = {}
    for target in COMPANIONS:
        objects = sorted({Path(entry['directory']) / entry['output'] for entry in entries
                          if entry['output'].endswith('.obj') and f'/CMakeFiles/{target}.dir/' in entry['output']})
        missing = [obj for obj in objects if not obj.is_file()]
        if not objects or missing:
            raise SystemExit(f'Build {target} first ({len(missing)} of {len(objects)} objects missing)')
        companions[target] = objects

    resources = subprocess.check_output([sdk / 'clang', '-print-resource-dir'], text=True).strip()
    app = output / 'app.o'
    main = 'apps/browser/webkit/renderer_main.c' if args.renderer else 'tools/test_newlib_application.c'
    defines = [] if args.renderer else ['-DSPICEOS_WEBCORE_TEST']
    if args.profile:
        defines.append('-DSPICEOS_WEBCORE_PROFILE')
    checked([sdk / 'clang', *FLAGS, '-mno-relax', '-fPIC', '-nostdinc',
             '-I', sysroot / 'include', '-I', ROOT, '-isystem', Path(resources) / 'include',
             *defines, '-c', ROOT / main, '-o', app],
            'compile-app')
    libs = [build / 'lib' / f'lib{name}.a' for name in ('WebCore', 'JavaScriptCore', 'PAL', 'WTF', 'bmalloc')]
    libs += [sysroot / 'lib' / f'lib{name}.a' for name in (
        'cairo', 'pixman-1', 'png', 'jpeg', 'webpdemux', 'webp', 'sharpyuv',
        'fontconfig', 'freetype', 'harfbuzz', 'harfbuzz-icu', 'xml2', 'sqlite3',
        'crypto', 'z', 'icui18n', 'icuuc', 'icudata')]
    libs += [runtime / path for path in ('cxx/libcxx-exec.a', 'exec-allocator/libc-exec.a', 'build/libm.a')]
    for path in [args.header, *libs]:
        if not path.is_file():
            raise SystemExit(f'Missing target link input: {path}')

    name = 'webcore' if args.renderer else 'webcore-document'
    elf = output / f'{name}.elf'
    with tempfile.TemporaryDirectory(dir=output) as temp:
        object_archives = []
        for target, objects in companions.items():
            archive = Path(temp) / f'{target}.a'
            checked([sdk / 'llvm-ar', 'rcsT', archive, *objects], f'archive-{target}')
            object_archives.append(archive)
        checked([sdk / 'clang++', *FLAGS, '-mno-relax', '-nostdlib', '-static', '-fPIC',
                 *(['-Wl,--wrap=spiceOSFetchURL,--wrap=SpiceOSNewlibAllocVec,--wrap=SpiceOSNewlibFreeVec', font_wrapper()] if args.renderer else []),
                 *(['-Wl,--wrap=_realloc_r,--wrap=BrowserGzipDecode'] if args.profile else []),
                 *(completion_wrappers() if args.profile else []),
                 '-fuse-ld=lld', '-T', ROOT / 'apps/common/program.ld',
                 '-Wl,--build-id=none,--gc-sections,--icf=safe,--defsym=__webcore_smoke=1,--error-limit=0', '-Xlinker', '-Map',
                 '-Xlinker', output / f'{name}.map', args.header.resolve(), app, probe, strategies,
                 '-Wl,--start-group', *object_archives, *libs, '-Wl,--end-group', '-o', elf],
                'link')
    image = output / f'{name}.bin'
    subprocess.run([sdk / 'llvm-objcopy', '-O', 'binary', elf, image], check=True)
    print(image)


if __name__ == '__main__':
    main()
