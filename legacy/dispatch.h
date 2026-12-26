#ifndef SPICEOS_LEGACY_DISPATCH_H
#define SPICEOS_LEGACY_DISPATCH_H

#include <stddef.h>
#include <stdint.h>
#include "exec/legacy_compat.h"

/* Service-call dispatch for a running legacy guest under the Amiga/AROS
 * personality.
 *
 * The guest invokes a service by placing:
 *   t6 (x31) = library family   (LEGACY_LIB_*)
 *   a6 (x16) = function number  (LEGACY_<FAM>_*)
 *   a0..a5   = arguments        (guest 32-bit integers / guest pointers)
 * and executing `ecall`. The host dispatcher validates every guest pointer
 * through LegacyGuestMemory_t and returns one 32-bit result in a0.
 *
 * a7 is intentionally not part of this convention: it belongs to the Linux
 * personality (a7 = syscall number), and the personality is fixed at load
 * time, not by a register, so the two can never collide.
 *
 * The dispatcher is kept independent of CHERI so it can be exercised on the
 * host. In the kernel, `guest->map` resolves a 32-bit guest address against
 * the compartment capability with a bounds check, so a guest pointer can never
 * expand or forge any host authority.
 */

/* Access callbacks into guest memory. `write` is non-zero for stores.
 * Return a host pointer for [address, address+size) or NULL when the access is
 * outside the compartment (the dispatcher then fails the call). */
typedef struct LegacyGuestMemory {
	void *(*map)(void *owner, uint32_t address, uint32_t size, int write);
	void *owner;
} LegacyGuestMemory_t;

/* Host services the dispatcher calls on behalf of the guest. These are plain
 * function pointers so the kernel binds native exec/dos entry points and the
 * host tests bind recording stubs. Records use small integer handles; the
 * dispatcher never hands a host pointer back to the guest. */
typedef struct LegacyHostServices {

	/* exec.library-style memory and list/message services. */

	uint32_t (*alloc)          (void *owner, uint32_t bytes, uint32_t flags);
	int      (*free)           (void *owner, uint32_t handle, uint32_t bytes);
	int      (*open_library)   (void *owner, const char *name, uint32_t version);
	int      (*close_library)  (void *owner, uint32_t handle);
	int      (*put_msg)        (void *owner, uint32_t port, uint32_t message);
	uint32_t (*get_msg)        (void *owner, uint32_t port);
	int      (*reply_msg)      (void *owner, uint32_t message);
	uint32_t (*create_port)    (void *owner);
	int      (*delete_port)    (void *owner, uint32_t port);
	uint32_t (*wait_port)      (void *owner, uint32_t port);

	/* dos.library-style file services using host paths. */

	int      (*open_file)      (void *owner, const char *path, uint32_t mode);
	int64_t  (*read_file)      (void *owner, int handle, void *buffer, uint64_t length);
	int64_t  (*write_file)     (void *owner, int handle, const void *buffer, uint64_t length);
	int64_t  (*seek_file)      (void *owner, int handle, int64_t offset, int origin);
	int      (*close_file)     (void *owner, int handle);
	int      (*delete_file)    (void *owner, const char *path);
	int      (*create_dir)     (void *owner, const char *path);
	int      (*delete_dir)     (void *owner, const char *path);
	/* Directory enumeration (Linux getdents64). open_dir returns a handle
	 * (closed via close_file) or a negative error; read_dir fills `name` with
	 * the next entry name and returns 1, 0 at end, or a negative error. */
	int      (*open_dir)       (void *owner, const char *path);
	int      (*read_dir)       (void *owner, int handle, char *name, size_t capacity);
	/* stat_path fills the POSIX st_mode and size for `path`; returns 0 or a
	 * negative error. Used by Linux fstatat/stat so directories report S_IFDIR. */
	int      (*stat_path)      (void *owner, const char *path, uint32_t *mode, uint64_t *size);
	int      (*change_dir)     (void *owner, const char *path);
	int      (*get_current_dir)(void *owner, char *buffer, size_t capacity);
	int      (*check_access)   (void *owner, const char *path, uint8_t permissions);

	/* console output for guest programs that call the DOS console handle */

	int64_t  (*console_write)  (void *owner, const void *buffer, uint64_t length);

	/* guest heap (Linux brk): heap_end returns the current program break as a
	 * guest address; heap_set moves it to `address` within the arena and
	 * returns the resulting break (or the unchanged break on failure).
	 * Both may be NULL when the personality has no brk support. */

	uint32_t (*heap_end)       (void *owner);
	uint32_t (*heap_set)       (void *owner, uint32_t address);

	/* Linux mmap/munmap/mprotect, implemented the SpiceOS (SASOS) way: there
	 * is no page table to reprogram, so an anonymous mapping is a region of
	 * the guest arena backed by its own bounded capability. `mmap` returns the
	 * guest address of the region, or -errno on failure; `munmap` removes the
	 * region and its capability; `mprotect` narrows the region's permission
	 * (write -> read-only is the only supported case). All three may be NULL
	 * when the personality cannot map memory. */

	int64_t  (*mmap)           (void *owner, uint32_t address, uint32_t length, uint32_t protection, uint32_t flags);
	int      (*munmap)         (void *owner, uint32_t address, uint32_t length);
	int      (*mprotect)       (void *owner, uint32_t address, uint32_t length, uint32_t protection);

	/* Linux process services: pipe, fork, execve, wait4, getppid.
	 *
	 * A SpiceOS compartment is one process: one bounded arena capability. fork
	 * therefore clones the arena into a new compartment with its own capability
	 * (there is no shared writable region between parent and child); a pipe is
	 * a host-side buffer object referenced by handles, never shared memory.
	 *
	 *   pipe(owner, fds[2])   -> 0 or -errno; fds[0]=read end, fds[1]=write end
	 *   dup2(owner, old, new) -> new handle or -errno
	 *   fork(owner)           -> child pid in the parent, or -errno
	 *   wait4(owner, pid, &status, options) -> pid or -errno
	 *   execve(owner, path, argv, envp) -> only returns on failure (-errno)
	 *   getppid(owner)        -> parent pid
	 *
	 * All may be NULL when the personality has no process support; the
	 * dispatcher then returns -ENOSYS. */
	int64_t  (*pipe)           (void *owner, int fds[2]);
	int      (*dup2)           (void *owner, int old_handle, int new_handle);
	int      (*fork)           (void *owner);
	int      (*wait4)          (void *owner, int pid, int *status, int options);
	int      (*execve)         (void *owner, const char *path, char *const argv[], char *const envp[]);
	int      (*getppid)        (void *owner);

	/* Optional POSIX helpers used by the Linux personality. All may be NULL;
	 * get_pid falls back to 1 when absent. */
	int      (*rename_path)    (void *owner, const char *old_path, const char *new_path);
	int64_t  (*get_random)     (void *owner, void *buffer, uint64_t length);
	int      (*get_pid)        (void *owner);

	/* lifecycle */

	int      (*exit)           (void *owner, int code);
	void *owner;
} LegacyHostServices_t;

/* Dispatch one service call. Reads the guest registers from `registers`
 * (index = x0..x31), updates registers[10] (a0 = result) and returns 0 on
 * success. Returns a negative LEGACY_E_* value only for a malformed syscall;
 * service-level failures are returned in a0 so the guest sees a normal result.
 *
 * `guest` supplies the compartment's guest-memory map. `services` supplies the
 * native operations. `initialised` indicates whether the guest asked for
 * library opens yet; it is only used by the compat family. */

int LegacyDispatchSyscall(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services);

/* Shared guest-memory helpers used by both the Amiga and Linux dispatchers.
 * They copy through `guest->map` only, so every access is bounds-checked
 * against the compartment arena. Return 1 on success, 0 if any byte of the
 * range/string is outside the compartment or the string is unterminated. */

int LegacyGuestCopyString(const LegacyGuestMemory_t *guest, uint32_t address, char *destination, size_t capacity);
int LegacyGuestTransferIn(const LegacyGuestMemory_t *guest, uint32_t address, const void *buffer, uint64_t length);
int LegacyGuestTransferOut(const LegacyGuestMemory_t *guest, uint32_t address, void *buffer, uint64_t length);

#endif /* SPICEOS_LEGACY_DISPATCH_H */
