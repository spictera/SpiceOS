/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "package.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>

#define PACKAGE_MAX_ENTRIES 4096
#define PACKAGE_HEADER_SIZE 14
#define ENTRY_HEADER_SIZE 12
#define PATH_BUFFER (SPICE_FS_MAX_PATH + 2)
#define RECEIPT_PREFIX "/.spice-"
#define LEGACY_RECEIPT_PREFIX "/.saspkg-"
#define RECEIPT_PATH_BUFFER (sizeof(LEGACY_RECEIPT_PREFIX) + 63)
#define RECEIPT_HEADER "SASREC1"

typedef struct ReceiptEntry {
	uint64_t object_id;
	uint32_t size;
	uint32_t checksum;
	uint8_t directory;
	uint8_t absent;
	char path[PATH_BUFFER];
} ReceiptEntry;

_Static_assert(sizeof(ReceiptEntry) == 280, "SASREC1 entry layout");

typedef struct PackageEntry {
	char path[PATH_BUFFER];
	uint64_t offset;
	uint32_t size;
	uint32_t checksum;
	uint8_t permissions;
	bool directory;
	bool created;
} PackageEntry;

static uint32_t LittleEndian(const uint8_t *bytes, unsigned count)
{
	uint32_t value = 0;
	for (unsigned i = 0; i < count; i++) value |= (uint32_t)bytes[i] << (8 * i);
	return value;
}

static uint32_t UpdateCRC(uint32_t crc, const uint8_t *bytes, size_t length)
{
	for (size_t i = 0; i < length; i++)
	{
		crc ^= bytes[i];
		for (unsigned bit = 0; bit < 8; bit++)
			crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
	}
	return crc;
}

static bool ValidPath(const char *path, size_t length)
{
	const char *component = path;
	for (size_t i = 0; i <= length; i++)
	{
		char ch = path[i];
		if (i == length || ch == '/')
		{
			size_t width = &path[i] - component;
			if (!width || (width == 1 && component[0] == '.') ||
			    (width == 2 && component[0] == '.' && component[1] == '.')) return false;
			component = &path[i + 1];
		}
		else if ((unsigned char)ch < 32 || (unsigned char)ch > 126 || ch == ':' || ch == '\\')
			return false;
	}
	return strcmp(path, ".spice.json") && strncmp(path, ".spice.json/", sizeof(".spice.json/") - 1) &&
	       strcmp(path, ".saspkg.json") && strncmp(path, ".saspkg.json/", sizeof(".saspkg.json/") - 1) &&
	       strncmp(path, &RECEIPT_PREFIX[1], sizeof(RECEIPT_PREFIX) - 2) &&
	       strncmp(path, &LEGACY_RECEIPT_PREFIX[1], sizeof(LEGACY_RECEIPT_PREFIX) - 2);
}

static bool ReadAt(SpiceOSPackageRead read, void *source, uint64_t size,
                   uint64_t offset, void *target, size_t length)
{
	return offset <= size && length <= size - offset &&
	       read(source, offset, target, length) == (int64_t)length;
}

static int ReadEntries(DOSLibrary_t *dos, SpiceOSPackageRead read, void *source, uint64_t size,
                       uint64_t offset, PackageEntry *entries, unsigned count)
{
	for (unsigned i = 0; i < count; i++)
	{
		PackageEntry *entry = &entries[i];
		uint8_t header[ENTRY_HEADER_SIZE];
		if (!ReadAt(read, source, size, offset, header, sizeof(header))) return DOS_EINVAL;
		offset += sizeof(header);
		unsigned length = LittleEndian(header, 2);
		if (!length || length > SPICE_FS_MAX_PATH || header[2] > 1 ||
		    header[3] & ~SPICE_FS_PERM_ALL) return DOS_EINVAL;
		entry->directory = header[2];
		entry->permissions = header[3];
		entry->size = LittleEndian(header + 4, 4);
		entry->checksum = LittleEndian(header + 8, 4);
		entry->path[0] = '/';
		if (!ReadAt(read, source, size, offset, entry->path + 1, length)) return DOS_EINVAL;
		entry->path[length + 1] = 0;
		offset += length;
		if (!ValidPath(entry->path + 1, length) || (i && strcmp(entries[i - 1].path, entry->path) >= 0) ||
		    entry->size > size - offset || (entry->directory && (entry->size || entry->checksum)))
			return DOS_EINVAL;
		entry->offset = offset;
		offset += entry->size;
		char *separator = strrchr(entry->path + 1, '/');
		if (separator)
		{
			bool parent_found = false;
			*separator = 0;
			for (unsigned j = 0; j < i; j++)
				if (entries[j].directory && !strcmp(entries[j].path, entry->path))
				{
					parent_found = true;
					break;
				}
			*separator = '/';
			if (!parent_found) return DOS_EINVAL;
		}
		SpiceFSMetadata_t metadata;
		uint64_t existing_size;
		bool directory;
		int result = dos->Inspect(entry->path, &metadata, &existing_size, &directory);
		if (result == DOS_OK && (!directory || !entry->directory)) return DOS_EEXIST;
		if (result != DOS_OK && result != DOS_ENOENT) return result;
	}
	return offset == size ? DOS_OK : DOS_EINVAL;
}

static int WriteEntry(DOSLibrary_t *dos, SpiceOSPackageRead read, void *source, PackageEntry *entry)
{
	int result;
	if (entry->directory)
	{
		result = dos->CreateDir(entry->path);
		if (result == DOS_EEXIST)
		{
			SpiceFSMetadata_t metadata;
			uint64_t size;
			bool directory;
			result = dos->Inspect(entry->path, &metadata, &size, &directory);
			return result == DOS_OK && !directory ? DOS_EEXIST : result;
		}
		if (result != DOS_OK) return result;
		entry->created = true;
	}
	else
	{
		uint8_t *payload = entry->size ? AllocVec(entry->size, MEMF_ANY) : NULL;
		if (entry->size && !payload) return DOS_ENOSPC;
		if (entry->size &&
		    read(source, entry->offset, payload, entry->size) != (int64_t)entry->size)
			result = DOS_EIO;
		else if ((UpdateCRC(UINT32_MAX, payload, entry->size) ^ UINT32_MAX) != entry->checksum)
			result = DOS_EINVAL;
		else
		{
			DOSFile_t *file = dos->OpenFileFlags(entry->path,
				DOS_OPEN_CREATE | DOS_OPEN_EXCL | DOS_OPEN_WRITE, &result);
			if (file)
			{
				entry->created = true;
				result = dos->CloseFile(file);
				if (!result && entry->size)
					result = dos->ReplaceFile(entry->path, payload, entry->size);
			}
		}
		if (payload) FreeVec(payload);
		if (result) return result;
	}
	return dos->ChangeAccess(entry->path, SPICE_FS_PROTECT_GROUP, 0, entry->permissions);
}

static bool ReceiptPath(const char *id, size_t length, char *path, const char *prefix)
{
	if (!length || length > 63) return false;
	for (size_t i = 0; i < length; i++)
	{
		char ch = id[i];
		if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) continue;
		if (!i || (ch != '.' && ch != '-' && ch != '_')) return false;
	}
	size_t prefix_length = strlen(prefix);
	memcpy(path, prefix, prefix_length);
	memcpy(path + prefix_length, id, length);
	path[prefix_length + length] = 0;
	return true;
}

static int RecordEntry(DOSLibrary_t *dos, DOSFile_t *receipt, const PackageEntry *entry)
{
	SpiceFSMetadata_t metadata;
	uint64_t size;
	bool directory;
	int result = dos->Inspect(entry->path, &metadata, &size, &directory);
	if (result) return result;
	if (!metadata.object_id || size != entry->size || directory != entry->directory)
		return DOS_EIO;
	ReceiptEntry record = {0};
	record.object_id = metadata.object_id;
	record.size = entry->size;
	record.checksum = entry->checksum;
	record.directory = entry->directory;
	memcpy(record.path, entry->path, strlen(entry->path) + 1);
	return dos->WriteFile(receipt, &record, sizeof(record)) == sizeof(record) ? DOS_OK : DOS_EIO;
}

static int InstallEntries(DOSLibrary_t *dos, SpiceOSPackageRead read, void *source,
                          const char *identity, const char *receipt_path,
                          PackageEntry *entries, unsigned count, SpiceOSPackageProgress progress)
{
	int result;
	DOSFile_t *receipt = dos->OpenFileFlags(receipt_path,
		DOS_OPEN_CREATE | DOS_OPEN_EXCL | DOS_OPEN_WRITE, &result);
	if (!receipt) return result;
	result = dos->ChangeAccess(receipt_path, SPICE_FS_PROTECT_GROUP, 0, 0);
	if (!result && dos->WriteFile(receipt, RECEIPT_HEADER, sizeof(RECEIPT_HEADER)) != sizeof(RECEIPT_HEADER))
		result = DOS_EIO;
	if (!result && progress) progress(identity, 0, count);
	unsigned attempted = 0;
	for (; !result && attempted < count; attempted++)
	{
		PackageEntry *entry = &entries[attempted];
		result = WriteEntry(dos, read, source, entry);
		if (!result && entry->created) result = RecordEntry(dos, receipt, entry);
		if (!result && progress) progress(entry->path, attempted + 1, count);
	}
	int closed = dos->CloseFile(receipt);
	if (!result) result = closed;
	if (result)
	{
		while (attempted)
		{
			PackageEntry *entry = &entries[--attempted];
			if (!entry->created) continue;
			int removed = entry->directory ? dos->DeleteDir(entry->path) : dos->DeleteFile(entry->path);
			if (removed != DOS_OK) result = DOS_EIO;
		}
		if (dos->DeleteFile(receipt_path) != DOS_OK) result = DOS_EIO;
	}
	return result;
}

int SpiceOSPackageInstall(DOSLibrary_t *dos, SpiceOSPackageRead read, void *source,
                       uint64_t size, SpiceOSPackageProgress progress)
{
	if (!dos || dos->library.version < DOS_INFO_LIBRARY_VERSION) return DOS_ENOTSUP;
	uint8_t header[PACKAGE_HEADER_SIZE];
	if (!ReadAt(read, source, size, 0, header, sizeof(header)) || memcmp(header, "SASPKG1", 8))
		return DOS_EINVAL;
	unsigned count = LittleEndian(header + 8, 4);
	unsigned identity_length = LittleEndian(header + 12, 2);
	char identity[128];
	if (!count || count > PACKAGE_MAX_ENTRIES || !identity_length ||
	    identity_length >= sizeof(identity) ||
	    !ReadAt(read, source, size, sizeof(header), identity, identity_length)) return DOS_EINVAL;
	for (unsigned i = 0; i < identity_length; i++)
		if ((unsigned char)identity[i] < 32 || (unsigned char)identity[i] > 126) return DOS_EINVAL;
	identity[identity_length] = 0;

	char receipt_path[RECEIPT_PATH_BUFFER];
	const char *space = strchr(identity, ' ');
	if (!space || !space[1] || !ReceiptPath(identity, space - identity, receipt_path, LEGACY_RECEIPT_PREFIX))
		return DOS_EINVAL;
	SpiceFSMetadata_t metadata;
	uint64_t receipt_size;
	bool receipt_directory;
	int result = dos->Inspect(receipt_path, &metadata, &receipt_size, &receipt_directory);
	if (result != DOS_ENOENT) return result ? result : DOS_EEXIST;
	ReceiptPath(identity, space - identity, receipt_path, RECEIPT_PREFIX);
	PackageEntry *entries = AllocVec(sizeof(*entries) * count, MEMF_CLEAR);
	if (!entries) return DOS_ENOSPC;
	result = ReadEntries(dos, read, source, size, sizeof(header) + identity_length, entries, count);
	if (!result)
		result = InstallEntries(dos, read, source, identity, receipt_path, entries, count, progress);
	FreeVec(entries);
	return result;
}

typedef struct PackageFile {
	DOSLibrary_t *dos;
	DOSFile_t *file;
} PackageFile;

static int64_t ReadFileAt(void *context, uint64_t offset, void *target, size_t length)
{
	PackageFile *source = context;
	if (source->dos->SeekFile(source->file, offset, 0) < 0) return DOS_EIO;
	return source->dos->ReadFile(source->file, target, length);
}

int SpiceOSPackageInstallFile(DOSLibrary_t *dos, const char *path, SpiceOSPackageProgress progress)
{
	if (!dos || dos->library.version < DOS_INFO_LIBRARY_VERSION) return DOS_ENOTSUP;
	int result;
	PackageFile source = {dos, dos->OpenFileFlags(path, DOS_OPEN_READ, &result)};
	if (!source.file) return result;
	uint64_t size;
	result = dos->FileSize(source.file, &size);
	if (result == DOS_OK) result = SpiceOSPackageInstall(dos, ReadFileAt, &source, size, progress);
	dos->CloseFile(source.file);
	return result;
}


static int VerifyReceiptEntry(DOSLibrary_t *dos, ReceiptEntry *entry)
{
	SpiceFSMetadata_t metadata;
	uint64_t size;
	bool directory;
	int result = dos->Inspect(entry->path, &metadata, &size, &directory);
	if (result) return result;
	if (metadata.object_id != entry->object_id || directory != (bool)entry->directory ||
	    size != entry->size) return DOS_EACCES;
	if (directory) return DOS_OK;

	DOSFile_t *file = dos->OpenFileFlags(entry->path, DOS_OPEN_READ, &result);
	if (!file) return result;
	uint8_t buffer[4096];
	uint32_t crc = UINT32_MAX;
	int64_t count;
	while ((count = dos->ReadFile(file, buffer, sizeof(buffer))) > 0)
		crc = UpdateCRC(crc, buffer, (size_t)count);
	dos->CloseFile(file);
	if (count < 0) return (int)count;
	return (crc ^ UINT32_MAX) == entry->checksum ? DOS_OK : DOS_EACCES;
}

static int RemoveReceiptEntry(DOSLibrary_t *dos, ReceiptEntry *entry)
{
	if (!entry->directory) return dos->DeleteFile(entry->path);
	DOSDirectory_t *directory = dos->OpenDir(entry->path);
	if (!directory) return DOS_ENOENT;
	SpiceFSFileInfo_t child;
	int result = dos->ReadDir(directory, &child);
	dos->CloseDir(directory);
	if (result > 0) return DOS_OK;
	if (result < 0) return result;
	return dos->DeleteDir(entry->path);
}

int SpiceOSPackageUninstall(DOSLibrary_t *dos, const char *id, SpiceOSPackageProgress progress)
{
	if (!dos || dos->library.version < DOS_INFO_LIBRARY_VERSION) return DOS_ENOTSUP;
	char path[RECEIPT_PATH_BUFFER];
	if (!ReceiptPath(id, strlen(id), path, RECEIPT_PREFIX)) return DOS_EINVAL;
	int result;
	DOSFile_t *receipt = dos->OpenFileFlags(path, DOS_OPEN_READ, &result);
	if (!receipt && result == DOS_ENOENT)
	{
		ReceiptPath(id, strlen(id), path, LEGACY_RECEIPT_PREFIX);
		receipt = dos->OpenFileFlags(path, DOS_OPEN_READ, &result);
	}
	if (!receipt) return result;
	char header[sizeof(RECEIPT_HEADER)];
	uint64_t size;
	result = dos->FileSize(receipt, &size);
	if (result || size < sizeof(header) || (size - sizeof(header)) % sizeof(ReceiptEntry) ||
	    (size - sizeof(header)) / sizeof(ReceiptEntry) > PACKAGE_MAX_ENTRIES ||
	    dos->ReadFile(receipt, header, sizeof(header)) != sizeof(header) ||
	    memcmp(header, RECEIPT_HEADER, sizeof(header)))
	{
		dos->CloseFile(receipt);
		return result ? result : DOS_EINVAL;
	}
	unsigned count = (size - sizeof(header)) / sizeof(ReceiptEntry);
	ReceiptEntry *entries = count ? AllocVec(count * sizeof(*entries), MEMF_ANY) : NULL;
	if (count && !entries)
	{
		dos->CloseFile(receipt);
		return DOS_ENOSPC;
	}
	for (unsigned i = 0; i < count; i++)
	{
		ReceiptEntry *entry = &entries[i];
		if (dos->ReadFile(receipt, entry, sizeof(*entry)) != sizeof(*entry))
		{
			result = DOS_EIO;
			break;
		}
		size_t length = 0;
		while (length < sizeof(entry->path) && entry->path[length]) length++;
		if (length < 2 || length == sizeof(entry->path) || entry->path[0] != '/' ||
		    !ValidPath(entry->path + 1, length - 1) || entry->directory > 1 ||
		    !entry->object_id || (i && strcmp(entries[i - 1].path, entry->path) >= 0))
		{
			result = DOS_EINVAL;
			break;
		}
		entry->absent = 0;
		result = VerifyReceiptEntry(dos, entry);
		if (result == DOS_ENOENT)
		{
			entry->absent = 1;
			result = DOS_OK;
		}
		if (result) break;
	}
	dos->CloseFile(receipt);
	if (!result && count && progress) progress(id, 0, count);
	for (unsigned i = count; !result && i > 0; i--)
	{
		ReceiptEntry *entry = &entries[i - 1];
		if (!entry->absent) result = RemoveReceiptEntry(dos, entry);
		if (result == DOS_ENOENT) result = DOS_OK;
		if (!result && progress) progress(entry->path, count - i + 1, count);
	}
	if (entries) FreeVec(entries);
	return result ? result : dos->DeleteFile(path);
}
