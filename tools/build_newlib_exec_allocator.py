#!/usr/bin/env python3
"""Build an isolated newlib archive with a single Exec-backed allocation family."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
from probe_newlib_runtime import FLAGS, ROOT, run

COMPILER_RT_BUILTINS = (
    'extenddftf2', 'trunctfdf2', 'addtf3', 'comparetf2', 'divtf3', 'multf3', 'subtf3',
    'fixunstfdi', 'floatunditf', 'floatditf', 'floatunsitf',
    'divti3', 'modti3', 'udivti3', 'udivmodti4', 'floattidf', 'fixdfti', 'clzti2',
    'riscv/fp_mode',
)

# These all instantiate upstream _mallocr.c and share dlmalloc's heap state.
# Stats/tuning wrappers are retained, but their unsupported _r implementations
# are deliberately absent: using them must fail to link, not pull in a second heap.
REMOVED = [f'libc_a-{name}.o' for name in (
    'mallocr', 'freer', 'callocr', 'reallocr', 'malignr', 'vallocr', 'pvallocr',
    'msizer', 'mallinfor', 'mallstatsr', 'malloptr', 'cfreer', 'getreent', 'lock', 'openr', 'closer', 'readr', 'writer', 'lseekr',
    'fstatr', 'statr', 'isattyr', 'unlinkr', 'mkdirr', 'gettimeofdayr', 'signalr', 'exit', '_Exit', 'clock',
    'fcntlr','sysfcntl','sysopen','sysclose','sysread','syswrite','syslseek','sysfstat','sysstat','sysisatty','sysunlink','sysgettod','getentropyr')]
REQUIRED = ['_malloc_r', '_calloc_r', '_realloc_r', '_free_r', '_memalign_r',
            '_valloc_r', '_pvalloc_r', '_malloc_usable_size_r', '_malloc_trim_r', '__getreent',
            'SpiceOSNewlibMarkTaskCrashing', 'SpiceOSNewlibTaskIsCrashing']
LOCK_HOOKS = ['__retarget_lock_'+name for name in ('init','init_recursive','close','close_recursive','acquire','acquire_recursive','try_acquire','try_acquire_recursive','release','release_recursive')]
LOCK_OBJECTS = ['__lock___'+name for name in ('sfp_recursive_mutex','atexit_recursive_mutex','at_quick_exit_mutex','malloc_recursive_mutex','env_recursive_mutex','tz_mutex','dd_hash_mutex','arc4random_mutex')]
REQUIRED += LOCK_HOOKS + LOCK_OBJECTS + ['_open_r','_close_r','_read_r','_write_r',
    '_lseek_r','_fcntl_r','fcntl','_fstat_r','_stat_r','_isatty_r','_unlink_r','_gettimeofday_r',
    'open','close','read','write','lseek','fstat','stat','dup','ftruncate','fsync','isatty','unlink',
    '_mkdir_r','mkdir','rmdir','chdir','getcwd','opendir','readdir','closedir','access','gettimeofday','getentropy','_getentropy_r',
    'clock_gettime','clock_getres','clock','exit','_Exit','_exit','SpiceOSNewlibRunMain','pthread_create','pthread_join','pthread_exit','pthread_self','pthread_equal',
    'pthread_attr_init','pthread_attr_destroy','pthread_attr_getstacksize','pthread_attr_setstacksize']

REQUIRED += ['pthread_'+name for name in (
    'mutexattr_init','mutexattr_destroy','mutexattr_settype','mutexattr_gettype',
    'mutexattr_setpshared','mutexattr_getpshared','mutex_init','mutex_destroy',
    'mutex_lock','mutex_trylock','mutex_unlock','condattr_init','condattr_destroy',
    'condattr_setpshared','condattr_getpshared','cond_init','cond_destroy',
    'cond_wait','cond_signal','cond_broadcast','key_create','key_delete',
    'setspecific','getspecific','once')]
REQUIRED += ['__' + name for name in COMPILER_RT_BUILTINS if '/' not in name and name != 'comparetf2']
REQUIRED += ['__eqtf2', '__fe_getround', '__fe_raise_inexact']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=Path('/home/daleto/cheri/output/sdk'))
    parser.add_argument('--candidate', type=Path, default=ROOT / 'build/runtime/newlib-purecap')
    parser.add_argument('--compiler-rt', type=Path, help='LLVM compiler-rt source directory (defaults to the CHERI checkout)')
    args = parser.parse_args()
    candidate, sdk = args.candidate.resolve(), args.sdk.resolve() / 'bin'
    base = candidate / 'build/libc.a'
    include = candidate / 'sysroot/usr/include'
    if not base.exists() or not (include / 'reent.h').exists():
        parser.error('build the patched candidate with make probe-newlib-purecap first')
    output = candidate / 'exec-allocator'
    output.mkdir(exist_ok=True)
    resource = Path(subprocess.check_output([sdk / 'clang', '-print-resource-dir'], text=True).strip())
    command = [str(sdk / 'clang'), *FLAGS, '-nostdinc', '-I', str(include),
               '-isystem', str(resource / 'include'), '-I', str(ROOT)]
    checks, inputs, objects = {}, {}, []
    dirent = ROOT / 'libc/newlib/exec_dirent.h'
    inputs[str(dirent)] = hashlib.sha256(dirent.read_bytes()).hexdigest()
    shutil.copyfile(dirent, include / 'dirent.h')
    for name in ('exec_alloc', 'exec_alloc_backend', 'exec_context', 'exec_locks', 'exec_locks_backend','exec_io','exec_time','exec_entropy','exec_startup','exec_console','exec_pthread','exec_pthread_sync','exec_pthread_keys'):
        source = ROOT / f'libc/newlib/{name}.c'
        obj = output / f'spiceos_{name}.o'
        inputs[str(source)] = hashlib.sha256(source.read_bytes()).hexdigest()
        checks[name] = run([*command, '-c', source, '-o', obj], output / f'{name}.log')
        if not checks[name]['passed']:
            raise SystemExit(f'compile failed: {checks[name]["log"]}')
        objects.append(obj)
    builtins = (args.compiler_rt.resolve() if args.compiler_rt else sdk.parents[2] / 'llvm-project/compiler-rt') / 'lib/builtins'
    for relative in COMPILER_RT_BUILTINS:
        source = builtins / f'{relative}.c'
        if not source.exists():
            parser.error('LLVM arithmetic helpers require --compiler-rt /path/to/compiler-rt')
        name = source.stem
        inputs[str(source)] = hashlib.sha256(source.read_bytes()).hexdigest()
        obj = output / f'compiler_rt_{name}.o'
        checks[name] = run([*command, '-c', source, '-o', obj], output / f'{name}.log')
        if not checks[name]['passed']:
            raise SystemExit(f'compile failed: {checks[name]["log"]}')
        objects.append(obj)
    for source in sorted(builtins.iterdir()):
        if source.suffix in ('.h','.inc'):
            inputs[str(source)] = hashlib.sha256(source.read_bytes()).hexdigest()
    for name in ('exec_alloc','exec_context','exec_locks','exec_io','exec_time','exec_entropy','exec_startup','exec_pthread','exec_pthread_internal'):
        header = ROOT / f'libc/newlib/{name}.h'
        inputs[str(header)] = hashlib.sha256(header.read_bytes()).hexdigest()
    for name in ('exec/execbase.h','exec/types.h','exec/wait_word.h','exec/task_join.h','proto/exec.h','devices/virtio.entropy/entropy.h','libraries/dos_library.h','filesystem/spice_fs.h'):
        header=ROOT/name
        inputs[str(header)]=hashlib.sha256(header.read_bytes()).hexdigest()
    public = include / 'spiceos'
    public.mkdir(exist_ok=True)
    for name in ('exec_context','exec_time','exec_entropy','exec_startup','exec_pthread'):
        shutil.copyfile(ROOT / f'libc/newlib/{name}.h', public / f'{name}.h')
    for name in ('memory_page.h', 'register_snapshot.h'):
        header = ROOT / 'exec' / name
        inputs[str(header)] = hashlib.sha256(header.read_bytes()).hexdigest()
        shutil.copyfile(header, public / header.name)
    ar = sdk / 'llvm-ar'
    members = subprocess.check_output([ar, 't', base], text=True).splitlines()
    missing = set(REMOVED) - set(members)
    if missing:
        parser.error(f'upstream archive layout changed: missing {sorted(missing)}')
    archive = output / 'libc-exec.a'
    staged = output / 'libc-exec.a.tmp'
    shutil.copyfile(base, staged)
    subprocess.run([ar, 'd', staged, *REMOVED], check=True)
    subprocess.run([ar, 'rs', staged, *objects], check=True)
    nm = subprocess.run([sdk / 'llvm-nm', '--defined-only', '--extern-only',
                         '--format=posix', staged], capture_output=True, text=True, check=True)
    (output / 'symbols.txt').write_text(nm.stdout)
    symbols = Counter(line.split()[0] for line in nm.stdout.splitlines()
                      if len(line.split()) >= 3)
    dispatch = {}
    for name in ('malloc','calloc','realloc','free','errno','strtok'):
        member = f'libc_a-{"malloc" if name=="free" else name}.o'
        obj = output / f'dispatch-{name}.o'
        obj.write_bytes(subprocess.check_output([ar, 'p', base, member]))
        undefined = subprocess.check_output([sdk / 'llvm-nm', '--undefined-only',
            '--format=posix', obj], text=True)
        names = {line.split()[0] for line in undefined.splitlines() if line.strip()}
        dispatch[name] = {'member': member, 'passed': '__getreent' in names and '_impure_ptr' not in names,
                          'undefined_symbols': sorted(names)}
    lock_dispatch = {}
    for name in ('findfp','envlock','tzlock'):
        member = f'libc_a-{name}.o'
        obj = output / f'lock-dispatch-{name}.o'
        obj.write_bytes(subprocess.check_output([ar, 'p', base, member]))
        undefined = subprocess.check_output([sdk / 'llvm-nm', '--undefined-only',
            '--format=posix', obj], text=True)
        names = {line.split()[0] for line in undefined.splitlines() if line.strip()}
        lock_dispatch[name] = {'passed': any(n.startswith('__retarget_lock_') for n in names),
                               'undefined_symbols': sorted(names)}
    counts = {name: symbols[name] for name in REQUIRED}
    heap_symbols = [name for name in symbols if name in (
        '__malloc_av_', '__malloc_sbrk_base', '__malloc_current_mallinfo')]
    passed = all(count == 1 for count in counts.values()) and not heap_symbols and all(
        check['passed'] for check in dispatch.values()) and all(check['passed'] for check in lock_dispatch.values())
    report = {'passed': passed, 'archive': str(archive), 'base_archive': str(base),
              'base_sha256': hashlib.sha256(base.read_bytes()).hexdigest(),
              'archive_sha256': hashlib.sha256(staged.read_bytes()).hexdigest(),
              'inputs': inputs, 'removed_members': REMOVED,
              'entry_point_definitions': counts, 'upstream_heap_symbols': heap_symbols,
              'checks': checks, 'ordinary_dispatch': dispatch, 'lock_dispatch': lock_dispatch, 'ready_for_application_integration': False,
              'minimum_exec_library_version': 5,
              'public_headers': str(public),
              'remaining': ['Capability-integer printf/scanf formats and the remaining libc object-copy audit.',
                            'pthread detach/cancellation, timed synchronization and WebKit dependencies.',
                            'Unsupported allocator statistics/tuning extensions.']}
    (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    if not passed:
        raise SystemExit('allocator symbol audit failed; inspect exec-allocator/report.json')
    staged.replace(archive)
    print('PASS: one Exec allocation family, task-local dispatch, locks and native I/O/time/startup adapters')
    print(f'Archive: {archive}')


if __name__ == '__main__':
    main()
