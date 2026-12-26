#include "linux_syscall.h"
#include <string.h>

/* RV32 Linux user-ABI syscall dispatch (see linux_syscall.h).
 *
 * All guest pointers go through the compartment LegacyGuestMemory_t, so a
 * Linux guest gets the same bounded arena as an Amiga guest. The native host
 * side reuses LegacyHostServices_t; the dispatcher only adds the Linux
 * conventions: a7 selects the syscall, a0 returns the value or -errno. */

#define LINUX_PATH_LIMIT 256u
#define LINUX_TRANSFER_CHUNK 2048u
#define LINUX_IOV_MAX 32u

typedef struct LinuxIoVec {
	uint32_t address;
	uint32_t length;
} LinuxIoVec_t;

/* The shape of `struct iovec` in the 32-bit Linux ABI: two 32-bit words. */
_Static_assert(sizeof(LinuxIoVec_t) == 8, "RV32 iovec layout");

static void SetLinuxResult(uint32_t registers[32], int64_t value)
{
	registers[10] = (uint32_t)value; /* a0 */
}

static void SetLinuxErrno(uint32_t registers[32], int errno_value)
{
	registers[10] = (uint32_t)(-(int64_t)errno_value);
}

static uint32_t LinuxArg(uint32_t registers[32], unsigned index)
{
	return index < 32 ? registers[index] : 0;
}

/* Map host-side failure (negative DOS-style result) onto a Linux errno. */
static int LinuxErrnoFromHost(int64_t result)
{
	int code = (int)-result;
	switch (code)
	{
		case 1: /* EINVAL */ return LINUX_EINVAL;
		case 2: /* ENOENT */ return LINUX_ENOENT;
		case 3: /* ENOSPC */ return LINUX_ENOSPC;
		case 4: /* EIO */ return LINUX_EIO;
		case 5: /* EEXIST */ return LINUX_EEXIST;
		case 7: /* ENOTDIR */ return LINUX_ENOTDIR;
		case 8: /* EISDIR */ return LINUX_EISDIR;
		case 10: /* EACCES */ return LINUX_EACCES;
		case 11: /* ECONSENT */ return LINUX_EACCES;
		default: return LINUX_EIO;
	}
}

static int LinuxOpenFromFlags(uint32_t flags)
{
	/* LEGACY_HOST_MODES in legacy_dispatch.h: 0 read, 1 write, 2 create/trunc,
	 * 3 append. Derive the equivalent from the Linux open(2) flag bits. */
	uint32_t access = flags & LINUX_O_ACCMODE;
	if (access == LINUX_O_RDONLY)
		return 0;
	if (access == LINUX_O_WRONLY)
	{
		if (flags & LINUX_O_APPEND) return 3;
		if (flags & (LINUX_O_CREAT | LINUX_O_TRUNC)) return 2;
		return 1;
	}
	/* O_RDWR: treat as read-write; the host maps 2 to create/trunc, so use 1
	 * for an existing file. */
	if (flags & LINUX_O_APPEND) return 3;
	if (flags & (LINUX_O_CREAT | LINUX_O_TRUNC)) return 2;
	return 1;
}

static void DispatchLinuxFile(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services, uint32_t number)
{
	uint32_t a0 = LinuxArg(registers, 10);
	uint32_t a1 = LinuxArg(registers, 11);
	uint32_t a2 = LinuxArg(registers, 12);
	char path[LINUX_PATH_LIMIT];

	switch (number)
	{
		case LINUX_NR_GETCWD:
		{
			if (!services->get_current_dir)
			{
				SetLinuxErrno(registers, LINUX_ENOSYS);
				break;
			}
			uint32_t size = a1;
			if (size == 0)
			{
				SetLinuxErrno(registers, LINUX_EINVAL);
				break;
			}
			char cwd[LINUX_PATH_LIMIT];
			size_t cap = size < sizeof(cwd) ? size : sizeof(cwd);
			int result = services->get_current_dir(services->owner, cwd, cap);
			if (result < 0)
			{
				SetLinuxErrno(registers, result == -1 ? LINUX_ERANGE : LinuxErrnoFromHost(result));
				break;
			}
			size_t length = 0;
			while (length < cap && cwd[length]) length++;
			if (length + 1 > cap)
			{
				SetLinuxErrno(registers, LINUX_ERANGE);
				break;
			}
			if (!LegacyGuestTransferIn(guest, a0, cwd, length + 1))
			{
				SetLinuxErrno(registers, LINUX_EFAULT);
				break;
			}
			SetLinuxResult(registers, (int64_t)(length + 1));
			break;
		}
		case LINUX_NR_CHDIR:
		{
			if (!services->change_dir)
			{
				SetLinuxErrno(registers, LINUX_ENOSYS);
				break;
			}
			if (!LegacyGuestCopyString(guest, a0, path, sizeof(path)))
			{
				SetLinuxErrno(registers, LINUX_EFAULT);
				break;
			}
			int result = services->change_dir(services->owner, path);
			if (result < 0) SetLinuxErrno(registers, LinuxErrnoFromHost(result));
			else SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_FACCESSAT:
		case LINUX_NR_FACCESSAT2:
		{
			if ((int32_t)a0 != LINUX_AT_FDCWD)
			{
				SetLinuxErrno(registers, LINUX_EINVAL);
				break;
			}
			if (!LegacyGuestCopyString(guest, a1, path, sizeof(path)))
			{
				SetLinuxErrno(registers, LINUX_EFAULT);
				break;
			}
			if (a2 & ~(uint32_t)(LINUX_R_OK | LINUX_W_OK | LINUX_X_OK))
			{
				SetLinuxErrno(registers, LINUX_EINVAL);
				break;
			}
			if (a2 == LINUX_F_OK)
			{
				if (services->stat_path)
				{
					uint32_t mode = 0; uint64_t size = 0;
					int result = services->stat_path(services->owner, path, &mode, &size);
					if (result < 0) SetLinuxErrno(registers, LinuxErrnoFromHost(result));
					else SetLinuxResult(registers, 0);
					break;
				}
				if (!services->check_access) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
			}
			if (!services->check_access)
			{
				SetLinuxErrno(registers, LINUX_ENOSYS);
				break;
			}
			/* Map Linux R_OK/W_OK/X_OK to SPICE_FS_PERM_READ/UPDATE/EXECUTE. */
			uint8_t permissions = 0;
			if (a2 & LINUX_R_OK) permissions |= 0x01u;
			if (a2 & LINUX_W_OK) permissions |= 0x04u;
			if (a2 & LINUX_X_OK) permissions |= 0x10u;
			int result = services->check_access(services->owner, path, permissions);
			if (result < 0) SetLinuxErrno(registers, LinuxErrnoFromHost(result));
			else SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_RENAMEAT:
		case LINUX_NR_RENAMEAT2:
		{
			if (!services->rename_path)
			{
				SetLinuxErrno(registers, LINUX_ENOSYS);
				break;
			}
			uint32_t newdirfd = a2;
			uint32_t newpath_addr = LinuxArg(registers, 13);
			uint32_t flags = number == LINUX_NR_RENAMEAT2 ? LinuxArg(registers, 14) : 0;
			if ((int32_t)a0 != LINUX_AT_FDCWD || (int32_t)newdirfd != LINUX_AT_FDCWD || flags != 0)
			{
				SetLinuxErrno(registers, LINUX_EINVAL);
				break;
			}
			char new_path[LINUX_PATH_LIMIT];
			if (!LegacyGuestCopyString(guest, a1, path, sizeof(path)) ||
				!LegacyGuestCopyString(guest, newpath_addr, new_path, sizeof(new_path)))
			{
				SetLinuxErrno(registers, LINUX_EFAULT);
				break;
			}
			int result = services->rename_path(services->owner, path, new_path);
			if (result < 0) SetLinuxErrno(registers, LinuxErrnoFromHost(result));
			else SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_READLINKAT:
		{
			if ((int32_t)a0 != LINUX_AT_FDCWD)
			{
				SetLinuxErrno(registers, LINUX_EINVAL);
				break;
			}
			if (!LegacyGuestCopyString(guest, a1, path, sizeof(path)))
			{
				SetLinuxErrno(registers, LINUX_EFAULT);
				break;
			}
			/* SpiceFS has no symbolic links yet: report ENOENT when absent and
			 * EINVAL when the path exists but is not a symlink. */
			if (services->stat_path)
			{
				uint32_t mode = 0; uint64_t size = 0;
				int result = services->stat_path(services->owner, path, &mode, &size);
				if (result < 0)
				{
					SetLinuxErrno(registers, LinuxErrnoFromHost(result));
					break;
				}
			}
			SetLinuxErrno(registers, LINUX_EINVAL);
			break;
		}
		case LINUX_NR_FCNTL64:
		{
			switch (a1)
			{
				case LINUX_F_GETFD:
				case LINUX_F_SETFD:
				case LINUX_F_GETFL:
				case LINUX_F_SETFL:
					SetLinuxResult(registers, 0);
					break;
				case LINUX_F_DUPFD:
				case LINUX_F_DUPFD_CLOEXEC:
					if (!services->dup2) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
					{
						int result = services->dup2(services->owner, (int)a0, -1);
						if (result < 0) SetLinuxErrno(registers, -result);
						else SetLinuxResult(registers, result);
					}
					break;
				default:
					SetLinuxErrno(registers, LINUX_EINVAL);
					break;
			}
			break;
		}
		case LINUX_NR_OPENAT:
		{
			if (!services->open_file) 
			{ 	
				SetLinuxErrno(registers, LINUX_ENOSYS); 
				break; 
			}
			int32_t dirfd = (int32_t)a0;
			/* Only AT_FDCWD is supported; other dirfds would need dir-relative
			 * resolution the host services do not expose yet. */
			if (dirfd != LINUX_AT_FDCWD) 
			{ 
				SetLinuxErrno(registers, LINUX_EINVAL); 
				break; 
			}
			if (!LegacyGuestCopyString(guest, a1, path, sizeof(path)))
			{ 
				SetLinuxErrno(registers, LINUX_EFAULT); 
				break; 
			}
			/* opendir() opens with O_DIRECTORY; route that to the directory
			 * callback so getdents64() can enumerate it. */
			if ((a2 & LINUX_O_DIRECTORY) && services->open_dir)
			{
				int handle = services->open_dir(services->owner, path);
				if (handle < 0)
					SetLinuxErrno(registers, LinuxErrnoFromHost(handle));
				else
					SetLinuxResult(registers, handle);
				break; 
			}
			int handle = services->open_file(services->owner, path, (uint32_t)LinuxOpenFromFlags(a2));
			if (handle < 0) 
			{ 
				SetLinuxErrno(registers, LinuxErrnoFromHost(handle)); 
				break; 
			}
			SetLinuxResult(registers, handle);
			break;
		}
		case LINUX_NR_CLOSE:
			if (!services->close_file) 
			{ 
				SetLinuxErrno(registers, LINUX_ENOSYS); 
				break; 
			}
			{
			int result = services->close_file(services->owner, (int)a0);
			if (result < 0)
				SetLinuxErrno(registers, LINUX_EBADF);
			else
				SetLinuxResult(registers, 0);
			break;
			}
		case LINUX_NR_READ:
		case LINUX_NR_WRITE:
		{
			int handle = (int)a0;
			uint32_t buffer = a1;
			uint32_t length = a2;
			if (length > 0x100000u) length = 0x100000u;
			uint8_t temporary[LINUX_TRANSFER_CHUNK];
			uint64_t total = 0;
			while (total < length)
			{
				uint32_t chunk = length - (uint32_t)total;
				if (chunk > sizeof(temporary)) chunk = sizeof(temporary);
				if (number == LINUX_NR_WRITE)
				{
					if (!services->write_file) 
					{ 
						SetLinuxErrno(registers, LINUX_ENOSYS); 
						return; 
					}
					if (!LegacyGuestTransferOut(guest, buffer + (uint32_t)total, temporary, chunk))
					{ 
						SetLinuxErrno(registers, LINUX_EFAULT); 
						return; 
					}
					int64_t n = services->write_file(services->owner, handle, temporary, chunk);
					if (n < 0) 
					{ 
						SetLinuxErrno(registers, total ? LINUX_EIO : LinuxErrnoFromHost(n)); 
						return; 
					}
					total += (uint64_t)n;
					if ((uint64_t)n < chunk) break;
				}
				else
				{
					if (!services->read_file) 
					{ 
						SetLinuxErrno(registers, LINUX_ENOSYS); 
						return; 
					}
					int64_t n = services->read_file(services->owner, handle, temporary, chunk);
					if (n < 0) 
					{ 
						SetLinuxErrno(registers, total ? LINUX_EIO : LinuxErrnoFromHost(n)); 
						return; 
					}
					if (!LegacyGuestTransferIn(guest, buffer + (uint32_t)total, temporary, (uint64_t)n))
					{ 
						SetLinuxErrno(registers, LINUX_EFAULT); 
						return; 
					}
					total += (uint64_t)n;
					if ((uint64_t)n < chunk) break;
				}
			}
			SetLinuxResult(registers, (int64_t)total);
			break;
		}
		case LINUX_NR_WRITEV:
		{
			/* writev(fd, iov, iovcnt): each iovec is {guest_addr, length}. */
			uint32_t fdslot = a0;
			uint32_t iov_address = a1;
			uint32_t count = a2;
			if (count > LINUX_IOV_MAX) 
			{ 
				SetLinuxErrno(registers, LINUX_EINVAL); 
				break; 
			}
			if (!services->write_file) 
			{ 
				SetLinuxErrno(registers, LINUX_ENOSYS); 
				break; 
			}
			uint64_t total = 0;
			int failed = 0;
			for (uint32_t i = 0; i < count && !failed; i++)
			{
				LinuxIoVec_t iov;
				if (!LegacyGuestTransferOut(guest, iov_address + i * sizeof(iov), &iov, sizeof(iov)))
				{ 
					SetLinuxErrno(registers, LINUX_EFAULT); 
					failed = 1; 
					break; 
				}
				uint32_t sent = 0;
				uint8_t temporary[LINUX_TRANSFER_CHUNK];
				while (sent < iov.length)
				{
					uint32_t chunk = iov.length - sent;
					if (chunk > sizeof(temporary)) chunk = sizeof(temporary);
					if (!LegacyGuestTransferOut(guest, iov.address + sent, temporary, chunk))
					{ 
						SetLinuxErrno(registers, LINUX_EFAULT); 
						failed = 1; 
						break; 
					}
					int64_t n = services->write_file(services->owner, (int)fdslot, temporary, chunk);
					if (n < 0) 
					{ 
						SetLinuxErrno(registers, total ? LINUX_EIO : LinuxErrnoFromHost(n)); 
						failed = 1; 
						break; 
					}
					sent += (uint32_t)n;
					total += (uint64_t)n;
					if ((uint32_t)n < chunk) 
					{ 
						failed = 1; 
						break; 
					}
				}
			}
			if (!failed) SetLinuxResult(registers, (int64_t)total);
			break;
		}
		case LINUX_NR_LSEEK:
			if (!services->seek_file) 
			{ 
				SetLinuxErrno(registers, LINUX_ENOSYS); 
				break; 
			}
			{
			int origin = (int)a2;
			if (origin != LINUX_SEEK_SET && origin != LINUX_SEEK_CUR && origin != LINUX_SEEK_END)
			{ 
				SetLinuxErrno(registers, LINUX_EINVAL); 
				break; 
			}
			int64_t result = services->seek_file(services->owner, (int)a0, (int64_t)(int32_t)a1, origin);
			if (result < 0) SetLinuxErrno(registers, LinuxErrnoFromHost(result));
			else SetLinuxResult(registers, result);
			break;
			}
		case LINUX_NR_UNLINKAT:
		{
			int removing_dir = (a2 & LINUX_AT_REMOVEDIR) != 0;
			if (removing_dir ? !services->delete_dir : !services->delete_file)
			{
				SetLinuxErrno(registers, LINUX_ENOSYS);
				break;
			}
			if ((int32_t)a0 != LINUX_AT_FDCWD)
			{
				SetLinuxErrno(registers, LINUX_EINVAL);
				break;
			}
			if (!LegacyGuestCopyString(guest, a1, path, sizeof(path)))
			{
				SetLinuxErrno(registers, LINUX_EFAULT);
				break;
			}
			int result = removing_dir ? services->delete_dir(services->owner, path)
				: services->delete_file(services->owner, path);
			if (result < 0) SetLinuxErrno(registers, LinuxErrnoFromHost(result));
			else SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_MKDIRAT:
		{
			if (!services->create_dir) 
			{ 
				SetLinuxErrno(registers, LINUX_ENOSYS); 
				break; 
			}
			if ((int32_t)a0 != LINUX_AT_FDCWD) 
			{ 
				SetLinuxErrno(registers, LINUX_EINVAL); 
				break; 
			}
			if (!LegacyGuestCopyString(guest, a1, path, sizeof(path)))
			{ 
				SetLinuxErrno(registers, LINUX_EFAULT); 
				break; 
			}
			int result = services->create_dir(services->owner, path);
			if (result < 0) SetLinuxErrno(registers, LinuxErrnoFromHost(result));
			else SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_GETDENTS64:
		{
			/* getdents64(fd, buffer, count): enumerate a directory handle opened
			 * with openat() and fill Linux dirent64 records. */
			int handle = (int)a0;
			uint32_t buffer = a1;
			uint32_t count = a2;
			if (!services->read_dir || !services->open_dir)
			{
				SetLinuxErrno(registers, LINUX_ENOSYS);
				break;
			}
			/* The dispatcher does not know whether `handle` is a directory or a
			 * file; the host read_dir returns <0 -> ENOTDIR for a non-directory.
			 * Size the record buffer for the maximum LINUX_PATH_LIMIT name plus
			 * header (19 bytes), NUL, and 8-byte alignment. */
			uint8_t record[288];
			uint32_t written = 0;
			uint64_t entry_index = 1;
			int error = 0;
			for (;;)
			{
				if (written + 32 > count) break;
				char name[LINUX_PATH_LIMIT];
				int has_entry = services->read_dir(services->owner, handle, name, sizeof(name));
				if (has_entry < 0) { if (written == 0) error = LinuxErrnoFromHost(has_entry); break; }
				if (has_entry == 0) break;
				uint32_t name_length = 0;
				while (name[name_length] && name_length + 1 < sizeof(name)) name_length++;
				/* struct linux_dirent64: u64 d_ino; s64 d_off; u16 d_reclen;
				 * u8 d_type; char d_name[]; (NUL-terminated, 8-byte aligned). */
				uint32_t record_length = (19u + name_length + 1u + 7u) & ~7u;
				if (record_length > sizeof(record) || written + record_length > count)
				{
					if (written == 0) error = LINUX_EINVAL;
					break;
				}
				memset(record, 0, record_length);
				record[0] = (uint8_t)entry_index;
				record[1] = (uint8_t)(entry_index >> 8);
				record[8] = (uint8_t)entry_index;
				record[9] = (uint8_t)(entry_index >> 8);
				record[16] = (uint8_t)(record_length);
				record[17] = (uint8_t)(record_length >> 8);
				record[18] = LINUX_DT_UNKNOWN;
				memcpy(record + 19, name, name_length);
				entry_index++;
				if (!LegacyGuestTransferIn(guest, buffer + written, record, record_length))
				{ error = LINUX_EFAULT; break; }
				written += record_length;
			}
			if (error) SetLinuxErrno(registers, error);
			else SetLinuxResult(registers, (int64_t)written);
			break;
		}
		case LINUX_NR_STATX:
		{
			/* statx(dirfd, path, flags, mask, struct statx *): fill the fields
			 * libc inspects (stx_mode at 0x1c, stx_size at 0x28). */
			if (!services->stat_path) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
			if ((int32_t)a0 != LINUX_AT_FDCWD) { SetLinuxErrno(registers, LINUX_EINVAL); break; }
			if (!LegacyGuestCopyString(guest, a1, path, sizeof(path)))
			{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
			uint32_t mode = 0; uint64_t size = 0;
			int result = services->stat_path(services->owner, path, &mode, &size);
			if (result < 0) { SetLinuxErrno(registers, LinuxErrnoFromHost(result)); break; }
			uint8_t stx[256];
			memset(stx, 0, sizeof(stx));
			stx[0] = 0xFF; stx[1] = 0x07; /* stx_mask: TYPE|MODE|SIZE */
			stx[0x1c] = (uint8_t)mode; stx[0x1d] = (uint8_t)(mode >> 8); /* stx_mode */
			stx[0x28] = (uint8_t)size; stx[0x29] = (uint8_t)(size >> 8);
			stx[0x2a] = (uint8_t)(size >> 16); stx[0x2b] = (uint8_t)(size >> 24);
			uint32_t address = LinuxArg(registers, 14); /* a4 = &statx */
			if (!LegacyGuestTransferIn(guest, address, stx, sizeof(stx)))
			{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
			SetLinuxResult(registers, 0);
			break;
		}
		default:
			SetLinuxErrno(registers, LINUX_ENOSYS);
			break;
	}
}

static void DispatchLinuxMemory(uint32_t registers[32],
	const LegacyHostServices_t *services, uint32_t number)
{
	switch (number)
	{
	case LINUX_NR_BRK:
	{
		/* brk(addr): 0 queries the break; otherwise move it. Linux returns the
		 * resulting break, which is != addr on failure so callers detect it. */
		uint32_t requested = LinuxArg(registers, 10);
		if (!services->heap_set || !services->heap_end)
		{
			SetLinuxResult(registers, 0);
			break;
		}
		if (requested == 0)
		{
			SetLinuxResult(registers, services->heap_end(services->owner));
			break;
		}
		SetLinuxResult(registers, services->heap_set(services->owner, requested));
		break;
	}
	case LINUX_NR_MMAP:
	{
		/* mmap(addr, length, prot, flags, fd, offset). Only anonymous mappings
		 * are supported; a file-backed mapping needs a page cache the guest
		 * capability model does not have. */
		uint32_t address = LinuxArg(registers, 10);
		uint32_t length = LinuxArg(registers, 11);
		uint32_t protection = LinuxArg(registers, 12);
		uint32_t flags = LinuxArg(registers, 13);
		uint32_t fd = LinuxArg(registers, 14);
		uint32_t offset = LinuxArg(registers, 15);
		if (!services->mmap) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
		if (length == 0 || (length & 0xFFFu) != 0)
		{ 
			SetLinuxErrno(registers, LINUX_EINVAL); 
			break; 
		}
		if (!(flags & LINUX_MAP_ANONYMOUS) || fd != (uint32_t)-1 || offset != 0)
		{ 
			SetLinuxErrno(registers, LINUX_ENOSYS); 
			break; 
		}
		/* A fixed address is only honoured if the platform allows it; the
		 * anonymous allocator otherwise chooses the address. */
		int64_t result = services->mmap(services->owner, address, length, protection, flags);
		/* result is the guest address, or -errno on failure. */
		SetLinuxResult(registers, result);
		break;
	}
	case LINUX_NR_MUNMAP:
	{
		if (!services->munmap) 
		{ 
			SetLinuxErrno(registers, LINUX_ENOSYS); 
			break; 
		}
		int result = services->munmap(services->owner, LinuxArg(registers, 10), LinuxArg(registers, 11));
		if (result < 0) SetLinuxErrno(registers, -result);
		else SetLinuxResult(registers, 0);
		break;
	}
	case LINUX_NR_MPROTECT:
	{
		if (!services->mprotect) 
		{ 
			SetLinuxErrno(registers, LINUX_ENOSYS); 
			break; 
		}
		int result = services->mprotect(services->owner, LinuxArg(registers, 10), LinuxArg(registers, 11), LinuxArg(registers, 12));
		if (result < 0) SetLinuxErrno(registers, -result);
		else SetLinuxResult(registers, 0);
		break;
	}
	default:
		SetLinuxErrno(registers, LINUX_ENOSYS);
		break;
	}
}

static void DispatchLinuxProcess(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services, uint32_t number)
{
	uint32_t a0 = LinuxArg(registers, 10);
	uint32_t a1 = LinuxArg(registers, 11);
	uint32_t a2 = LinuxArg(registers, 12);
	char path[LINUX_PATH_LIMIT];
	switch (number)
	{
		case LINUX_NR_EXIT:
		case LINUX_NR_EXIT_GROUP:
			if (services->exit)
				services->exit(services->owner, (int)a0);
			SetLinuxResult(registers, 0);
			break;
		case LINUX_NR_GETPID:
		case LINUX_NR_GETTID:
			SetLinuxResult(registers, services->get_pid ? services->get_pid(services->owner) : 1);
			break;
		case LINUX_NR_GETRANDOM:
		{
			if (!services->get_random)
			{
				SetLinuxErrno(registers, LINUX_ENOSYS);
				break;
			}
			uint32_t length = a1;
			if (length > 4096u) length = 4096u;
			uint8_t temporary[256];
			uint32_t produced = 0;
			while (produced < length)
			{
				uint32_t chunk = length - produced;
				if (chunk > sizeof(temporary)) chunk = sizeof(temporary);
				int64_t n = services->get_random(services->owner, temporary, chunk);
				if (n <= 0)
				{
					if (produced == 0)
					{
						SetLinuxErrno(registers, LINUX_EIO);
						return;
					}
					break;
				}
				if (!LegacyGuestTransferIn(guest, a0 + produced, temporary, (uint64_t)n))
				{
					SetLinuxErrno(registers, LINUX_EFAULT);
					return;
				}
				produced += (uint32_t)n;
			}
			SetLinuxResult(registers, produced);
			break;
		}
		case LINUX_NR_GETUID:
		case LINUX_NR_GETEUID:
			SetLinuxResult(registers, 1000);
			break;
		case LINUX_NR_SET_TID_ADDR:
			/* Linux returns the caller's thread id, which musl stores as
			 * pthread_self()->tid; returning 0 confuses its exit() guard. */
			SetLinuxResult(registers, 1);
			break;
		case LINUX_NR_SET_ROBUST:
			SetLinuxResult(registers, 0);
			break;
		case LINUX_NR_SCHED_YIELD:
			SetLinuxResult(registers, 0);
			break;
		case LINUX_NR_RT_SIGACTION:
		case LINUX_NR_RT_SIGPROCMASK:
			SetLinuxResult(registers, 0);
			break;
		case LINUX_NR_UNAME:
		{
			/* struct utsname: 6 fields of 65 bytes. */
			static const char sysname[] = "Linux";
			static const char nodename[] = "spiceos";
			static const char release[] = "6.1.0";
			static const char version[] = "SpiceOS hybrid";
			static const char machine[] = "riscv32";
			char buffer[6 * 65];
			memset(buffer, 0, sizeof(buffer));
			memcpy(buffer + 0 * 65, sysname, sizeof(sysname) - 1);
			memcpy(buffer + 1 * 65, nodename, sizeof(nodename) - 1);
			memcpy(buffer + 2 * 65, release, sizeof(release) - 1);
			memcpy(buffer + 3 * 65, version, sizeof(version) - 1);
			memcpy(buffer + 4 * 65, machine, sizeof(machine) - 1);
			if (!LegacyGuestTransferIn(guest, a0, buffer, sizeof(buffer)))
			{ 
				SetLinuxErrno(registers, LINUX_EFAULT); 
				break; 
			}
			SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_CLOCK_GETTIME:
		case LINUX_NR_CLOCK_GETTIME64:
		case LINUX_NR_GETTIMEOFDAY:
		case LINUX_NR_NANOSLEEP:
			/* No wall-clock bridge yet; report zeroed time so libc startup does
			 * not fail, and treat sleep as a yield. */
		{
			uint8_t zeros[16];
			memset(zeros, 0, sizeof(zeros));
			uint32_t address = a1;
			uint32_t size = number == LINUX_NR_CLOCK_GETTIME64 ? 16u : 8u;
			if (number == LINUX_NR_NANOSLEEP)
			{
				SetLinuxResult(registers, 0);
				break;
			}
			if (address && !LegacyGuestTransferIn(guest, address, zeros, size))
			{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
			SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_IOCTL:
			/* No tty ioctl support; answer ENOTTY so isatty() is false. */
			(void)path;
			SetLinuxErrno(registers, LINUX_ENOTTY);
			break;
		case LINUX_NR_FSTAT:
		case LINUX_NR_FSTATAT:
		{
			/* Report st_mode/size; directories must report S_IFDIR so tools like
			 * `ls` can tell them apart. */
			uint8_t stat_buffer[128];
			memset(stat_buffer, 0, sizeof(stat_buffer));
			uint32_t mode = 0100600; /* S_IFREG | 0600 */
			uint64_t size = 0;
			if (number == LINUX_NR_FSTATAT && services->stat_path)
			{
				uint32_t path_pointer = a1;
				if ((int32_t)a0 != LINUX_AT_FDCWD) { SetLinuxErrno(registers, LINUX_EINVAL); break; }
				if (!LegacyGuestCopyString(guest, path_pointer, path, sizeof(path)))
				{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
				uint32_t stat_mode = 0; uint64_t stat_size = 0;
				int result = services->stat_path(services->owner, path, &stat_mode, &stat_size);
				if (result < 0) { SetLinuxErrno(registers, LinuxErrnoFromHost(result)); break; }
				mode = stat_mode; size = stat_size;
			}
			/* st_mode is at offset 16 in the generic 32-bit stat layout. */
			stat_buffer[16] = (uint8_t)mode;
			stat_buffer[17] = (uint8_t)(mode >> 8);
			/* st_size is at offset 48 (u64) in the asm-generic stat layout. */
			stat_buffer[48] = (uint8_t)size;
			stat_buffer[49] = (uint8_t)(size >> 8);
			stat_buffer[50] = (uint8_t)(size >> 16);
			stat_buffer[51] = (uint8_t)(size >> 24);
			uint32_t address = number == LINUX_NR_FSTAT ? a1 : a2;
			if (!LegacyGuestTransferIn(guest, address, stat_buffer, sizeof(stat_buffer)))
			{ 
				SetLinuxErrno(registers, LINUX_EFAULT); 
				break; 
			}
			SetLinuxResult(registers, 0);
			break;
		}
		default:
			SetLinuxErrno(registers, LINUX_ENOSYS);
			break;
	}
}

#define LINUX_ARGV_MAX  32u

/* Copy a guest NULL-terminated string vector (argv/envp) into a host array of
 * fixed buffers. Returns the number of entries, or -1 on a bad pointer or too
 * many entries. */
static int LinuxReadStringVector(const LegacyGuestMemory_t *guest, uint32_t address,
	char *storage, size_t stride, size_t count, uint32_t *guest_addresses)
{
	if (!address) return 0;
	int entries = 0;
	for (; (uint32_t)entries < count; entries++)
	{
		uint32_t pointer = 0;
		if (!LegacyGuestTransferOut(guest, address + (uint32_t)entries * 4u, &pointer, 4))
			return -1;
		if (pointer == 0)
			return entries; /* NULL terminator */
		char *target = storage + (size_t)entries * stride;
		if (!LegacyGuestCopyString(guest, pointer, target, stride))
			return -1;
		if (guest_addresses) guest_addresses[entries] = pointer;
	}
	return entries;
}

static void DispatchLinuxProcessSyscalls(uint32_t registers[32], const LegacyGuestMemory_t *guest,
	const LegacyHostServices_t *services, uint32_t number)
{
	uint32_t a0 = LinuxArg(registers, 10);
	uint32_t a1 = LinuxArg(registers, 11);
	uint32_t a2 = LinuxArg(registers, 12);
	switch (number)
	{
		case LINUX_NR_PIPE2:
		{
			if (!services->pipe) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
			int fds[2];
			int result = (int)services->pipe(services->owner, fds);
			if (result < 0) { SetLinuxErrno(registers, -result); break; }
			if (!LegacyGuestTransferIn(guest, a0, fds, sizeof(fds)))
			{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
			SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_DUP:
			if (!services->dup2) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
		{
			/* dup(old) picks the next free descriptor: pass -1 to dup2. */
			int result = services->dup2(services->owner, (int)a0, -1);
			if (result < 0) SetLinuxErrno(registers, -result);
			else SetLinuxResult(registers, result);
			break;
		}
		case LINUX_NR_DUP3:
			if (!services->dup2) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
		{
			int result = services->dup2(services->owner, (int)a0, (int)a1);
			if (result < 0) SetLinuxErrno(registers, -result);
			else SetLinuxResult(registers, result);
			break;
		}
		case LINUX_NR_CLONE:
		{
			/* RV32 musl's fork() calls clone(SIGCHLD, 0). Only fork-style clone is
			 * supported: CLONE_VM/CLONE_THREAD would need shared memory (threads),
			 * which a SASOS compartment does not give two processes. */
			if (a0 & (LINUX_CLONE_VM | LINUX_CLONE_THREAD))
			{ SetLinuxErrno(registers, LINUX_ENOTSUP); break; }
			if (!services->fork) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
			int result = services->fork(services->owner);
			if (result < 0) SetLinuxErrno(registers, -result);
			else SetLinuxResult(registers, result);
			break;
		}
		case LINUX_NR_WAIT4:
		{
			if (!services->wait4) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
			int status = 0;
			int result = services->wait4(services->owner, (int)a0, &status, (int)a2);
			if (result < 0) { SetLinuxErrno(registers, -result); break; }
			if (a1)
			{
				if (!LegacyGuestTransferIn(guest, a1, &status, sizeof(status)))
				{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
			}
			SetLinuxResult(registers, result);
			break;
		}
		case LINUX_NR_WAITID:
		{
			/* waitid(idtype, id, siginfo_t *infop, options, rusage): musl's rv32
			 * waitpid() emulates wait4 through waitid. Fill the fields musl reads
			 * (si_code at 0x0c, si_pid at 0x10, si_status at 0x14, si_signo at 0x00). */
			if (!services->wait4) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
			int status = 0;
			int result = services->wait4(services->owner, -1, &status, 0);
			if (result < 0) { SetLinuxErrno(registers, -result); break; }
			uint8_t siginfo[128];
			memset(siginfo, 0, sizeof(siginfo));
			/* siginfo_t: si_signo(s32)@0, si_errno@4, si_code@8 on asm-generic
			 * 32-bit; musl's internal struct siginfo then has si_pid@12,
			 * si_uid@16, si_status@20. */
			siginfo[0] = 17; /* SIGCHLD */
			siginfo[8] = LINUX_CLD_EXITED; /* si_code */
			siginfo[12] = (uint8_t)result; siginfo[13] = (uint8_t)(result >> 8);
			siginfo[14] = (uint8_t)(result >> 16); siginfo[15] = (uint8_t)(result >> 24);
			int code = (status >> 8) & 0xFF;
			siginfo[20] = (uint8_t)code; /* si_status: exit code */
			if (a2 && !LegacyGuestTransferIn(guest, a2, siginfo, sizeof(siginfo)))
			{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
			SetLinuxResult(registers, 0);
			break;
		}
		case LINUX_NR_EXECVE:
		{
			if (!services->execve) { SetLinuxErrno(registers, LINUX_ENOSYS); break; }
			char path[LINUX_PATH_LIMIT];
			if (!LegacyGuestCopyString(guest, a0, path, sizeof(path)))
			{ SetLinuxErrno(registers, LINUX_EFAULT); break; }
			char argv_storage[LINUX_ARGV_MAX * LINUX_PATH_LIMIT];
			char envp_storage[LINUX_ARGV_MAX * LINUX_PATH_LIMIT];
			char *argv[LINUX_ARGV_MAX];
			char *envp[LINUX_ARGV_MAX];
			int argc = LinuxReadStringVector(guest, a1, argv_storage, LINUX_PATH_LIMIT, LINUX_ARGV_MAX - 1u, 0);
			if (argc < 0) { SetLinuxErrno(registers, LINUX_EFAULT); break; }
			int envc = LinuxReadStringVector(guest, a2, envp_storage, LINUX_PATH_LIMIT, LINUX_ARGV_MAX - 1u, 0);
			if (envc < 0) { SetLinuxErrno(registers, LINUX_EFAULT); break; }
			for (int i = 0; i < argc; i++) argv[i] = argv_storage + (size_t)i * LINUX_PATH_LIMIT;
			argv[argc] = 0;
			for (int i = 0; i < envc; i++) envp[i] = envp_storage + (size_t)i * LINUX_PATH_LIMIT;
			envp[envc] = 0;
			int result = services->execve(services->owner, path, argv, envp);
			/* execve only returns on failure. */
			SetLinuxErrno(registers, result < 0 ? -result : LINUX_EIO);
			break;
		}
		case LINUX_NR_GETPPID:
			SetLinuxResult(registers, services->getppid ? services->getppid(services->owner) : 0);
			break;
		case LINUX_NR_KILL:
			/* Signals are not implemented yet; report success so shells do not
			 * treat it as fatal. */
			SetLinuxResult(registers, 0);
			break;
		default:
			SetLinuxErrno(registers, LINUX_ENOSYS);
			break;
	}
}

int LinuxDispatchSyscall(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services)
{
	if (!registers || !services)
		return -1;
	uint32_t number = LinuxArg(registers, 17); /* a7 */
	switch (number)
	{
		case LINUX_NR_GETCWD:
		case LINUX_NR_CHDIR:
		case LINUX_NR_FACCESSAT:
		case LINUX_NR_FACCESSAT2:
		case LINUX_NR_RENAMEAT:
		case LINUX_NR_RENAMEAT2:
		case LINUX_NR_READLINKAT:
		case LINUX_NR_FCNTL64:
		case LINUX_NR_OPENAT:
		case LINUX_NR_CLOSE:
		case LINUX_NR_READ:
		case LINUX_NR_WRITE:
		case LINUX_NR_WRITEV:
		case LINUX_NR_LSEEK:
		case LINUX_NR_UNLINKAT:
		case LINUX_NR_MKDIRAT:
		case LINUX_NR_GETDENTS64:
		case LINUX_NR_STATX:
			DispatchLinuxFile(registers, guest, services, number);
			return 0;
		case LINUX_NR_EXIT:
		case LINUX_NR_EXIT_GROUP:
		case LINUX_NR_GETPID:
		case LINUX_NR_GETTID:
		case LINUX_NR_GETUID:
		case LINUX_NR_GETEUID:
		case LINUX_NR_SET_TID_ADDR:
		case LINUX_NR_SET_ROBUST:
		case LINUX_NR_SCHED_YIELD:
		case LINUX_NR_RT_SIGACTION:
		case LINUX_NR_RT_SIGPROCMASK:
		case LINUX_NR_UNAME:
		case LINUX_NR_CLOCK_GETTIME:
		case LINUX_NR_CLOCK_GETTIME64:
		case LINUX_NR_GETTIMEOFDAY:
		case LINUX_NR_NANOSLEEP:
		case LINUX_NR_GETRANDOM:
		case LINUX_NR_IOCTL:
		case LINUX_NR_FSTAT:
		case LINUX_NR_FSTATAT:
			DispatchLinuxProcess(registers, guest, services, number);
			return 0;
		case LINUX_NR_BRK:
		case LINUX_NR_MMAP:
		case LINUX_NR_MUNMAP:
		case LINUX_NR_MPROTECT:
			DispatchLinuxMemory(registers, services, number);
			return 0;
		case LINUX_NR_PIPE2:
		case LINUX_NR_DUP:
		case LINUX_NR_DUP3:
		case LINUX_NR_CLONE:
		case LINUX_NR_WAIT4:
		case LINUX_NR_WAITID:
		case LINUX_NR_EXECVE:
		case LINUX_NR_GETPPID:
		case LINUX_NR_KILL:
			DispatchLinuxProcessSyscalls(registers, guest, services, number);
			return 0;
		default:
			SetLinuxErrno(registers, LINUX_ENOSYS);
			return -1;
	}
}
