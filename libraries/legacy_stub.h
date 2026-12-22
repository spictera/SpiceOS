#ifndef SPICEOS_LEGACY_STUB_H
#define SPICEOS_LEGACY_STUB_H

/* Guest-side syscall wrappers for legacy RISC-V (AmigaOS / MorphOS / AROS
 * style) programs running inside a SpiceOS hybrid compartment.
 *
 * Include this header from a 32-bit RISC-V program that has been linked
 * against the SpiceOS legacy startup and stub (see libraries/legacy_stub.S).
 * The wrappers are thin, freestanding inline functions: they place the family
 * in t6, the function number in a6 and the arguments in a0..a5, then execute
 * `ecall`. The hybrid compartment host reads those registers, performs the
 * call against the native SpiceOS libraries, and returns the result in a0.
 *
 * The numbering mirrors the classic AmigaOS library vectors so that existing
 * source - and, through the vector table in legacy_stub.S, existing binaries -
 * keep the same call shape. See exec/legacy_compat.h for the full table.
 *
 * These wrappers are for the Amiga/AROS/MorphOS personality. A Linux-personality
 * guest uses the standard RV32 Linux ABI instead (a7 = syscall number) and does
 * not include this header; see libraries/linux_syscall.h.
 */

#include <stddef.h>
#include <stdint.h>
#include "../exec/legacy_compat.h"

#ifndef SPICEOS_LEGACY_INLINE
#define SPICEOS_LEGACY_INLINE static inline __attribute__((always_inline))
#endif

/* Issue a service call. Not normally called directly. */
static inline long LegacySyscall(uint32_t family, uint32_t function, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5)
{
	register uint32_t r0 __asm__("a0") = a0;
	register uint32_t r1 __asm__("a1") = a1;
	register uint32_t r2 __asm__("a2") = a2;
	register uint32_t r3 __asm__("a3") = a3;
	register uint32_t r4 __asm__("a4") = a4;
	register uint32_t r5 __asm__("a5") = a5;
	register uint32_t r6 __asm__("a6") = function;
	register uint32_t t6 __asm__("t6") = family;
	__asm__ volatile("ecall"
		: "+r"(r0)
		: "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r6), "r"(t6)
		: "memory");
	return (long)r0;
}

/* --- exec.library-style wrappers ---------------------------------------- */

SPICEOS_LEGACY_INLINE void *LegacyAllocVec(uint32_t bytes, uint32_t flags)
{
	return (void *)(uintptr_t)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_ALLOCVEC, bytes, flags, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void LegacyFreeVec(void *pointer)
{
	(void)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_FREEVEC, (uint32_t)(uintptr_t)pointer, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void *LegacyAllocMem(uint32_t bytes, uint32_t flags)
{
	return (void *)(uintptr_t)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_ALLOCMEM, bytes, flags, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void LegacyFreeMem(void *pointer, uint32_t bytes)
{
	(void)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_FREEMEM, (uint32_t)(uintptr_t)pointer, bytes, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void *LegacyOpenLibrary(const char *name, uint32_t version)
{
	return (void *)(uintptr_t)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_OPENLIBRARY, (uint32_t)(uintptr_t)name, version, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void LegacyCloseLibrary(void *library)
{
	(void)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_CLOSELIBRARY, (uint32_t)(uintptr_t)library, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void *LegacyCreateMsgPort(void)
{
	return (void *)(uintptr_t)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_CREATEPORT, 0, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void LegacyDeleteMsgPort(void *port)
{
	(void)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_DELETEPORT, (uint32_t)(uintptr_t)port, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyPutMsg(void *port, void *message)
{
	return LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_PUTMSG, (uint32_t)(uintptr_t)port, (uint32_t)(uintptr_t)message, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void *LegacyGetMsg(void *port)
{
	return (void *)(uintptr_t)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_GETMSG, (uint32_t)(uintptr_t)port, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyReplyMsg(void *message)
{
	return LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_REPLYMSG, (uint32_t)(uintptr_t)message, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void *LegacyWaitPort(void *port)
{
	return (void *)(uintptr_t)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_WAITPORT, (uint32_t)(uintptr_t)port, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void LegacyForbid(void)
{
	(void)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_FORBID, 0, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void LegacyPermit(void)
{
	(void)LegacySyscall(LEGACY_LIB_EXEC, LEGACY_EXEC_PERMIT, 0, 0, 0, 0, 0, 0);
}

/* --- dos.library-style wrappers ----------------------------------------- */

#define LEGACY_FILE_MODE_READ   0u
#define LEGACY_FILE_MODE_WRITE  1u
#define LEGACY_FILE_MODE_CREATE 2u
#define LEGACY_FILE_MODE_APPEND 3u

SPICEOS_LEGACY_INLINE long LegacyOpen(const char *path, uint32_t mode)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_OPEN, (uint32_t)(uintptr_t)path, mode, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyClose(long handle)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_CLOSE, (uint32_t)handle, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyRead(long handle, void *buffer, uint32_t length)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_READ, (uint32_t)handle, (uint32_t)(uintptr_t)buffer, length, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyWrite(long handle, const void *buffer, uint32_t length)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_WRITE, (uint32_t)handle, (uint32_t)(uintptr_t)buffer, length, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacySeek(long handle, int32_t offset, uint32_t origin)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_SEEK, (uint32_t)handle, (uint32_t)offset, origin, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyDeleteFile(const char *path)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_DELETEFILE, (uint32_t)(uintptr_t)path, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyCreateDir(const char *path)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_CREATEDIR, (uint32_t)(uintptr_t)path, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE long LegacyCurrentDir(const char *path)
{
	return LegacySyscall(LEGACY_LIB_DOS, LEGACY_DOS_CURRENTDIR, (uint32_t)(uintptr_t)path, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE void LegacyExit(long code)
{
	(void)LegacySyscall(LEGACY_LIB_LEGACY, LEGACY_COMPAT_EXIT, (uint32_t)code, 0, 0, 0, 0, 0);
}

/* --- utility.library-style wrappers -------------------------------------- */

SPICEOS_LEGACY_INLINE int LegacyToUpper(int c)
{
	return (int)LegacySyscall(LEGACY_LIB_UTILITY, LEGACY_UTIL_TOUPPER, (uint32_t)c, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE int LegacyToLower(int c)
{
	return (int)LegacySyscall(LEGACY_LIB_UTILITY, LEGACY_UTIL_TOLOWER, (uint32_t)c, 0, 0, 0, 0, 0);
}
SPICEOS_LEGACY_INLINE int LegacyStricmp(const char *left, const char *right)
{
	return (int)LegacySyscall(LEGACY_LIB_UTILITY, LEGACY_UTIL_STRCMP, (uint32_t)(uintptr_t)left, (uint32_t)(uintptr_t)right, 0, 0, 0, 0);
}

/* --- compat self-description --------------------------------------------- */

SPICEOS_LEGACY_INLINE uint32_t LegacyAbiVersion(void)
{
	return (uint32_t)LegacySyscall(LEGACY_LIB_LEGACY, LEGACY_COMPAT_QUERY, 0, 0, 0, 0, 0, 0);
}

#endif /* SPICEOS_LEGACY_STUB_H */
