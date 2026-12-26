#ifndef SPICEOS_LINUX_SYSCALL_H
#define SPICEOS_LINUX_SYSCALL_H

#include <stdint.h>
#include "exec/legacy_compat.h"
#include "dispatch.h"

/* RV32 Linux user-ABI syscall dispatch for a hybrid legacy compartment.
 *
 * A legacy ELF32 RISC-V image can be run under either the Amiga/AROS/MorphOS
 * personality or the Linux personality (LEGACY_PERSONALITY_*). The Linux
 * personality follows the standard RV32 Linux syscall convention:
 *
 *   a7 (x17) = syscall number (__NR_* from asm-generic/unistd.h)
 *   a0..a5   = arguments (guest 32-bit integers / guest pointers)
 *   a0       = result, or -errno on failure
 *
 * The dispatcher translates guest pointers through the same compartment
 * LegacyGuestMemory_t used by the Amiga dispatcher, so a Linux guest has the
 * same capability-bounded arena and no more authority than an Amiga guest.
 * The native host calls come from the same LegacyHostServices_t.
 *
 * Syscall numbers are the asm-generic RV32 (ILP32) table; RV32 uses the
 * 64-bit "3264" variants for lseek/fstat/fstatat/mmap/ftruncate.
 */

/* asm-generic/unistd.h syscall numbers (RV32/ILP32). */
#define LINUX_NR_GETCWD         17
#define LINUX_NR_DUP            23
#define LINUX_NR_DUP3           24
#define LINUX_NR_FCNTL64        25
#define LINUX_NR_IOCTL          29
#define LINUX_NR_MKDIRAT        34
#define LINUX_NR_UNLINKAT       35
#define LINUX_NR_RENAMEAT       38
#define LINUX_NR_FACCESSAT      48
#define LINUX_NR_CHDIR          49
#define LINUX_NR_PIPE2          59
#define LINUX_NR_RENAMEAT2      276
#define LINUX_NR_GETRANDOM      278
#define LINUX_NR_CLOCK_GETTIME64 403
#define LINUX_NR_FACCESSAT2     439
#define LINUX_NR_GETPPID        173
#define LINUX_NR_KILL           129
#define LINUX_NR_CLONE          220
#define LINUX_NR_EXECVE         221
#define LINUX_NR_WAITID         95
#define LINUX_NR_WAIT4          260

/* clone() flags: only fork-like clone (no CLONE_VM/threads) is accepted. */
#define LINUX_CLONE_VM          0x00000100u
#define LINUX_CLONE_THREAD      0x00010000u

/* waitid(2) idtype values and si_code values for a child exit. */
#define LINUX_P_ALL             0
#define LINUX_P_PID             1
#define LINUX_P_PGID            2
#define LINUX_CLD_EXITED        1
#define LINUX_CLD_KILLED        2

/* waitid/wait4 options. */
#define LINUX_WNOHANG           1
#define LINUX_WEXITED           4
#define LINUX_NR_LSEEK          62
#define LINUX_NR_READ           63
#define LINUX_NR_WRITE          64
#define LINUX_NR_WRITEV         66
#define LINUX_NR_READLINKAT     78
#define LINUX_NR_FSTATAT        79
#define LINUX_NR_FSTAT          80
#define LINUX_NR_EXIT           93
#define LINUX_NR_EXIT_GROUP     94
#define LINUX_NR_SET_TID_ADDR   96
#define LINUX_NR_FUTEX          98
#define LINUX_NR_SET_ROBUST     99
#define LINUX_NR_NANOSLEEP      101
#define LINUX_NR_CLOCK_GETTIME  113
#define LINUX_NR_SCHED_YIELD    124
#define LINUX_NR_RT_SIGACTION   134
#define LINUX_NR_RT_SIGPROCMASK 135
#define LINUX_NR_UNAME          160
#define LINUX_NR_GETTIMEOFDAY   169
#define LINUX_NR_GETPID         172
#define LINUX_NR_GETUID         174
#define LINUX_NR_GETEUID        175
#define LINUX_NR_GETTID         178
#define LINUX_NR_BRK            214
#define LINUX_NR_MUNMAP         215
#define LINUX_NR_MMAP           222
#define LINUX_NR_MPROTECT       226
#define LINUX_NR_OPENAT         56
#define LINUX_NR_CLOSE          57
#define LINUX_NR_GETDENTS64     61
#define LINUX_NR_STATX          291

/* Linux errno values (subset; negative values are placed in a0). */
#define LINUX_ENOENT            2
#define LINUX_EIO               5
#define LINUX_EBADF             9
#define LINUX_ENOMEM            12
#define LINUX_EFAULT            14
#define LINUX_EINVAL            22
#define LINUX_EMFILE            24
#define LINUX_ENOSYS            38
#define LINUX_ENOTDIR           20
#define LINUX_ENOTEMPTY         39
/* getdents64 d_type values. */
#define LINUX_DT_UNKNOWN        0
#define LINUX_DT_FIFO           1
#define LINUX_DT_CHR            2
#define LINUX_DT_DIR            4
#define LINUX_DT_REG            8
#define LINUX_DT_LNK            10
#define LINUX_EISDIR            21
#define LINUX_EEXIST            17
#define LINUX_ENOSPC            28
#define LINUX_EACCES            13
#define LINUX_ENOTTY            25
#define LINUX_ECHILD            10
#define LINUX_EAGAIN            11
#define LINUX_EPIPE             32
#define LINUX_ERANGE            34
#define LINUX_ENOTSUP           95

/* fcntl(2) commands (minimal POSIX/musl subset). */
#define LINUX_F_DUPFD           0
#define LINUX_F_GETFD           1
#define LINUX_F_SETFD           2
#define LINUX_F_GETFL           3
#define LINUX_F_SETFL           4
#define LINUX_F_DUPFD_CLOEXEC   1030

/* faccessat(2) mode bits. */
#define LINUX_F_OK              0
#define LINUX_X_OK              1
#define LINUX_W_OK              2
#define LINUX_R_OK              4

/* poll(2) event bits used by the pipe read side. */
#define LINUX_POLLIN            0x0001
#define LINUX_POLLOUT           0x0004

/* Linux open(2) flags (generic asm-generic values). */
#define LINUX_O_RDONLY          0
#define LINUX_O_WRONLY          1
#define LINUX_O_RDWR            2
#define LINUX_O_ACCMODE         3
#define LINUX_O_CREAT           0100
#define LINUX_O_EXCL            0200
#define LINUX_O_TRUNC           01000
#define LINUX_O_APPEND          02000
#define LINUX_O_NONBLOCK        04000
#define LINUX_O_DIRECTORY       0200000
#define LINUX_O_CLOEXEC         02000000

#define LINUX_AT_FDCWD          (-100)
#define LINUX_AT_REMOVEDIR      0x200
#define LINUX_SEEK_SET          0
#define LINUX_SEEK_CUR          1
#define LINUX_SEEK_END          2

/* mmap(2) protection and flag values (generic asm-generic table). */
#define LINUX_PROT_NONE         0
#define LINUX_PROT_READ         1
#define LINUX_PROT_WRITE        2
#define LINUX_PROT_EXEC         4
#define LINUX_MAP_SHARED        1
#define LINUX_MAP_PRIVATE       2
#define LINUX_MAP_FIXED         0x10
#define LINUX_MAP_ANONYMOUS     0x20
#define LINUX_MAP_NORESERVE     0x4000
#define LINUX_MAP_FAILED        (-1)

/* Dispatch one Linux syscall. Reads the guest registers (index = x0..x31),
 * writes the result to a0 (registers[10]) and returns 0. A return of -1 means
 * the syscall number is unknown; a0 is then -ENOSYS. */
int LinuxDispatchSyscall(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services);

#endif /* SPICEOS_LINUX_SYSCALL_H */
