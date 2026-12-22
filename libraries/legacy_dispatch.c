#include "legacy_dispatch.h"
#include <string.h>

/* Guest service-call dispatcher. See legacy_dispatch.h for the ABI. */

#define LEGACY_PATH_LIMIT 256u
#define LEGACY_TRANSFER_CHUNK 2048u

int LegacyGuestCopyString(const LegacyGuestMemory_t *guest, uint32_t address,
	char *destination, size_t capacity)
{
	if (!guest || !guest->map || !destination || capacity == 0 || address == 0)
		return 0;
	/* Read in small windows; every window must stay inside the compartment. */
	size_t produced = 0;
	while (produced < capacity)
	{
		uint32_t window = LEGACY_PATH_LIMIT - (uint32_t)produced;
		if (window > 32u) window = 32u;
		const char *source = (const char *)guest->map(guest->owner, address + (uint32_t)produced, window, 0);
		if (!source)
		{
			/* The window may cross the end of the compartment; try shrinking
			 * to the remaining valid tail up to a single byte. */
			int copied = 0;
			for (uint32_t i = 0; i < window; i++)
			{
				const char *byte = (const char *)guest->map(guest->owner, address + (uint32_t)produced + i, 1, 0);
				if (!byte)
				{
					if (copied == 0)
						return 0;
					break;
				}
				destination[produced + i] = *byte;
				copied++;
				if (*byte == 0)
				{
					produced += i;
					(void)produced;
					return 1;
				}
			}
			/* No terminator in this window: continue with the next one. */
			produced += (size_t)copied;
			if (copied == 0)
				return 0;
			continue;
		}
		for (uint32_t i = 0; i < window; i++)
		{
			destination[produced + i] = source[i];
			if (source[i] == 0)
				return 1;
		}
		produced += window;
	}
	destination[capacity - 1] = 0;
	return 0; /* Not NUL-terminated inside the limit. */
}

/* Map a guest buffer, handling accesses that span more than one window of
 * the compartment. Writes are copied back through the guest map. */
int LegacyGuestTransferOut(const LegacyGuestMemory_t *guest, uint32_t address, void *buffer, uint64_t length)
{
	if (length == 0)
		return 1;
	if (!guest || !guest->map)
		return 0;
	uint8_t *out = (uint8_t *)buffer;
	for (uint64_t done = 0; done < length;)
	{
		uint32_t left = (uint32_t)((length - done) > LEGACY_TRANSFER_CHUNK ? LEGACY_TRANSFER_CHUNK : (length - done));
		const uint8_t *source = (const uint8_t *)guest->map(guest->owner, address + (uint32_t)done, left, 0);
		if (!source)
		{
			/* Shrink to byte granularity at the end of the compartment. */
			const uint8_t *byte = (const uint8_t *)guest->map(guest->owner, address + (uint32_t)done, 1, 0);
			if (!byte) return 0;
			out[done++] = *byte;
			continue;
		}
		memcpy(out + done, source, left);
		done += left;
	}
	return 1;
}

int LegacyGuestTransferIn(const LegacyGuestMemory_t *guest, uint32_t address, const void *buffer, uint64_t length)
{
	if (length == 0)
		return 1;
	if (!guest || !guest->map)
		return 0;
	const uint8_t *in = (const uint8_t *)buffer;
	for (uint64_t done = 0; done < length;)
	{
		uint32_t left = (uint32_t)((length - done) > LEGACY_TRANSFER_CHUNK ? LEGACY_TRANSFER_CHUNK : (length - done));
		uint8_t *target = (uint8_t *)guest->map(guest->owner, address + (uint32_t)done, left, 1);
		if (!target)
		{
			uint8_t *byte = (uint8_t *)guest->map(guest->owner, address + (uint32_t)done, 1, 1);
			if (!byte) return 0;
			*byte = in[done++];
			continue;
		}
		memcpy(target, in + done, left);
		done += left;
	}
	return 1;
}

static void SetResult(uint32_t registers[32], int64_t value)
{
	registers[10] = (uint32_t)value;
}

static uint32_t GuestArg(uint32_t registers[32], unsigned index)
{
	return index < 32 ? registers[index] : 0;
}

/* exec.library-style memory service. */
static void DispatchExec(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services)
{
	uint32_t function = GuestArg(registers, 16); /* a6 */
	uint32_t a0 = GuestArg(registers, 10);
	uint32_t a1 = GuestArg(registers, 11);
	switch (function)
	{
		case LEGACY_EXEC_ALLOCMEM:
		case LEGACY_EXEC_ALLOCVEC:
			if (!services->alloc) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->alloc(services->owner, a0, a1));
			break;
		case LEGACY_EXEC_FREEMEM:
		case LEGACY_EXEC_FREEVEC:
			if (!services->free) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->free(services->owner, a0, a1));
			break;
		case LEGACY_EXEC_AVAILMEM:
			SetResult(registers, 0); /* Amount is advisory; report 0. */
			break;
		case LEGACY_EXEC_FORBID:
		case LEGACY_EXEC_PERMIT:
			SetResult(registers, 0);
			break;
		case LEGACY_EXEC_CREATEPORT:
			if (!services->create_port) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->create_port(services->owner));
			break;
		case LEGACY_EXEC_DELETEPORT:
			if (!services->delete_port) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->delete_port(services->owner, a0));
			break;
		case LEGACY_EXEC_PUTMSG:
			if (!services->put_msg) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->put_msg(services->owner, a0, a1));
			break;
		case LEGACY_EXEC_GETMSG:
			if (!services->get_msg) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->get_msg(services->owner, a0));
			break;
		case LEGACY_EXEC_REPLYMSG:
			if (!services->reply_msg) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->reply_msg(services->owner, a0));
			break;
		case LEGACY_EXEC_WAITPORT:
			if (!services->wait_port) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->wait_port(services->owner, a0));
			break;
		case LEGACY_EXEC_OPENLIBRARY:
		{
			char name[LEGACY_PATH_LIMIT];
			if (!services->open_library) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			if (!LegacyGuestCopyString(guest, a0, name, sizeof(name))) { SetResult(registers, LEGACY_E_INVALID); break; }
			SetResult(registers, services->open_library(services->owner, name, a1));
			break;
		}
		case LEGACY_EXEC_CLOSELIBRARY:
			if (!services->close_library) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->close_library(services->owner, a0));
			break;
		default:
			SetResult(registers, LEGACY_E_NOTIMPL);
			break;
	}
}

/* dos.library-style file service. */
static void DispatchDos(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services)
{
	uint32_t function = GuestArg(registers, 16); /* a6 */
	uint32_t a0 = GuestArg(registers, 10);
	uint32_t a1 = GuestArg(registers, 11);
	uint32_t a2 = GuestArg(registers, 12);
	char path[LEGACY_PATH_LIMIT];

	switch (function)
	{
		case LEGACY_DOS_OPEN:
			if (!services->open_file) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			if (!LegacyGuestCopyString(guest, a0, path, sizeof(path))) { SetResult(registers, LEGACY_E_INVALID); break; }
			SetResult(registers, services->open_file(services->owner, path, a1));
			break;
		case LEGACY_DOS_CLOSE:
			if (!services->close_file) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->close_file(services->owner, (int)a0));
			break;
		case LEGACY_DOS_READ:
		case LEGACY_DOS_WRITE:
		{
			int handle = (int)a0;
			uint32_t buffer = a1;
			uint32_t length = a2;
			if (length > 0x100000u)
				length = 0x100000u;
			uint8_t temporary[LEGACY_TRANSFER_CHUNK];
			uint64_t total = 0;
			while (total < length)
			{
				uint32_t chunk = length - (uint32_t)total;
				if (chunk > sizeof(temporary)) chunk = sizeof(temporary);
				if (function == LEGACY_DOS_WRITE)
				{
					if (!services->write_file) { SetResult(registers, LEGACY_E_NOTIMPL); return; }
					if (!LegacyGuestTransferOut(guest, buffer + (uint32_t)total, temporary, chunk))
					{ SetResult(registers, LEGACY_E_INVALID); return; }
					int64_t n = services->write_file(services->owner, handle, temporary, chunk);
					if (n <= 0) { SetResult(registers, total ? (int64_t)total : n); return; }
					total += (uint64_t)n;
					if ((uint64_t)n < chunk) break;
				}
				else
				{
					if (!services->read_file) { SetResult(registers, LEGACY_E_NOTIMPL); return; }
					int64_t n = services->read_file(services->owner, handle, temporary, chunk);
					if (n <= 0) { SetResult(registers, total ? (int64_t)total : n); return; }
					if (!LegacyGuestTransferIn(guest, buffer + (uint32_t)total, temporary, (uint64_t)n))
					{ SetResult(registers, LEGACY_E_INVALID); return; }
					total += (uint64_t)n;
					if ((uint64_t)n < chunk) break;
				}
			}
			SetResult(registers, (int64_t)total);
			break;
		}
		case LEGACY_DOS_LSEEK:
		case LEGACY_DOS_SEEK:
			if (!services->seek_file) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			SetResult(registers, services->seek_file(services->owner, (int)a0, (int64_t)(int32_t)a1, (int)a2));
			break;
		case LEGACY_DOS_DELETEFILE:
			if (!services->delete_file) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			if (!LegacyGuestCopyString(guest, a0, path, sizeof(path))) { SetResult(registers, LEGACY_E_INVALID); break; }
			SetResult(registers, services->delete_file(services->owner, path));
			break;
		case LEGACY_DOS_CREATEDIR:
			if (!services->create_dir) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			if (!LegacyGuestCopyString(guest, a0, path, sizeof(path))) { SetResult(registers, LEGACY_E_INVALID); break; }
			SetResult(registers, services->create_dir(services->owner, path));
			break;
		case LEGACY_DOS_CURRENTDIR:
		case LEGACY_DOS_GETCURDIR:
			if (!services->change_dir) { SetResult(registers, LEGACY_E_NOTIMPL); break; }
			if (!LegacyGuestCopyString(guest, a0, path, sizeof(path))) { SetResult(registers, LEGACY_E_INVALID); break; }
			SetResult(registers, services->change_dir(services->owner, path));
			break;
		case LEGACY_DOS_EXIT:
			if (services->exit)
				services->exit(services->owner, (int)a0);
			SetResult(registers, 0);
			break;
		default:
			SetResult(registers, LEGACY_E_NOTIMPL);
			break;
	}
}

/* utility.library-style pure helpers. */
static void DispatchUtility(uint32_t registers[32], const LegacyGuestMemory_t *guest)
{
	uint32_t function = GuestArg(registers, 16);
	uint32_t a0 = GuestArg(registers, 10);
	switch (function)
	{
		case LEGACY_UTIL_TOUPPER:
			SetResult(registers, (a0 >= 'a' && a0 <= 'z') ? a0 - 32u : a0);
			break;
		case LEGACY_UTIL_TOLOWER:
			SetResult(registers, (a0 >= 'A' && a0 <= 'Z') ? a0 + 32u : a0);
			break;
		case LEGACY_UTIL_STRCMP:
		case LEGACY_UTIL_STRNICMP:
		{
			char left[LEGACY_PATH_LIMIT], right[LEGACY_PATH_LIMIT];
			uint32_t a1 = GuestArg(registers, 11);
			if (!LegacyGuestCopyString(guest, a0, left, sizeof(left)) ||
				!LegacyGuestCopyString(guest, a1, right, sizeof(right)))
			{ SetResult(registers, LEGACY_E_INVALID); break; }
			int result = strcmp(left, right);
			SetResult(registers, result);
			break;
		}
		default:
			SetResult(registers, LEGACY_E_NOTIMPL);
			break;
	}
}

int LegacyDispatchSyscall(uint32_t registers[32], const LegacyGuestMemory_t *guest, const LegacyHostServices_t *services)
{
	if (!registers || !services)
		return LEGACY_E_INVALID;
	/* Amiga/AROS personality: family lives in t6 (x31), function in a6 (x16).
	 * a7 is deliberately unused here so it can never collide with the Linux
	 * personality's a7 syscall number. */
	uint32_t family = GuestArg(registers, 31); /* t6 */
	switch (family)
	{
		case LEGACY_LIB_EXEC:
			DispatchExec(registers, guest, services);
			return 0;
		case LEGACY_LIB_DOS:
			DispatchDos(registers, guest, services);
			return 0;
		case LEGACY_LIB_UTILITY:
			DispatchUtility(registers, guest);
			return 0;
		case LEGACY_LIB_LEGACY:
			if (GuestArg(registers, 16) == LEGACY_COMPAT_QUERY)
				SetResult(registers, LEGACY_COMPAT_ABI_VERSION);
			else if (GuestArg(registers, 16) == LEGACY_COMPAT_EXIT && services->exit)
			{
				services->exit(services->owner, (int)GuestArg(registers, 10));
				SetResult(registers, 0);
			}
			else
				SetResult(registers, LEGACY_E_NOTIMPL);
			return 0;
		default:
			SetResult(registers, LEGACY_E_NOTIMPL);
			return -1;
	}
}
