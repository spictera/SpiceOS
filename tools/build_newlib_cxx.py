#!/usr/bin/env python3
"""Build the SPICEOS no-exceptions libc++ allocation and synchronization subset."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import shutil
import shlex
import subprocess
from probe_newlib_runtime import FLAGS, ROOT, run


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--libcxx', type=Path, help='Matching LLVM libcxx source directory')
    args = parser.parse_args()
    sdk = args.sdk.resolve() / 'bin'
    candidate = args.candidate.resolve()
    source = args.libcxx.resolve() if args.libcxx else sdk.parents[2] / 'llvm-project/libcxx'
    template = source / 'include/__config_site.in'
    runtime = candidate / 'exec-allocator/libc-exec.a'
    include = candidate / 'sysroot/usr/include'
    if not runtime.exists() or not template.exists():
        parser.error('build newlib-exec-allocator and supply the matching LLVM libcxx source via --libcxx')
    output = candidate / 'cxx'
    output.mkdir(exist_ok=True)
    config = output / 'include'
    config.mkdir(exist_ok=True)
    options = {'_LIBCPP_ABI_VERSION': '1', '_LIBCPP_ABI_NAMESPACE': '__1',
               '_LIBCPP_HAS_THREAD_API_PTHREAD': '', '_LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS': '',
               '_LIBCPP_HAS_NO_VENDOR_AVAILABILITY_ANNOTATIONS': '', '_LIBCPP_HAS_NO_FILESYSTEM': '',
               '_LIBCPP_HAS_NO_RANDOM_DEVICE': '',
               # WebKit's prefix header includes <locale.h>. libc++ refuses to
               # forward the C header while localization is disabled, so the
               # browser runtime cannot use the minimal no-localization profile.
               # newlib supplies setlocale/localeconv; std::locale objects would
               # still need libc++'s locale.cpp, which is not built yet.
               '_LIBCPP_PSTL_CPU_BACKEND_SERIAL': ''}
    site = template.read_text()
    site = re.sub(r'^#cmakedefine01 (\w+)$', r'#define \1 0', site, flags=re.M)
    site = re.sub(r'^#cmakedefine (\w+).*$', lambda m: '#define '+m[1]+' '+options[m[1]]
                  if m[1] in options else '/* '+m[1]+' disabled */', site, flags=re.M)
    site = re.sub(r'@\w+@', '', site)
    # newlib exposes setlocale/localeconv but no POSIX-2008 locale objects or
    # LC_* category masks. libc++ still needs these integer constants to define
    # std::locale::category; they do not grant locale creation. Keep the
    # standard glibc bit values rather than inventing an ABI.
    site += ('\n/* SPICEOS: category masks only; newlocale/duplocale are absent. */\n'
             '#define LC_CTYPE_MASK 1 << 0\n#define LC_NUMERIC_MASK 1 << 1\n'
             '#define LC_TIME_MASK 1 << 2\n#define LC_COLLATE_MASK 1 << 3\n'
             '#define LC_MONETARY_MASK 1 << 4\n#define LC_MESSAGES_MASK 1 << 5\n'
             '#define LC_ALL_MASK (LC_CTYPE_MASK | LC_NUMERIC_MASK | LC_TIME_MASK | '
             'LC_COLLATE_MASK | LC_MONETARY_MASK | LC_MESSAGES_MASK)\n')
    (config / '__config_site').write_text(site)
    resource = Path(subprocess.check_output([sdk / 'clang', '-print-resource-dir'], text=True).strip())
    command = [sdk / 'clang++', *FLAGS, '-std=c++23', '-fPIC', '-fno-exceptions', '-frtti',
               '-fno-threadsafe-statics', '-fsized-deallocation', '-fuse-cxa-atexit', '-nostdinc', '-I', config,
               '-isystem', source / 'include', '-isystem', include, '-isystem', resource / 'include',
               # Newlib's wchar.h uses __FILE; libc++ needs FILE before its cwchar using-declaration.
               '-include', include / 'spiceos/exec_pthread.h',
               '-include', include / 'stdio.h', '-MD',
               # libc++ forwards newlib's <locale.h>, which needs locale_t and
               # isascii. newlib exposes those through its default/XSI surface,
               # which is disabled by defining only _POSIX_C_SOURCE. `_GNU_SOURCE`
               # enables POSIX and the extensions this freestanding target hides.
               '-D_GNU_SOURCE']
    checks, inputs, objects = {}, {}, []
    libcxx_sources = ('verbose_abort', 'algorithm', 'mutex', 'mutex_destructor',
                      'condition_variable', 'condition_variable_destructor',
                      'chrono', 'system_error')
    abi = source.parent / 'libcxxabi'
    abi_sources = ('private_typeinfo', 'stdlib_typeinfo', 'stdlib_exception', 'cxa_virtual', 'abort_message')
    if not (abi / 'include/cxxabi.h').is_file():
        parser.error('the libc++ source must be alongside its matching libc++abi source')
    for name, src in (('exec_cxx', ROOT / 'libc/newlib/exec_cxx.cpp'),
                      *((name, source / f'src/{name}.cpp') for name in libcxx_sources),
                      *((name, abi / f'src/{name}.cpp') for name in abi_sources),
                      ('acceptance', ROOT / 'tools/test_newlib_cxx.cpp')):
        obj = output / f'{name}.o'
        flags = ['-I', abi / 'include'] if name in abi_sources else []
        if name == 'system_error':
            flags.append('-D_POSIX_C_SOURCE=200809L')
        check = run([*command, *flags, '-c', src, '-o', obj], output / f'{name}.log')
        checks[name] = check
        if not check['passed']:
            raise SystemExit(f'C++ compile failed: {check["log"]}')
        inputs[str(src)] = digest(src)
        if name != 'acceptance':
            objects.append(obj)
    archive = output / 'libcxx-exec.a'
    staged = output / 'libcxx-exec.a.tmp'
    staged.unlink(missing_ok=True)
    subprocess.run([sdk / 'llvm-ar', 'rcs', staged, *objects], check=True)
    symbols = subprocess.check_output([sdk / 'llvm-nm', '--defined-only', '--extern-only',
                                      '--format=posix', staged], text=True)
    (output / 'symbols.txt').write_text(symbols)
    counts = Counter(line.split()[0] for line in symbols.splitlines() if len(line.split()) >= 3)
    required = ('_Znwm', '_Znam', '_ZdlPv', '_ZdaPv', '_ZdlPvm', '_ZdaPvm', '__dso_handle',
                '_ZnwmSt11align_val_t', '_ZnamSt11align_val_t', '_ZdlPvSt11align_val_t', '_ZdaPvSt11align_val_t',
                '_ZnwmRKSt9nothrow_t', '_ZnamRKSt9nothrow_t', '_ZdlPvRKSt9nothrow_t', '_ZdaPvRKSt9nothrow_t',
                '_ZnwmSt11align_val_tRKSt9nothrow_t', '_ZnamSt11align_val_tRKSt9nothrow_t',
                '_ZdlPvmSt11align_val_t', '_ZdaPvmSt11align_val_t',
                '_ZdlPvSt11align_val_tRKSt9nothrow_t', '_ZdaPvSt11align_val_tRKSt9nothrow_t', '_ZSt7nothrow',
                '__dynamic_cast', '__cxa_bad_cast', '__cxa_bad_typeid', '__cxa_pure_virtual', '_ZTISt9type_info',
                '_ZSt9terminatev')
    forbidden = [n for n in ('malloc', 'free', 'calloc', 'realloc', '__cxa_atexit', '__cxa_finalize') if counts[n]]
    undefined = subprocess.check_output([sdk / 'llvm-nm', '--undefined-only', '--format=posix',
                                        output / 'acceptance.o'], text=True)
    references = {line.split()[0] for line in undefined.splitlines() if line.strip()}
    exit_registration = {'__cxa_atexit', '__dso_handle'} <= references
    passed = all(counts[n] == 1 for n in required) and not forbidden and exit_registration
    inputs[str(template)] = digest(template)
    inputs[str(config / '__config_site')] = digest(config / '__config_site')
    # Record the source headers used by this build; the acceptance TU gets its own dependency file.
    for dep in output.glob('*.d'):
        for token in shlex.split(dep.read_text().replace('\\\n', ' '))[1:]:
            path = Path(token)
            if path.is_file():
                inputs[str(path.resolve())] = digest(path)
    revision = subprocess.check_output(['git', '-C', source, 'rev-parse', 'HEAD'], text=True).strip()
    shutil.copyfile(source / 'LICENSE.TXT', output / 'LICENSE.libcxx')
    shutil.copyfile(abi / 'LICENSE.TXT', output / 'LICENSE.libcxxabi')
    report = {'passed': passed, 'llvm_revision': revision, 'libcxx_source': str(source),
              'compiler': subprocess.check_output([sdk / 'clang++', '--version'], text=True).strip(),
              'command': list(map(str, command)), 'checks': checks, 'inputs': inputs,
              'runtime_sha256': digest(runtime), 'archive_sha256': digest(staged),
              'entry_point_definitions': {n: counts[n] for n in required}, 'libc_definition_conflicts': forbidden,
              'acceptance_uses_cxa_exit_registration': exit_registration,
              'native_tested': False, 'scope': 'Header/templates, new/delete, exit registration, C++ synchronization, clocks and RTTI.',
              'unsupported': ['Exceptions/unwinding', 'std::thread and thread-safe local statics',
                              'new_handler, full libc++/libc++abi and JavaScriptCore']}
    (output / 'report.json').write_text(json.dumps(report, indent=2)+'\n')
    if not passed:
        raise SystemExit('C++ allocation symbol audit failed; inspect cxx/report.json')
    staged.replace(archive)
    (output / 'flags.json').write_text(json.dumps(list(map(str, command[1:])), indent=2)+'\n')
    print('PASS: no-exceptions libc++ allocation, synchronization and RTTI subset')
    print(f'Evidence: {output / "report.json"}')


if __name__ == '__main__':
    main()
