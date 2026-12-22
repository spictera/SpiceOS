# Hybrid legacy RISC-V compartments (`legacy.library`)

SpiceOS programs are CHERI pure-capability images loaded by `program.library`.
`legacy.library` adds a **hybrid compartment** that runs ordinary 32-bit
RISC-V (ELF32, `EM_RISCV`, no CHERI ABI flag) programs inside SpiceOS, with the
same capability-based protection as native code.

A legacy binary runs under one **personality** that fixes its syscall register
convention. Two personalities share the same compartment machinery:

| Personality | Target ABI | `ecall` convention |
| --- | --- | --- |
| `LEGACY_PERSONALITY_AMIGA` | AmigaOS / MorphOS / AROS | `t6` = library family, `a6` = function, `a0..a5` args, `a0` result |
| `LEGACY_PERSONALITY_LINUX` | RV32 Linux user ABI | `a7` = syscall number, `a0..a5` args, `a0` result or `-errno` |

The personality is chosen when the compartment is created (from
`LegacyRunOptions_t.personality`, or sniffed from the ELF when `AUTO`) and is
**never inferred from a guest register**. The two conventions therefore cannot
collide: the Amiga personality never touches `a7`, and the Linux personality
never touches `t6`/`a6`. The same interpreter and the same capability-bounded
arena serve both, and an Amiga compartment and a Linux compartment can run side
by side as separate SpiceOS tasks.

## How it works

A legacy program is a plain 32-bit RISC-V binary. Instead of executing it
natively (where a legacy pointer in a register is an *untagged* capability and
could not safely name guest memory), `legacy.library` runs it on a small
RV32IM interpreter (`legacy/legacy_isa.c`) on a normal SpiceOS task.

The guest's entire address space is **one bounded CHERI capability**, the
*arena*:

| Region | Guest address |
| --- | --- |
| Loaded ELF segments | `LEGACY_BASE_ADDRESS` (`0x00080000`) upward |
| Bump-allocated guest heap (`AllocVec`/`AllocMem`) | above the image |
| Guest stack (`128 KiB`) | `LEGACY_STACK_TOP - LEGACY_STACK_SIZE` .. `LEGACY_STACK_TOP` (`0x0B000000`) |

Every guest load, store and service-call pointer is translated by
`LegacyArenaMap()` into a capability derived from the arena, bounded to exactly
the bytes requested, with only the load/store permission that access needs. A
guest address outside the arena returns `NULL`, which the interpreter reports
as a fault; a legacy program therefore cannot read or write any host memory,
cannot widen or forge a capability, and cannot reach any host object except
through the typed service calls below.

The host task runs the interpreter in bounded batches (8K instructions) and
yields to the scheduler between batches, so legacy programs are preemptible
without changing the scheduler.

The guest never executes a real machine-mode `ecall`: the interpreter catches
`ecall` in software and turns it into a host dispatch. The kernel's own
machine-mode `ecall` remains reserved for the scheduler yield, so guest service
calls cannot collide with the scheduler.

## Service calls — Amiga personality

The guest places the library family in `t6`, the function number in `a6` and
arguments in `a0..a5`, then executes `ecall`. The host reads `t6`/`a6`,
validates every pointer through the arena, calls the native SpiceOS library and
writes the result back to `a0`. The full numbering is in
[`exec/legacy_compat.h`](../exec/legacy_compat.h).

Supported families:

- **`exec.library`** — `AllocMem`, `AllocVec`, `FreeMem`, `FreeVec`,
  `OpenLibrary`, `CloseLibrary`, message ports (`CreateMsgPort`, `DeleteMsgPort`,
  `PutMsg`, `GetMsg`, `ReplyMsg`, `WaitPort`) and the no-op `Forbid`/`Permit`.
- **`dos.library`** — `Open`, `Close`, `Read`, `Write`, `Seek`, `DeleteFile`,
  `CreateDir`, `CurrentDir`, `Exit`, backed by the real `dos.library` and
  SpiceFS consent policy (so legacy programs are subject to the same
  file-permission prompts as native ones).
- **`utility.library`** — `ToUpper`, `ToLower`, `Stricmp`.
- **`legacy.library`** — `QUERY` (returns the ABI version) and `EXIT`.

## Service calls — Linux personality

The guest follows the standard RV32 Linux syscall ABI: `a7` selects the syscall
number, `a0..a5` are arguments, and `a0` returns the result or `-errno`. The
dispatcher (`legacy/linux_syscall.c`) maps them onto the same host services
and the same arena bounds checks. Supported today:

- file I/O — `openat`, `close`, `read`, `write`, `writev`, `lseek`, `unlinkat`,
  `mkdirat`, `fstat`, `fstatat`;
- process — `exit`, `exit_group`, `getpid`, `gettid`, `getuid`, `geteuid`,
  `set_tid_address`, `set_robust_list`, `sched_yield`, `rt_sigaction`,
  `rt_sigprocmask`, `uname`;
- time — `clock_gettime`, `gettimeofday`, `nanosleep`;
- memory — `brk` (query or move the guest heap break within the arena), and
  anonymous `mmap` / `munmap` / `mprotect` implemented the SpiceOS (SASOS) way:
  see below;
- `ioctl` returns `-ENOTTY` so `isatty()` is false.

Unsupported syscall numbers return `-ENOSYS`. The numbers are the asm-generic
RV32 (ILP32) table in [`legacy/linux_syscall.h`](linux_syscall.h).

### Memory mapping without an MMU (SASOS `mmap`)

SpiceOS is a single-address-space capability OS: there is no page table to
reprogram when a Linux guest calls `mmap`. Instead a mapping is a region of the
guest arena backed by **its own bounded capability**:

- the guest address space between the image and the stack is split — the heap
  (`brk` / `AllocVec`) grows up to `LEGACY_HEAP_LIMIT`, `mmap` regions grow up
  from `LEGACY_MMAP_BASE` toward the stack, so a heap object and a mapping can
  never alias;
- `mmap(MAP_ANONYMOUS)` carves a page-aligned region and records its
  `PROT_*` bits in the compartment's mapping table;
- the compartment's map callback (`LegacyArenaMap`) treats each mapping as a
  capability boundary: an access inside a mapping must stay within its bounds
  and obey `PROT_READ`/`PROT_WRITE`, and the arena's plain range does not
  reach inside a mapping. A store to a `PROT_READ` mapping faults in the
  interpreter exactly like an out-of-bounds access;
- `munmap` deactivates the region (whole-mapping granularity, since a
  capability cannot be split); `mprotect` updates its protection bits.

This is the capability model standing in for the MMU: the protection is the
capability's bounds and permissions, not a page-table entry.

[`tools/legacy_samples/linux_mmap_sample.c`](../tools/legacy_samples/linux_mmap_sample.c)
exercises it: `mmap` a page, write and read it back, `mprotect(PROT_READ)`, then
store to it and let the compartment fault. Run it with `make test-linux-mmap`.

## Writing a legacy program (Amiga personality)

Include [`legacy/stub.h`](../legacy/stub.h) and link with
[`legacy/stub.S`](../legacy/stub.S):

```c
#include <legacy/stub.h>

int main(void)
{
    long handle = LegacyOpen("SYS:hello.txt", LEGACY_FILE_MODE_CREATE);
    if (handle >= 0) {
        LegacyWrite(handle, "hello\n", 6);
        LegacyClose(handle);
    }
    LegacyExit(0);
    return 0;
}
```

```sh
clang --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 \
  -ffreestanding -nostdlib -I . \
  -Ttext=0x80000 -Wl,-e,_legacy_start \
  legacy/stub.S tools/legacy_samples/hello_legacy.c -o hello.elf
```

A sample lives at [`tools/legacy_samples/hello_legacy.c`](../tools/legacy_samples/hello_legacy.c).

A Linux-personality guest is an ordinary RV32 Linux binary (e.g. a static
musl-linked ELF); it uses `a7` syscall numbers directly and needs no SpiceOS
stub.

### Linux personality sample

[`tools/legacy_samples/linux_stack_sample.c`](../tools/legacy_samples/linux_stack_sample.c)
is a raw RV32 Linux-syscall program (no libc, no SpiceOS headers) that
exercises the guest stack (recursive frames, stack buffers) and proves the
Linux personality works end to end: it builds a string on the stack and writes
it with `write(1, ...)`, calls `uname`/`getpid`, opens and reads a file with
`openat`/`read`, and exits with `exit_group(42)`.

```sh
# Compile to ELF32 at >= LEGACY_BASE_ADDRESS, link, and run on the host
make test-linux-sample
```

The target builds the ELF32 with `clang --target=riscv32-unknown-elf -march=rv32im`,
loads it with `LegacyElfParse`, runs the RV32IM interpreter and Linux syscall
dispatcher through `tools/run_legacy_sample_host.c`, and asserts on the guest's
stdout and exit status. Because a static Linux binary has no `PT_INTERP` /
`PT_DYNAMIC`, auto-sniff cannot distinguish it from an Amiga image; the runner
passes `LEGACY_PERSONALITY_LINUX` explicitly, exactly as a SpiceOS launcher
should.

### Linux "chat" application sample

[`tools/legacy_samples/linux_chat_sample.c`](../tools/legacy_samples/linux_chat_sample.c)
is a small but real application shaped like a Slack-style CLI: it allocates a
message list with `heap_alloc()` on top of `brk()`, reads a nickname from
`/chat-config.txt`, stores three chat messages, prints a transcript to stdout
and writes it to `/chat-outbox.log`. It proves the Linux personality runs
application-shaped code (heap, files, formatting), not just hello-worlds.

```sh
make test-linux-chat
```

A full Slack or LibreOffice cannot run on this first cut — they need a dynamic
linker, TLS, threads, floating point, a GUI toolkit and hundreds of syscalls
that the RV32IM interpreter and Linux dispatcher do not implement yet. This
sample is the runnable proxy for that.

### Real static musl binary

A real, unmodified **static musl** RV32 program now runs end to end. The
`test-linux-musl` target builds musl 1.2.6 from the vendored `third_party/musl`
(`--target=riscv32`, `-march=rv32ima`, static, soft float), links the sample at
`0x80000`, and runs it through the real ELF32 loader, RV32IM interpreter and
Linux syscall dispatcher:

```sh
make test-linux-musl
# hello from musl on riscv32! len=7
# sample exited with status 0
```

Making musl work required these additions, all of which are now in the tree:

- **auxv on the initial stack** — musl's `__init_tls` reads `AT_PHDR`,
  `AT_PHNUM`, `AT_PHENT` to find `PT_TLS` and set the thread pointer (`tp`).
  The loader copies the program-header table into the arena (`AT_PHDR`) and
  `legacy/stack.h` lays out `argc`, `argv`, `envp`, the auxv and the strings
  (16-byte-aligned `sp`).
- **`set_tid_address` returns the tid** (not 0), so musl's `exit()` guard sees
  a valid `pthread_self()->tid` instead of crashing.
- **A-extension AMOs** — the interpreter now decodes `lr.w`/`sc.w` and the
  `amo*.w` operations including the `aq`/`rl` bits musl's atomics emit.
- **rv32 soft-float helpers** — musl's `printf` pulls `__addtf3` and friends
  (rv32 `long double` is 128-bit); the build script compiles compiler-rt's
  builtins with `-Xclang -fforce-enable-int128`.

A dynamic-linked or PIE musl binary, or one using threads/`futex`/`clone` or
file-backed `mmap`, still needs more work (see the status list below).

#### Tool-shaped static musl programs

The syscall surface is enough for real command-line tools built static against
musl. `make test-linux-tools` runs a probe that exercises the syscalls behind
`ls`, `mkdir`, `rmdir` and `grep`:

- `mkdir` / `rmdir` (→ `mkdirat`, `unlinkat(AT_REMOVEDIR)`)
- `stat` (→ `statx`, reports `S_IFDIR` for directories)
- `ls` (→ `openat(O_DIRECTORY)` + `getdents64` directory enumeration)
- `grep`-style file scanning (→ `openat`/`read`/`fgets`/`strstr`)

So a **static musl build of `grep`, `ls`, `mkdir`, `rmdir`** would run today
once compiled for rv32 with the same `build.sh` steps. `bash` is different: it
needs `fork`/`execve`/`wait4`, job-control signals, process groups and a real
`tty`/`ioctl`, none of which exist yet — so bash, pipes and pipelines do not
work. Threads (`clone`/`futex`) are likewise not implemented.

## Running a legacy program

Open `legacy.library` and call `Run`, choosing the personality explicitly when
you know it (or leave it `LEGACY_PERSONALITY_AUTO` to sniff the ELF):

```c
LegacyLibrary_t *legacy = (LegacyLibrary_t *)OpenLibrary(LEGACY_LIBRARY_NAME, 1);
LegacyRunOptions_t options = { 0 };
options.personality = LEGACY_PERSONALITY_LINUX; /* or AMIGA / AUTO */
int status = 0;
LegacyCompartment_t *compartment = legacy->Run("SYS:hello.elf", &options, &status);
if (compartment) {
    legacy->Wait(compartment, 5000);
    int code = legacy->ExitCode(compartment);
    legacy->Release(compartment);
}
CloseLibrary(&legacy->library);
```

`LegacyImageRecognised()` (from `legacy/legacy_elf.h`) sniffs a file header so a
launcher can pick `legacy.library` for ELF32 RISC-V images and
`program.library` for native CHERI images. When the personality is `AUTO`,
`LegacyElfPersonality()` picks Linux for a dynamic-linked image (`PT_INTERP` or
`PT_DYNAMIC` present) and Amiga otherwise.

## Status and next steps

This cut implements the compartment, ELF32 loader, RV32IM interpreter, both
personalities, and the exec/dos/utility and Linux syscall dispatchers.
Deliberately not yet included:

- materialising `argc`/`argv` into guest memory (the startup stub passes
  `argc=0`, `argv=NULL`);
- `intuition.library` display calls (the family is reserved but returns
  `LEGACY_E_NOTIMPL`);
- native `Message`/`Port` payload bridging (port handles exist, but message
  bodies are not yet copied between guest and host);
- floating-point (RV32F/D) and compressed (RV32C) instructions — reported as
  illegal instructions so a guest can implement them in software;
- an AmigaOS-style vector table (`jsr -offset(a6)`) trampoline that forwards
  through `__legacy_vector` to the same service dispatch;
- Linux `getdents64`, a real wall-clock bridge for
  `clock_gettime`/`gettimeofday`/`nanosleep`, and file-backed `mmap` (needs a
  page cache the capability model does not have).

Tests run on the build host: `make test-legacy-compat`,
`make test-legacy-e2e`, `make test-linux-syscall-host`, `make test-linux-sample`,
`make test-linux-chat`, `make test-linux-mmap`, `make test-linux-musl`,
`make test-linux-tools`.
