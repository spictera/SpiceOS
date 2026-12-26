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
RV32IM interpreter (`exec/legacy_isa.c`) on a normal SpiceOS task.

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
dispatcher (`libraries/linux_syscall.c`) maps them onto the same host services
and the same arena bounds checks. Supported today:

- file I/O — `openat`, `close`, `read`, `write`, `writev`, `lseek`, `unlinkat`,
  `mkdirat`, `renameat`, `renameat2`, `getcwd`, `chdir`, `faccessat`,
  `faccessat2`, `readlinkat` (returns `-EINVAL` on non-symlinks / `-ENOENT` when
  missing), `fcntl64` (`F_GETFD`/`F_SETFD`/`F_GETFL`/`F_SETFL`/`F_DUPFD`/
  `F_DUPFD_CLOEXEC`), `getdents64` (288-byte record buffer, nonzero `d_ino`),
  `fstat`, `fstatat`, `statx`;
- process — `exit`, `exit_group`, `getpid`, `gettid`, `getppid`, `getuid`,
  `geteuid`, `set_tid_address`, `set_robust_list`, `sched_yield`,
  `rt_sigaction`, `rt_sigprocmask`, `uname`, `getrandom` (backed by
  `virtio.entropy`);
- process management — `fork`/`clone` (no `CLONE_VM`/`CLONE_THREAD`), `execve`
  (forwards `argv` and resets mappings/cursors), `wait4`, `waitid`, `pipe2`,
  `dup`, `dup3`, `kill`; each process is its own compartment (see below);
- time — `clock_gettime`, `clock_gettime64` (zeroes full 16-byte `timespec`),
  `gettimeofday`, `nanosleep`;
- memory — `brk` and anonymous `mmap` / `munmap` / `mprotect` backed by
  per-region bounded CHERI capabilities in the guest arena;
- `ioctl` returns `-ENOTTY` so `isatty()` is false.

The RV32 interpreter (`legacy/legacy_isa.c`) supports RV32I + M + A (word) plus
read-only Zicntr CSRs (`cycle`/`time`/`instret`, low and high).
Unsupported syscall numbers return `-ENOSYS`. The numbers are the asm-generic
RV32 (ILP32) table in [`legacy/linux_syscall.h`](../legacy/linux_syscall.h).

### Processes each get their own arena

`fork` does **not** share the parent's hybrid memory region with the child.
SpiceOS is a single-address-space capability OS: the arena is one CHERI
capability owned by the compartment. A child is therefore a new compartment
with a **private, deep-copied arena**, so neither process can read or write the
other's memory (no shared mappings, no COW for now). `execve` replaces the
current compartment's arena contents with the new ELF; the arena is not
re-shared with anyone. Pipes (`pipe2`) are a host-side bounded buffer rather
than shared guest memory — a `read` on a pipe copies bytes into the guest's
own arena through the normal bounds-checked map callback. This is the same
model the host runner (`tools/run_legacy_sample_host.c`) implements, so the
process syscalls behave identically on the build host and in the kernel.

## Writing a legacy program (Amiga personality)

Include [`legacy_stub.h`](legacy_stub.h) and link with
[`legacy_stub.S`](legacy_stub.S):

```c
#include <libraries/legacy_stub.h>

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
  libraries/legacy_stub.S tools/legacy_samples/hello_legacy.c -o hello.elf
```

A sample lives at [`tools/legacy_samples/hello_legacy.c`](../tools/legacy_samples/hello_legacy.c).

A Linux-personality guest is an ordinary RV32 Linux binary (e.g. a static
musl-linked ELF); it uses `a7` syscall numbers directly and needs no SpiceOS
stub.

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

`LegacyImageRecognised()` (from `exec/legacy_elf.h`) sniffs a file header so a
launcher can pick `legacy.library` for ELF32 RISC-V images and
`program.library` for native CHERI images. When the personality is `AUTO`,
`LegacyElfPersonality()` picks Linux for a dynamic-linked image (`PT_INTERP` or
`PT_DYNAMIC` present) and Amiga otherwise.

## Status and next steps

This cut implements the compartment, ELF32 loader, RV32IM interpreter, both
personalities, and the exec/dos/utility and Linux syscall dispatchers.
Deliberately not yet included:

- `intuition.library` display calls (the family is reserved but returns
  `LEGACY_E_NOTIMPL`);
- native `Message`/`Port` payload bridging (port handles exist, but message
  bodies are not yet copied between guest and host);
- floating-point (RV32F/D) and compressed (RV32C) instructions — reported as
  illegal instructions so a guest can implement them in software;
- an AmigaOS-style vector table (`jsr -offset(a6)`) trampoline that forwards
  through `__legacy_vector` to the same service dispatch;
- real wall-clock bridge for `clock_gettime`/`clock_gettime64`/`gettimeofday`/
  `nanosleep`, file-backed `mmap`, and threads (`CLONE_VM`/`CLONE_THREAD`).

Tests run on the build host: `make test-legacy-compat`,
`make test-legacy-e2e`, `make test-linux-syscall-host`.
