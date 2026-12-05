# Newlib purecap feasibility gate

This is an experiment for the SpiceOS **application** runtime. A reproducible
purecap foundation patch and native QEMU tests are now available. It does not change
the kernel's runtime, install a system SDK, or select newlib for production.
The candidate is upstream newlib 4.6.0.20260123, downloaded from Sourceware and
pinned by SHA-256 in `tools/probe_newlib_runtime.py`.

```
make probe-newlib-runtime
# Offline alternative with the same verified release archive:
make probe-newlib-runtime NEWLIB_ARCHIVE=/path/to/newlib-4.6.0.20260123.tar.gz
```

Network access is needed only for the initial download. A cached archive in
`build/runtime/newlib/` is reused. Python 3.12+ and the CHERI LLVM SDK are required.
Use `python3 tools/probe_newlib_runtime.py --help` to change the SDK/output path.
The target is RISC-V bare-metal purecap, deliberately avoiding FreeBSD OS macros
and host libc. Upstream source, configuration, generated headers, probe objects,
logs and `report.json` remain under `build/runtime/newlib/`. `sysroot/usr/include`
is a candidate header staging area, **not a complete usable sysroot**.

The command returns nonzero for a failed compile/build check and preserves all
evidence. A zero result still does not establish native runtime correctness;
`ready_for_integration` stays false until the native acceptance tests exist.

## What the gate checks

- Compile the candidate's own C/stdio/reentrancy headers with purecap assertions.
  Newlib headers precede Clang resource headers: putting Clang's `stdint.h`
  first can hide defects in newlib's `stdint.h`.
- Check jmp_buf capability alignment and minimum RISC-V register save capacity.
  Compile the upstream setjmp assembly separately; assembler acceptance alone
  does not establish capability preservation.
- Check 64-bit file offsets, compiler TLS generation and lock-free integer atomics.
- Compile SpiceOS's shared capability-preserving strings independently.
- Attempt the full stock newlib build with retargetable locks and no supplied
  syscalls. No platform hooks or placeholder successful syscalls are added.

## Initial source and platform findings

Upstream `sys/_intsup.h` classifies `__INTPTR_TYPE__` by ordinary C integer type.
CHERI Clang defines it as `__intcap`, which hits its unsupported-type error.
Do not force intptr_t to long or pretend capabilities are ordinary 128-bit
integers: pointer-sized integer formats and varargs need a coordinated port.

Upstream RISC-V `sys/asm.h` defines register stores as `sd` and loads as `ld`;
`setjmp.S` uses those to save ra, sp and the saved registers. Its jmp_buf uses
8-byte-aligned long long elements. Both its layout and save/restore implementation
need a purecap port. Its memcpy/memmove implementations also need replacing or
porting to preserve capability tags; the SpiceOS shared source is a starting point.

The initial audit found no public current-task or task-local storage interface;
`FindTask(NULL)` returns null. Exec version 3 now appends task-storage operations
and normal task-exit cleanup without changing Task_t or saved-register layouts.
This runtime uses that storage, not compiler TLS; general _Thread_local setup
for loaded applications remains a separate requirement.

## Recorded first run

The stock release configured successfully with the installed CHERI Clang 17.
The candidate's measured sizes are: capability 16 bytes, address/size_t/time_t/
off_t 8 bytes each, _reent 464 bytes, FILE 320 bytes and va_list 16 bytes.
Layout measurement, 64-bit offsets, compiler TLS generation and shared SpiceOS
strings compiled. These are compilation results, not execution results.

The full header probe and library build failed in `sys/_intsup.h` on __intcap.
The C atomic-header probe also failed through these headers; this does not show
that the CPU lacks integer atomic instructions. The jump-buffer probe reported
8-byte alignment and 208 bytes of storage, against this candidate register
layout's 16-byte alignment / 320-byte capability save-area requirements. The
stock setjmp assembly was accepted by the assembler, reinforcing why a successful
compile alone is insufficient here.

## Experimental purecap foundation

```
make probe-newlib-purecap NEWLIB_ARCHIVE=/path/to/newlib-4.6.0.20260123.tar.gz
make test-newlib-runtime
```

The patched experiment uses `build/runtime/newlib-purecap/`, separate from the
stock baseline. The versioned patch recognizes __intcap without narrowing it,
makes stdatomic.h include its required integer types, and supplies a 336-byte,
16-byte-aligned jmp_buf. The architecture strings are generated from the shared
SpiceOS implementation, with portable upstream stpcpy/memrchr. Generation hashes
are recorded in the report. Sources under this build directory are generated;
put changes in the repository patch/shared source rather than editing them there.

The shared assembly in `libc/riscv/setjmp.S` saves/restores ra, sp, s0-s11 as
capabilities and preserves fs0-fs11/FCSR when floating point is enabled. It reads
mstatus and is specific to the current SpiceOS machine-mode execution model.
FreeType's browser aliases now use this same implementation.

Capability integer printf/scanf PTR macros are intentionally absent in the
experimental inttypes.h. Fixed-width formats remain available. This prevents
silently using ordinary long/int varargs slots for a capability. Implementing and
testing the stdio capability formats remains necessary for a complete libc.

The native test builds a separate kernel against the candidate jump header and
candidate copy implementations. It checks exact tags/bounds/permissions for all
12 saved capability registers, zero and nested jumps, all 12 saved floating-point
registers and FCSR, mixed integer/data/function-pointer/capability-integer
varargs, and pointer-bearing memcpy plus overlapping memmove. It also runs the
existing Exec memory/preemption, two-hart, DOS and desktop checks. Production
kernel behavior is unchanged. The test uses a fresh disposable filesystem.

QEMU must use `tcg,thread=single`: this installed CHERI emulator warns that its
tagged memory is not safe with MTTCG and the first MTTCG attempt aborted inside
the emulator. Two guest harts are still exercised under single-thread TCG.

The patched candidate now builds both `libc.a` and `libm.a`, and all compile
probes pass. Native subset tests also passed against the candidate copy backend. Passing these tests
or building an archive does **not** establish a complete usable newlib port.
The Exec allocator bridge below now has native tests; automatic task reentrancy is now tested too. DOS descriptors, upstream stdio and loaded application startup now have native
adapters and an isolated acceptance image, as described below.

## Exec allocator bridge

```
make newlib-exec-allocator
make test-newlib-allocator-host
make test-newlib-runtime
```

Run `make probe-newlib-purecap` first when the candidate has not been built.
The new artifact is `build/runtime/newlib-purecap/exec-allocator/libc-exec.a`.
It is a separate copy of the candidate libc with upstream dlmalloc members
removed and the Exec bridge inserted. The symbol audit requires exactly one
definition of every supported allocation entry point and no upstream heap-state
symbols. The original candidate archive and production images are unchanged.
`exec-allocator/report.json` records source/archive hashes and audit results.

`exec_alloc.c` implements _malloc_r, _calloc_r, _realloc_r, _free_r, _memalign_r,
_valloc_r, _pvalloc_r, _malloc_usable_size_r and _malloc_trim_r. Every block owns
one AllocVec allocation; free returns the exact original capability to FreeVec.
No _sbrk heap, global libc pool or cache is introduced. Exec performs allocation
locking with preemption disabled, so the bridge does not add a second pool lock.
Other newlib facilities now use the retargetable lock implementation described below.

The bridge provides max_align_t alignment, checked size/alignment arithmetic,
explicit calloc zeroing and capability-preserving realloc copying. A failed
realloc retains the original block. Realloc also retains over-alignment.
Malloc(0)/calloc with a zero total return a freeable minimum allocation;
realloc(nonnull,0) frees and returns null. Valloc uses 4096-byte alignment;
pvalloc rounds the size to a page (zero requests allocate a page). Trim returns
zero because there is no libc reserve to release. Unsupported allocator
statistics/tuning and legacy cfree do not fall back to upstream malloc; their
missing implementations make attempted use fail to link.

Alignment/size metadata is a prefix within the Exec allocation. The payload
capability retains that backing allocation's bounds, including the prefix; this
is not an exact payload-bounds allocator. Return the original capability to
free/realloc, without manually narrowing it. Supporting tight payload-only
bounds requires a later out-of-band metadata design or an Exec introspection API.
Do not mix these pointers with the browser's current allocation adapter or pass
them directly to FreeVec.

The caller supplies a real newlib _reent context for each task. Failures set only
that context's _errno; success and free preserve it. Cross-context free/realloc
within the same allocator are supported. This is explicit-context reentrancy,
not yet automatic task-local errno. The ordinary malloc/calloc/realloc wrappers now use dynamic task dispatch, as
described below. Normal applications are not switched to this archive yet.

Host tests use ASan/UBSan, injected backend failures, a deliberately dirty backend,
explicit live-allocation counters and eight workers. LeakSanitizer is disabled
because it cannot run under this environment's tracing; live allocations are
checked explicitly. Native tests link the replacement archive against actual
Exec, verify tags/bounds survive realloc, exercise alignments through 64 KiB,
check error-context isolation and run two allocator workers alongside the existing
memory, preemption, DOS and desktop checks. Both suites passed. Retained native
evidence is under `build/runtime/newlib-purecap/qemu-exec-allocator/`.

## Task-local context and cleanup

`make probe-newlib-purecap` now enables __DYNAMIC_REENT__ in the candidate's own
sys/config.h and compiles all wrappers consistently. `make newlib-exec-allocator`
replaces upstream __getreent with `exec_context.c`. The archive audit checks
malloc, free, calloc, realloc, errno and strtok objects for __getreent references
and rejects global _impure_ptr dispatch. Upstream compatibility/global stdio data
can still exist; it is not used as an emergency per-task error context.

Each task/image pair gets a lazily allocated, initialized struct _reent through
Exec v3 task storage. Ordinary malloc and errno obtain it automatically. A
runtime image's private key distinguishes it from another image linked into the
same task. No scheduler changes to ctp or a global _impure_ptr switch are needed.

An application startup can call `SpiceOSNewlibTaskInit()` explicitly and check its
boolean result before using libc. This is the recoverable initialization path;
if implicit __getreent initialization fails or Exec is too old, ordinary libc
fails explicitly rather than sharing a global fallback or dereferencing null.
Initialize the runtime before registering other task resources whose cleanup
uses libc: storage destructors run in reverse registration order.

`SpiceOSNewlibTaskFini()` releases the calling task/image context explicitly. It
runs upstream _reclaim_reent (including tracked temporary buffers and the cleanup
callback), then returns the context's original raw capability to Exec. Repeated
fini is harmless, and a later ordinary call initializes a fresh context. User
malloc allocations are not automatically freed: they may belong to other tasks.

Normal task return invokes all registered storage destructors before removing the
task from scheduling. Callbacks run outside the storage and scheduler locks, with
the current context still discoverable. Recursive release of the same key is
rejected; new storage is rejected once task exit begins. Forced termination and
image unloading before callbacks finish are not supported by this mechanism.
The generic storage service does not depend on newlib or change the Task_t ABI.

The test kernel exercises ordinary malloc/calloc/realloc/free and errno, distinct
context/error addresses under preemption, independent strtok state, explicit
cleanup/reinitialization, allocation during cleanup and automatic cleanup on both
worker task exits. An observer checks that both tasks finished and each cleanup
ran exactly twice. Native evidence is retained under
`build/runtime/newlib-purecap/qemu-task-context/`, including result.json and serial.log.
Run `make test-newlib-runtime` to repeat it on a fresh disposable disk.

The candidate uses function/data sections and the test link uses --gc-sections,
so real upstream stream data and _reclaim_reent can be used without linking
unused stdio operations. The descriptor adapters below now connect real upstream
stdio. Retargetable locks are provided as described below. The production browser
continues to use its existing runtime while the remaining purecap audit proceeds.

## Retargetable locks

The isolated `libc-exec.a` archive now removes upstream's dummy `lock.o` and
supplies all ten retargetable lock entry points and eight static locks from
`exec_locks.c`. Static locks need no lazy allocation. Dynamic locks allocate
through Exec directly, outside the libc heap. Allocation failure and invalid
ownership fail explicitly because the lock-init ABI has no error return.

Ownership uses the existing per-task/image `_reent` context, obtained through
`__getreent`. This avoids relying on compiler TLS or the legacy FindTask API.
The context remains discoverable throughout normal cleanup. Applications must
release their locks before explicit context teardown or task exit. Recursive
locks track depth; non-recursive try-lock fails even for the current owner.
Closing a lock requires no owners or remaining users; static locks cannot be
closed. Wrong-owner release and recursion overflow fail explicitly.

Contended locks now sleep using Exec version 4 WaitWord/WakeWord. An atomic
held word closes the release-before-enqueue race without a wrapping counter; final recursive release wakes
contenders. A short atomic gate still protects owner/depth changes and is never
held across context lookup, allocation, waiting or I/O. No interrupt-handler use, fairness, owner-death
recovery or forced termination while holding a lock is supported. This is an
intermediate runtime layer, not the complete WebKit threading platform.

The archive audit verifies one definition of every hook/static lock and checks
that upstream stdio, environment and timezone objects reference the hooks.
`make test-newlib-locks-host` exercises eight workers, exact shared update
counts, recursive depth, try-lock exclusion, destruction and invalid contracts
under ASan/UBSan. `make test-newlib-runtime` additionally requires native lock
ownership/exclusion success on two CHERI harts, alongside allocator/context
cleanup, DOS and desktop tests. Native evidence is in
`build/runtime/newlib-purecap/qemu-retarget-locks/`.

## Capability-preserving sorting

`patches/purecap-qsort.patch` retains upstream's sorting algorithm and changes
its purecap object swap to copy complete aligned capability slots through a
`may_alias` pointer type. Ordinary word or byte swaps lose CHERI tags even when
the array is a struct containing pointers. Partial and unaligned slots use byte
swaps; these cannot contain a valid complete aligned capability. Swap lengths
use `size_t` rather than truncating to `int`. Conventional targets retain their
existing swap implementation.

The patch covers `qsort`, GNU `qsort_r` and BSD `__bsd_qsort_r`, which compile
from the same upstream source. Native tests sort objects containing bounded data
pointers, function pointers and capability integers, checking exact capability
identity after sorting. Sizes around insertion/pivot thresholds, sorted/reverse/
shuffled/duplicate inputs and unaligned odd-sized byte objects are exercised.
Run `make probe-newlib-purecap` followed by `make test-newlib-runtime` to rebuild
and test the actual candidate implementations. This is one part of the libc
object-copy audit; other interfaces still require review.

## DOS descriptors and upstream stdio

`exec_io.c` implements reentrant open/close/read/write/seek/stat/isatty/unlink
hooks and ordinary descriptor wrappers. Upstream newlib supplies fopen/fdopen,
fread/fwrite, seeking, buffering, formatted I/O and stream errors. The candidate
configuration enables C99 and long-long formats, including `%zu`. Capability
integer formats remain deliberately unavailable; this does not complete the
CHERI formatting audit.

Descriptors belong to one task and one runtime image. Slots 0–2 are reserved;
stdout/stderr write through serial.device. Console input returns ENOTSUP.
There are eight DOS file slots per task/image, also subject to DOS's eight
system-wide handles. Do not share descriptors or FILE objects between tasks.
Read/write access violations return EBADF, exhausted local slots return EMFILE,
and DOS errors translate into the supplied `_reent`'s errno. Success does not
clear errno. Task context cleanup releases remaining raw handles and the library
reference after newlib's reentrancy cleanup. Worker tasks must explicitly close
their streams before finishing; candidate FILE objects are image-global.

DOS version 2 appends `OpenFileFlags` and `FileSize`; the original version 1
function-table prefix and legacy open modes remain usable. The flag interface
supports read/write, create, exclusive creation, truncation and append. Creation
and exclusive checks run under the DOS lock. Append writes determine EOF under
that same lock even after a seek or another handle's write. Reads and SEEK_END
refresh file size. fstat reports native size and file type, without inventing
POSIX ownership or timestamps. Creation uses the filesystem's native ACL policy;
the open mode argument does not implement Unix permission bits. Only F_GETFL is
implemented by fcntl; unsupported flag/descriptor operations return ENOTSUP.

## Clocks and loaded application startup

`exec_time.c` implements CLOCK_MONOTONIC from QEMU virt's 10 MHz timebase, with
100 ns resolution and overflow-safe counter scaling. CLOCK_REALTIME uses the
platform RTC nanosecond reading. The same reading backs `gettimeofday` and
`time`, which report microseconds and seconds respectively. RTC errors
propagate to the caller. Unknown clock IDs return EINVAL. Timezone output and
CPU-time `clock()` return ENOTSUP.

On Exec v10, `CLOCK_THREAD_CPUTIME_ID` measures the current task's dispatched
time with 100 ns resolution. It includes time spent in kernel code while the
task is dispatched and excludes time while another task or the idle loop runs.
Earlier Exec versions return ENOSYS for this clock. Sleep deadlines still use
the realtime or monotonic clock.

Exec v6 provides `nanosleep` and `clock_nanosleep`. Relative sleeps use
monotonic ticks. Absolute sleeps accept realtime and monotonic deadlines.
Both calls are deferred cancellation points for adapter workers, with direct
wakeups on Exec v9. SpiceOS has no POSIX signal interruption for these sleeps,
so the remaining-time argument is left untouched. Include
`<spiceos/exec_time.h>` before other time headers to expose this subset.

The archive builder stages public runtime headers under `sysroot/usr/include/spiceos`.
`<spiceos/exec_startup.h>` supplies `SpiceOSNewlibRunMain(argc, argv, Main)` for a
resident program's `app_main` entry. It initializes task-local libc, runs retained
init-array constructors, invokes Main and handles either its return or exit().
Shutdown runs atexit handlers, reverse-order fini-array destructors, closes the
image's streams (flushing buffers), and releases remaining descriptors/reentrancy.
The exit status returns to the caller. _Exit/_exit skip callbacks and stream
flushing but release the task context and raw descriptors. Calling exit outside
the owning main task fails explicitly. Process IDs/signals are not emulated.

Startup is single-use per resident image. Join application workers before Main
returns or calls exit: shutdown closes image-global streams and runs image-global
callbacks. This is trusted machine-mode loading through program.library, not
process isolation or unload support. The runtime does not yet provide general
compiler TLS, environment setup, C++ ABI services or sleeping pthread primitives.

Upstream stdio's double/long-double argument conversions need compiler-rt's
`extenddftf2` and `trunctfdf2`. The builder compiles these from the matching CHERI
LLVM checkout (default SDK-relative `llvm-project/compiler-rt`; override with
`--compiler-rt`). Their sources and headers are hashed in the archive report.
They retain LLVM's Apache-2.0 with LLVM-exception license; no sources are copied
into the kernel or upstream newlib tree.

`make test-newlib-runtime` builds a separate application image and installs two
copies only on the disposable test disk. A native test task with normal desktop
user/group credentials loads each through program.library. It checks constructor
execution, task-local allocation, real snprintf/sscanf (integer, size and floating
formats), descriptor errors and exhaustion, fdopen/fopen buffering, r+/w/a+
semantics, EOF/clearerr, monotonic/RTC time, and both Main return and exit(). The
caller checks the flushed report after atexit/destructor execution and rejects a
second startup in the same resident image. An intentionally unclosed descriptor
also exercises context teardown. The filesystem service now uses a shared 32 KiB stack-size definition: its
write/metadata chain exceeds the previous 8 KiB before interrupt frames, and
could overwrite the adjacent worker stack during this acceptance workload.
The existing two-hart allocator, context, lock,
capability-copy/sort, DOS and desktop checks remain required.

## First browser dependency: Brotli decoder

```
make newlib-brotli
make test-newlib-brotli
# Optional retained native evidence; choose a new directory:
make test-newlib-brotli NEWLIB_BROTLI_TEST_OUTPUT=/tmp/newlib-brotli-evidence
```

The first dependency experiment builds the existing browser's pinned Brotli
1.2.1 common/decoder sources against the candidate newlib sysroot. Brotli is
already used by the browser's WOFF2 font path. This creates separate
`brotli/libbrotlicommon.a` and `brotli/libbrotlidec.a` under the candidate build;
production browser objects and upstream sources are unchanged. Decoder headers
are staged under `sysroot/usr/include/brotli`. No host include paths, browser
private libc headers, encoder, or new dependency downloads are used.

The builder requires the exact sources.lock.json revision and rejects modified
or untracked C/header inputs. It records source hashes, compile commands, archive
hashes and the runtime archive hash in `brotli/report.json`, with a copy of
Brotli's MIT license alongside the archives. Its symbol audit checks public
decoder entry points, rejects embedded libc allocation/copy definitions, and
requires external malloc/free/memcpy references. `native_tested` remains false in
this compile-only report; QEMU evidence separately records the loaded image hash
and required success markers.

The loaded application variant tests default allocation and custom callbacks
backed by ordinary newlib malloc/free. Callback frees must receive the exact
original capability, and live allocations must return to zero. A checked-in
85-byte fixture expands to 12,640 bytes of generated text; rebuilding does not
require a host codec. Fragmented input/output, trailing input ownership, every
truncated prefix, insufficient output, invalid window bits and persistent failure
at each reached allocation boundary are exercised. Both normal Main return and
exit(), plus the existing kernel concurrency/DOS/desktop checks, remain required.
This establishes a decoder/runtime integration exercise, not a complete browser
font pipeline, Brotli HTTP support, or WebKit compatibility.

## C++23 allocation and container foundation

```
make newlib-cxx
make test-newlib-cxx
make probe-webkit-runtime
```

The first two targets build and exercise a limited no-exceptions C++ foundation
against the same newlib/Exec allocation family. The third is an upstream WTF
compile gate and currently returns nonzero: the pinned WebKit PlatformCPU.h
rejects 16-byte capability pointers with `Unsupported pointer width`. Its logs and
report are under `webkit-probe/`; a failed gate must not be treated as a JSC build.

`tools/build_newlib_cxx.py` uses the matching CHERI LLVM checkout's libc++ 17
source headers (override with `--libcxx`), not host libstdc++ or a host libc.
It generates __config_site from that checkout's template, records the LLVM
revision, all used header/source hashes and compiler arguments, and copies the
upstream license into `cxx/`. C++23 is selected to match the pinned WebKit
OptionsCommon.cmake requirement. Testing selected C++23 features does not establish
support for all of WebKit's compiler or standard-library requirements.

`libcxx-exec.a` contains the SpiceOS new/delete bridge and upstream libc++'s
verbose abort, synchronization, and clock implementations. Scalar/array,
ordinary/aligned, sized and nothrow forms all
use the existing malloc/_memalign_r/free family. Allocation failure returns null
for nothrow forms; the no-exceptions ordinary forms abort instead of returning
an invalid object. New-handler customization is not implemented. Newlib's existing
__cxa_atexit/__cxa_finalize implementation handles static-object destruction; the
bridge supplies the resident image's __dso_handle. No replacement exit registry
or second heap is introduced. The symbol audit covers every supplied allocation
form and confirms the acceptance object uses __cxa_atexit registration.

The target libc++ profile uses the opt-in Exec pthread adapter for
`std::mutex`, `std::recursive_mutex`, `std::condition_variable` and
`std::call_once`. The runtime checks cross-task notification, timed waits
and the steady clock. Failures that would throw a system error terminate
through libc++'s no-exceptions path.

Public task-context/startup headers now preserve C linkage when included by C++.
The build explicitly preincludes the candidate C stdio.h: newlib's wchar.h uses
__FILE internally, while libc++'s cwchar wrapper needs FILE already declared.
This is an include-order adapter, not a replacement FILE definition. Use the
reported compiler arguments in `cxx/flags.json` for further experiments; this
archive is not a complete installed libc++/libc++abi SDK.

The loaded application variant checks std::vector growth and std::sort with
exact bounded data/function/integer capabilities, unique_ptr, over-aligned new
and array deletion, std::allocator/construct_at/destroy_n, nothrow failures,
std::span, basic std::expected, and lock-free 64-bit integer atomics. Global and
function-local static objects allocate during construction; native checks require
their destructors in reverse order after the application's atexit callback and
before fini-array cleanup. Both normal Main return and exit() are exercised.

The archive includes matching libc++abi RTTI support for `typeid` and
`dynamic_cast`. The loaded test checks successful and failed casts
across multiple and virtual inheritance and verifies the returned
capabilities. Failed reference casts and null polymorphic `typeid`
terminate through the no-exceptions runtime.

This profile disables exceptions, thread-safe local-static
initialization, filesystem, random_device and localization. The
out-of-line `std::thread` runtime remains outside this build.
It does not provide unwinding, the complete C++ ABI, new_handler, or general
atomic operations on 128-bit capabilities. Local statics must be initialized from
one task, and all workers must finish before image shutdown as above.

The WTF probe compiles the actual upstream Platform.h with the real target and
these headers. It pins the recorded WebKit revision and records compiler evidence;
it does not change upstream sources or spoof OS/architecture/pointer-width macros.
The next platform design must distinguish 64-bit addresses/registers from
128-bit capabilities and audit pointer tagging, JSValue representation, copying,
GC roots and atomics before attempting JavaScriptCore. A classification fix alone
will not establish capability-safe engine behavior.

## Staged WTF platform and memory support

`make webkit-runtime` builds a pinned-header overlay; `make test-webkit-runtime`
runs its real WTF small-memory helper in loaded applications. The initial port
classifies 64-bit addresses and 128-bit capabilities independently, identifies
SpiceOS without Unix/pthread macros, disables JIT/Wasm execution paths, and uses
the shared capability-preserving memmove for small object copies. Native tests
cover exact data/function/integer capabilities, overlap and byte-copy boundaries.
The original helper's tag loss was reproduced before applying the copy patch.

`make probe-webkit-purecap` now passes the patched platform headers and returns
nonzero at the deliberately guarded full-JSValue consumer boundary. An opt-in
32-byte tagged value-record experiment now preserves cell capabilities through
containers and slot copies, with native scalar-state and tracing-extraction
checks. The next opt-in layer now supplies primitive JSValue constructors,
checked extraction and encode/decode, with native numeric-boundary and call-ABI
tests. An additional storage experiment now tests 32-byte value Registers, a typed
96-byte candidate frame header and bounded argument/local views. Heap operations,
C-loop execution and concurrent decoding remain unavailable. A fourth profile now
adds owned experimental frames, managed-chain walking and value-cell enumeration,
with compiler-derived layout constants; VM/native stack and full GC integration
are still pending. The independent layout probe still shows why upstream's original 8-byte
EncodedJSValue cannot hold a 16-byte capability. This is not a WTF library or JavaScriptCore engine build. The
[WTF/JSC purecap audit](../../apps/browser/webkit/PURECAP.md) records the patch
scope, reproducible checks and required representation/GC/slot migration.

## Next implementation boundary

Complete the capability-integer stdio format ABI and remaining libc object-copy
and allocation audit, then extend dependency validation beyond the Brotli
decoder before attempting JavaScriptCore. Shared cross-task descriptors/streams, sleeping
synchronization and the remaining C++ ABI remain separate work. Kernel code stays
freestanding; networking's resource policy remains explicit.

References:

- Official releases: https://sourceware.org/ftp/newlib/index.html
- Runtime hooks/reentrancy/locking: https://sourceware.org/newlib/libc.html
- AROS layering: https://developers.aros.org/cs/documentation/autodocs/stdc.html


The sleeping-lock acceptance target is `make test-newlib-sleeping-locks`.
Set `NEWLIB_SLEEP_TEST_OUTPUT` to a new directory to retain serial logs and a
result manifest. The wait/wake API was introduced in Exec version 4; the
current runtime archive requires version 5 for the thread lifecycle adapter.
It proves native TASK_WAITING entry, bounded wake counts, address matching across
capability bounds, and 200 two-way handoffs, alongside real libc lock contention,
context cleanup and loaded startup. Host lock tests use condition-variable waits
with ASan/UBSan; they do not substitute for the native scheduler tests.
This is the wait/wake foundation for pthread support. The pthread lifecycle adapter below is the next increment;
condition variables, timed waits, cancellation and target ICU remain unimplemented;
CMake Threads must continue to fail until actual pthread entry points exist.


### Joinable thread compatibility over Exec

`<spiceos/exec_pthread.h>` explicitly exposes a partial adapter using upstream
newlib pthread types. Include it before other newlib headers in strict feature
profiles. Supported calls are pthread_create, pthread_join, pthread_exit,
pthread_self, pthread_equal, and attribute init/destroy/getstacksize/setstacksize.
No global POSIX thread availability macro is installed into the sysroot.

Creation allocates a native Task_t and stack, prepares Exec join bookkeeping,
and calls AddTask. Existing Exec code assigns the hart and inherits credentials,
current directory and the creator's priority. The worker uses the existing
per-task newlib context and task storage. Normal return or pthread_exit enters
the existing Exec task-exit cleanup path; join waits for the final stack switch
before freeing the task control, stack and adapter record. Capability-valued
arguments/results use typed pointer fields. Numeric IDs never encode pointers
and are not reused; exhaustion returns EAGAIN. Initial-task IDs live in the
existing newlib context rather than separate deferred cleanup callbacks.

Default stacks are 64 KiB. The adapter accepts inherited scheduling
with stack sizes from 64 KiB to 16 MiB in 4 KiB steps. Other attributes return
ENOTSUP. pthread_exit is supported inside adapter-created workers; initial
application shutdown continues through SpiceOSNewlibRunMain. Join returns
EDEADLK for self, ESRCH for unknown/already-joined IDs, and EINVAL for competing
joiners. Exec v7 adds the opt-in `pthread_timedjoin_np` extension with an
absolute `CLOCK_REALTIME` deadline. It returns `ETIMEDOUT` when the deadline
expires before retirement. The result slot is written only on success, and
a timed-out thread can still be joined. An already retired worker can be
joined immediately with an expired deadline.

Exec v8 supports detached creation and `pthread_detach`. The worker
runs task-local cleanup before Exec reclaims its stack and task record
after the final stack switch. Detachment rejects an active join claim.
Images stay resident. Applications must coordinate detached worker
completion before main shutdown if workers still use application state.

The archive now requires Exec version 5. `make test-webkit-runtime` includes
loaded-image thread tests on both harts: normal/explicit exit, context/errno
isolation, cleanup before join, restricted capability results, repeated/batched
creation, competing joiners, timed join and retry, invalid attributes and
failed-AddTask preparation unwinding. These run alongside the existing C++, frame, memory, DOS and LVGL
acceptance checks. This adapter does not establish a complete WTF threading port.


### Private pthread synchronization over Exec waits

The explicit `<spiceos/exec_pthread.h>` adapter now supplies mutex init/destroy,
lock/trylock/unlock, mutex attribute init/destroy/gettype/settype and private
sharing attributes. Normal/default, recursive and error-checking mutexes are
supported. Ownership is a typed native Task_t capability; the held/unheld word
uses Exec WaitWord/WakeWord. Non-owners receive EPERM, error-checking self-lock
returns EDEADLK, and busy try-lock returns EBUSY. Short registry gates protect
metadata and are not held across sleeping waits or allocation.

Condition init/destroy/wait/signal/broadcast and private-sharing
attributes are also implemented. A condition wait registers a stack-resident
waiter before releasing the mutex. Signal selects one queued waiter; broadcast
selects all current queued waiters. Each waiter has a separate notification word,
so a signal arriving before the native wait is retained without a wrapping
sequence counter. The original mutex is reacquired before returning. Binding to
a mutex lasts until all active waits return; another mutex is rejected with
EINVAL during that interval. Recursive depth greater than one is rejected
without releasing the mutex.

Exec v6 enables `pthread_mutex_timedlock` with an absolute `CLOCK_REALTIME`
deadline. Immediate acquisition and recursive locking can succeed with an
expired deadline. A contended lock returns `ETIMEDOUT` when the deadline
expires. Exec v6 also enables `pthread_cond_timedwait`. Condition attributes select
`CLOCK_REALTIME` (the default) or `CLOCK_MONOTONIC`. Both use the Exec
timer to sleep and reacquire the mutex before returning after a signal
or timeout. Realtime deadlines are translated from the RTC before sleeping
and checked again after a timer wake.

Newlib's existing 32-bit handles name typed metadata; handles never encode
pointers and IDs never get reused. Static initializers allocate lazily, with
concurrent initialization serialized. Allocation failure returns ENOMEM and ID
exhaustion EAGAIN. Active calls pin their metadata, including waiters selected
by signal that have not reacquired their mutex. Destruction returns EBUSY while
objects are owned or used. Callers must retain handle storage throughout all
calls, stop users before destruction, release locks before task exit, and
destroy objects before unloading their image. There is no automatic image
resource reclamation, owner-death recovery, priority inheritance, fairness,
process-shared synchronization or interrupt use.

The full WebKit runtime acceptance target now exercises four-way contention,
recursive/error-checking ownership, foreign unlock, lazy/static handles, stale
handle rejection, empty signaling, mutex binding, one-consumer signal and
multi-consumer broadcast. It also checks that selected/waiting users block
destruction and that capability-valued worker results survive. Timed waits
exercise realtime signaling and expiry, monotonic expiry, invalid deadlines,
and mutex reacquisition. General pthread
availability and the remaining WTF/JavaScriptCore integration are still pending.


### Thread-specific keys and once over Exec task contexts

The explicit pthread adapter now implements key_create/key_delete,
setspecific/getspecific and pthread_once. Key values live in a typed list owned
by the existing newlib task context, which already resides in Exec task storage.
Numeric key IDs are never reused and never encode pointers. Deleted keys stop
resolving immediately; deletion does not invoke destructors or free user values.
Per-task value nodes are reclaimed when the runtime context is finalized.

Before libc reentrancy and I/O cleanup, the context clears each non-null value
and invokes its live key's destructor outside metadata gates. Callbacks can use
the existing libc context, read/set keys, delete keys and create new keys/values
without registering additional Exec task storage during exit. Reinstalled values
are visited for at most PTHREAD_DESTRUCTOR_ITERATIONS (four) passes; remaining
values are discarded without further destructor calls. Selected callbacks pin
key metadata through concurrent/self deletion. A selected callback may complete
after deletion. Callback code and user values must remain valid until callbacks
finish; destructors must return normally. Worker identity remains stable through
cleanup, including after ordinary return and pthread_exit.

Once controls publish completion only after their initializer returns. Competing
tasks sleep on Exec address waits; ordinary nested initialization is allowed,
and recursive use of the same control returns EDEADLK. Pending ownership is
Exec-allocated typed metadata rather than abandoned stack frames. pthread_exit
resets all controls owned by the exiting initializer and wakes waiters to retry.
This is initialization retry, not rollback of initializer side effects. Arbitrary
nonlocal jumps out of initializers are unsupported. Control storage and its image
must remain resident throughout every call and wait. Allocation failure can
return ENOMEM. Callers must use PTHREAD_ONCE_INIT and check return values.

The runtime context now checks its actual minimum Exec version (5) before
initialization. Loaded two-hart acceptance tests cover restricted capability
values, task isolation, clear-before-callback behavior, destructor reinstallation
and iteration limits, key creation/deletion during cleanup, stable identities,
once publication to competing tasks, nested/recursive once and retry after an
initializer exits with nested controls pending.

Adapter-created workers support cooperative deferred cancellation.
`pthread_cancel` records a request, including while cancellation is disabled.
Enabled workers check it at `pthread_testcancel`, in condition waits and
clock sleeps on Exec v6, and in joins on Exec v7. Exec v9 wakes these waits directly
through a second wait word. Earlier versions use timer slices of at most
20 ms to check for requests. Condition cancellation reacquires the mutex
before running cleanup handlers. Join cancellation releases the join claim
and leaves the target joinable.

Cleanup handlers run in reverse registration order before task-local cleanup,
and a join returns `PTHREAD_CANCELED`. Explicit `pthread_exit` also runs
active cleanup handlers. Cancellation points in other blocking calls,
asynchronous cancellation, general join-cycle detection, complete pthread
feature exposure and ICU remain outstanding.
