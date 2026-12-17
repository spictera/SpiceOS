#!/usr/bin/env python3
"""Link the SpiceOS browser image: JavaScriptCore plus WebCore archives."""
import argparse
from pathlib import Path
import subprocess

from probe_newlib_runtime import FLAGS, ROOT, run


def companion_objects(build, directory, target):
    query = subprocess.check_output(
        ['ninja', '-C', build, '-t', 'query', target], text=True)
    return [build / entry for line in query.splitlines()
            if f'{directory}.dir/' in (entry := line.strip()) and entry.endswith('.obj')]


# The phony alias path ninja prints for each companion target.
COMPANION_TARGETS = {
    'WebCoreJSBindings': 'Source/WebCore/WebCoreJSBindings',
    'WebCoreDOMAndRendering': 'Source/WebCore/WebCoreDOMAndRendering',
    'WebCoreInspector': 'Source/WebCore/WebCoreInspector',
    'JavaScriptCoreJIT': 'Source/JavaScriptCore/JavaScriptCoreJIT',
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--webkit-build', type=Path, required=True)
    parser.add_argument('--header', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--compile-only', action='store_true')
    args = parser.parse_args()

    build = args.webkit_build.resolve()
    runtime = args.candidate.resolve()
    output = args.output.resolve()
    clang = args.sdk.resolve() / 'clang'
    objcopy = clang.with_name('llvm-objcopy')
    sysroot = runtime / 'sysroot/usr'
    output.mkdir(parents=True, exist_ok=True)

    flags = [clang, *FLAGS, '-mno-relax', '-fPIC', '-I', sysroot / 'include',
             '-I', build / 'JavaScriptCore/Headers']
    objects = []
    for name in ('test_newlib_application', 'test_spiceos_browser'):
        obj = output / f'{name}.o'
        log = output / f'{name}.log'
        if not run([*flags, '-DSPICEOS_NEWLIB_BROWSER_TEST', '-c', ROOT / f'tools/{name}.c',
                    '-o', obj], log)['passed']:
            raise SystemExit(f'Browser probe compilation failed. See {log}')
        objects.append(obj)
    if args.compile_only:
        return

    # Companion objects carry generated JS-binding code that lives outside the
    # static archives (WebCoreJSBindings, DOMAndRendering, Inspector, JIT).
    companion = []
    for directory, target in (('WebCoreJSBindings', 'Source/WebCore/WebCoreJSBindings'),
                              ('WebCoreDOMAndRendering', 'Source/WebCore/WebCoreDOMAndRendering'),
                              ('WebCoreInspector', 'Source/WebCore/WebCoreInspector'),
                              ('JavaScriptCoreJIT', 'Source/JavaScriptCore/JavaScriptCoreJIT')):
        found = companion_objects(build, directory, target)
        if not found:
            raise SystemExit(f'{target} has no companion objects in the configured build')
        companion.extend(found)

    webkit_libs = [build / 'lib' / f'lib{name}.a'
                   for name in ('WebCore', 'JavaScriptCore', 'WTF', 'PAL', 'bmalloc')]
    sysroot_libs = [sysroot / 'lib' / f'lib{name}.a' for name in
                    ('icui18n', 'icuuc', 'icudata', 'cairo', 'fontconfig', 'freetype',
                     'harfbuzz', 'harfbuzz-icu', 'pixman-1', 'sqlite3', 'xml2',
                     'ssl', 'crypto', 'z')]
    runtime_libs = [runtime / name for name in
                    ('cxx/libcxx-exec.a', 'exec-allocator/libc-exec.a', 'build/libm.a')]
    missing = [path for path in [args.header, *webkit_libs, *sysroot_libs, *runtime_libs]
               if not path.is_file()]
    if missing:
        raise SystemExit(f'Build WebCore and companions first. Missing {missing[0]}')

    elf = output / 'browser.elf'
    link_log = output / 'link.log'
    if not run([clang, *FLAGS, '-mno-relax', '-nostdlib', '-static', '-fPIC', '-fuse-ld=lld',
                '-T', ROOT / 'apps/common/program.ld', '-Wl,--build-id=none,--gc-sections',
                '-Xlinker', '-Map', '-Xlinker', output / 'browser.map', args.header.resolve(),
                *objects, *companion, '-Wl,--start-group',
                *webkit_libs, *sysroot_libs, *runtime_libs, '-Wl,--end-group', '-o', elf],
               link_log)['passed']:
        raise SystemExit(f'Browser link failed. See {link_log}')
    image = output / 'browser.bin'
    subprocess.run([objcopy, '-O', 'binary', elf, image], check=True)
    print(image)


if __name__ == '__main__':
    main()
