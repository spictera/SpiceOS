/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef SPICEOS_LEGACY_COMPAT_H
#define SPICEOS_LEGACY_COMPAT_H

#include <stdint.h>

/* Hybrid legacy RISC-V compartment ABI.
 *
 * SpiceOS executes its own programs as CHERI pure-capability images loaded by
 * program.library. Some software (AmigaOS / MorphOS / AROS style applications)
 * exists as ordinary 32-bit RISC-V ELF files that predate the capability ABI.
 * This header defines the contract between such a "legacy" image and the
 * SpiceOS host that runs it inside a hybrid compartment:
 *
 *  - The legacy image is a 32-bit RISC-V ELF that is executed by a small
 *    RV32IM interpreter (legacy/legacy_isa.c) inside a bounded CHERI capability
 *    arena. Legacy code keeps plain 32-bit integer registers and never sees a
 *    CHERI capability.
 *  - Service calls are issued with `ecall`. Each legacy image runs under a
 *    *personality* that fixes its syscall register convention (see
 *    LEGACY_PERSONALITY_* below). The Amiga/AROS/MorphOS personality places
 *    the library family in t6 and the function number in a6; the Linux
 *    personality uses the standard RV32 Linux convention (a7 = syscall
 *    number, a0..a5 = args, a0 = -errno on failure). The interpreter turns
 *    the `ecall` into a host dispatch, where every pointer argument is
 *    re-derived as a bounded capability over the guest arena. A guest may
 *    never widen a capability or forge one.
 *  - Every service call takes integer arguments and returns one integer value
 *    in a0. The Amiga personality follows the AmigaOS library-vector shape
 *    (a6=base/function, d0/result); Linux follows the RV32 Linux syscall ABI.
 *
 * The syscall table mirrors the classic AmigaOS/MorphOS/AROS library vectors
 * that are most likely to be used by legacy binaries: exec.library, dos.library
 * and a small intuition/utility subset. The numbering is deliberately stable and
 * shared by the guest stubs (see legacy_stub.h) and the host dispatcher.
 */

/* Any ABI change bumps this value; the compat query returns it to the guest. */
#define LEGACY_COMPAT_ABI_VERSION 2u

/* Personality selects the guest's syscall register convention. It is chosen
 * when the compartment is created (LegacyRunOptions_t.personality, or sniffed
 * from the image when 0) and never from a register, so the two conventions can
 * never collide. */

#define LEGACY_PERSONALITY_AUTO     0u
#define LEGACY_PERSONALITY_AMIGA    1u  /* AmigaOS / MorphOS / AROS: t6=family, a6=function */
#define LEGACY_PERSONALITY_LINUX    2u  /* RV32 Linux user ABI: a7=syscall, a0=-errno */

/* Memory model limits. Guest pointers are 32-bit offsets from the compartment
 * base. The region is one bounded, writable capability in the host; the guest
 * sees it as ordinary memory at address LEGACY_BASE. */

#define LEGACY_BASE_ADDRESS    UINT64_C(0x00080000)
#define LEGACY_IMAGE_LIMIT     (32u * 1024u * 1024u)
#define LEGACY_STACK_SIZE      (128u * 1024u)
#define LEGACY_STACK_TOP       UINT64_C(0x0B000000)

/* Guest address space split: the heap (brk / Amiga AllocVec) grows up to
 * LEGACY_HEAP_LIMIT; Linux mmap regions grow up from LEGACY_MMAP_BASE toward
 * the stack. Keeping them separate means a heap object and a mapping can never
 * overlap, so the per-region capability bounds are unambiguous. */

#define LEGACY_MMAP_BASE       (LEGACY_BASE_ADDRESS + UINT64_C(0x04000000))
#define LEGACY_HEAP_LIMIT      (LEGACY_MMAP_BASE - 1u)
#define LEGACY_MMAP_LIMIT      (LEGACY_STACK_TOP - LEGACY_STACK_SIZE)
#define LEGACY_PAGE_SIZE       4096u
/* Maximum number of guest arguments laid out on the initial stack. */
#define LEGACY_MAX_ARGS        16u

/* A legacy ELF file is identified by e_machine = EM_RISCV (243) and the
 * absence of the CHERI ABI flag (EF_RISCV_CHERIABI). This is the only format
 * accepted by legacy.library; SpiceOS-native programs use program.library.
 * The personality (Amiga vs Linux) is a separate choice: a Linux RV32 image
 * and an Amiga/AROS image share this ELF identity and differ only in the
 * syscall convention the compartment runs them with. */

#define LEGACY_ELF_MACHINE_RISCV 243u
#define LEGACY_ELF_FLAG_CHERIABI 0x00010000u

/* Amiga/AROS/MorphOS service-call register convention: t6 (x31) selects the
 * library family, a6 (x16) the function number, a0..a5 are arguments and a0
 * returns the result. The Linux persona uses the standard RV32 Linux syscall
 * convention instead (a7 = __NR_*, a0..a5 args, a0 = result / -errno). */
/* Service families, selected by the guest's t6 register. */

#define LEGACY_LIB_NONE        0u
#define LEGACY_LIB_EXEC        1u   /* exec.library style calls */
#define LEGACY_LIB_DOS         2u   /* dos.library style calls */
#define LEGACY_LIB_INTUITION   3u   /* intuition.library (stubs -> display) */
#define LEGACY_LIB_UTILITY     4u   /* utility.library (pure computation) */
#define LEGACY_LIB_LEGACY      5u   /* compat self-description and control */

/* exec.library function numbers. These are SpiceOS legacy-compartment
 * numbers; the comments give the classic AmigaOS vector offset they resemble
 * so a future vector table can map them. */

#define LEGACY_EXEC_ALLOCMEM        33u   /* AllocMem  (-198) */
#define LEGACY_EXEC_ALLOCABS        34u   /* AllocAbs  (-204) */
#define LEGACY_EXEC_FREEMEM         35u   /* FreeMem   (-210) */
#define LEGACY_EXEC_AVAILMEM        36u   /* AvailMem  (-216) */
#define LEGACY_EXEC_ALLOCVEC       114u   /* AllocVec  (-684) */
#define LEGACY_EXEC_FREEVEC        115u   /* FreeVec   (-690) */
#define LEGACY_EXEC_ADDTASK         47u   /* AddTask   (-282) */
#define LEGACY_EXEC_FINDTASK        49u   /* FindTask  (-294) */
#define LEGACY_EXEC_CREATEPORT     111u   /* CreateMsgPort (-666) */
#define LEGACY_EXEC_DELETEPORT     112u   /* DeleteMsgPort (-672) */
#define LEGACY_EXEC_PUTMSG          61u   /* PutMsg    (-366) */
#define LEGACY_EXEC_GETMSG          62u   /* GetMsg    (-372) */
#define LEGACY_EXEC_REPLYMSG        63u   /* ReplyMsg  (-378) */
#define LEGACY_EXEC_WAITPORT        64u   /* WaitPort  (-384) */
#define LEGACY_EXEC_OPENLIBRARY     68u   /* OpenLibrary (-408) */
#define LEGACY_EXEC_CLOSELIBRARY    69u   /* CloseLibrary (-414) */
#define LEGACY_EXEC_NEWLIST         95u   /* NewList   (-570) */
#define LEGACY_EXEC_ADDHEAD         40u   /* AddHead   (-240) */
#define LEGACY_EXEC_ADDTAIL         41u   /* AddTail   (-246) */
#define LEGACY_EXEC_REMOVE          42u   /* Remove    (-252) */
#define LEGACY_EXEC_REMHEAD         43u   /* RemHead   (-258) */
#define LEGACY_EXEC_REMTAIL         44u   /* RemTail   (-264) */
#define LEGACY_EXEC_ENQUEUE         45u   /* Enqueue   (-270) */
#define LEGACY_EXEC_INSERT          46u   /* Insert    (-276) */
#define LEGACY_EXEC_FORBID          7u    /* Forbid    (-42) - no-op in SASOS */
#define LEGACY_EXEC_PERMIT          8u    /* Permit    (-48) */

/* dos.library function numbers (SpiceOS legacy-compartment numbering). */
#define LEGACY_DOS_OPEN             13u   /* Open      (-78) */
#define LEGACY_DOS_CLOSE            14u   /* Close     (-84) */
#define LEGACY_DOS_READ             15u   /* Read      (-90) */
#define LEGACY_DOS_WRITE            16u   /* Write     (-96) */
#define LEGACY_DOS_LSEEK            18u   /* Seek      (-102)/-108 */
#define LEGACY_DOS_DELETEFILE       22u   /* DeleteFile (-132) */
#define LEGACY_DOS_RENAME           23u   /* Rename    (-138) */
#define LEGACY_DOS_CREATEDIR        25u   /* CreateDir (-150) */
#define LEGACY_DOS_CURRENTDIR       26u   /* CurrentDir (-156) */
#define LEGACY_DOS_LOCK             27u   /* Lock      (-162) */
#define LEGACY_DOS_UNLOCK           28u   /* Unlock    (-168) */
#define LEGACY_DOS_OUTPUT           29u   /* Output    (-174) */
#define LEGACY_DOS_INPUT            30u   /* Input     (-180) */
#define LEGACY_DOS_EXAMINE          31u   /* Examine   (-186) */
#define LEGACY_DOS_EXNEXT           32u   /* ExNext    (-192) */
#define LEGACY_DOS_INFO             33u   /* Info      (-198) */
#define LEGACY_DOS_CREATEPROC       34u   /* CreateProc(-204) */
#define LEGACY_DOS_EXIT             35u   /* Exit      (-210) */
#define LEGACY_DOS_LOADSEG          36u   /* LoadSeg   (-216) */
#define LEGACY_DOS_UNLOADSEG        37u   /* UnLoadSeg (-222) */
#define LEGACY_DOS_GETCURDIR        38u   /* GetCurrentDirName (-228) */
#define LEGACY_DOS_ISFILESYSTEM     39u   /* IsFileSystem (-234) */
#define LEGACY_DOS_SEEK             40u   /* Seek      (-240) */

/* intuition.library function numbers (display bridge). */
#define LEGACY_INTUI_OPENLIB        2u    /* OpenIntuition (-18) */
#define LEGACY_INTUI_CLOSELIB       3u    /* CloseIntuition (-24) */
#define LEGACY_INTUI_OPENWINDOW     4u    /* OpenWindow (-30) */
#define LEGACY_INTUI_CLOSEWINDOW    5u    /* CloseWindow (-36) */
#define LEGACY_INTUI_REFRESHWINDOW  6u    /* RefreshWindow (-42) */
#define LEGACY_INTUI_OPENWINDOWREQ  7u    /* OpenWindowTagList (-48) */

/* utility.library subset - pure functions, no side effects. */
#define LEGACY_UTIL_STRCMP          1u    /* Stricmp / Strnicmp style */
#define LEGACY_UTIL_STRNICMP        2u
#define LEGACY_UTIL_TOUPPER         3u
#define LEGACY_UTIL_TOLOWER         4u

/* compat library: identity and lifecycle. */
#define LEGACY_COMPAT_QUERY         1u    /* returns ABI version in v0 */
#define LEGACY_COMPAT_SETNAME       2u    /* copy display name into guest */
#define LEGACY_COMPAT_EXIT          3u    /* request clean shutdown */

/* Error codes returned in the guest's v0 register. Negative values follow
 * AmigaOS conventions: -1 is a general failure. */
#define LEGACY_E_OK                 0
#define LEGACY_E_FAIL              -1
#define LEGACY_E_NOMEM             -2
#define LEGACY_E_NOTFOUND          -3
#define LEGACY_E_IO                -4
#define LEGACY_E_INVALID           -5
#define LEGACY_E_NOTIMPL           -6
#define LEGACY_E_ACCES             -7
#define LEGACY_E_EXISTS            -8
#define LEGACY_E_NOSPACE           -9

#endif /* SPICEOS_LEGACY_COMPAT_H */
