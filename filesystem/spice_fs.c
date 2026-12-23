/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "spice_fs.h"
#include "services/notification.h"
#include "workbench/identity.h"
#include <stdbool.h>
#include "devices/virtio.block/block.h"
#include <proto/exec.h>
#include <exec/execbase.h>

extern void uart_puts(const char *text);

#define SPICE_FS_SECTOR_SIZE 512
#define SPICE_FS_DIRECTORY0_LBA 1
#define SPICE_FS_DIRECTORY1_LBA 13
#define SPICE_FS_DIRECTORY_SECTORS 12
#define SPICE_FS_DATA_START 25
#define SPICE_FS_FLAG_USED 1
#define SPICE_FS_FLAG_DIRECTORY 2
#define SPICE_FS_METADATA_VERSION 1
#define SPICE_FS_METADATA_SECTORS 2

/* Authenticated caller identity of the request currently being handled. Filled
 * from Exec's kernel-captured message credentials; never read from the message
 * payload. */
typedef struct SpiceFSCredentials {
	uint64_t user_id, group_id, application_id;
} SpiceFSCredentials_t;
static SpiceFSCredentials_t current_credentials;

typedef struct SpiceFSOnDiskEntry {
	char name[SPICE_FS_MAX_PATH + 1];
	uint64_t start_lba;
	uint64_t size;
	uint32_t flags;
	uint32_t reserved;
} __attribute__((packed)) SpiceFSOnDiskEntry_t;

typedef struct SpiceFSOnDiskMetadata {
	char magic[8];
	uint32_t version;
	uint32_t checksum;
	SpiceFSMetadata_t metadata;
	uint8_t padding[464];
} SpiceFSOnDiskMetadata_t;

typedef struct SpiceFSOnDiskDirectory {
	char magic[8];
	uint64_t generation;
	uint32_t version;
	uint32_t checksum;
	SpiceFSOnDiskEntry_t entries[];
} __attribute__((packed)) SpiceFSOnDiskDirectory_t;

typedef struct SpiceFSOnDiskSuperblock {
	char magic[8];
	uint32_t version;
	uint32_t sector_size;
	uint64_t sector_count;
	uint64_t directory0_lba;
	uint64_t directory1_lba;
	uint64_t directory_sectors;
	uint64_t data_start_lba;
	uint32_t checksum;
	uint8_t padding[452];
} __attribute__((packed)) SpiceFSOnDiskSuperblock_t;

_Static_assert(sizeof(SpiceFSOnDiskEntry_t) == 280, "SpiceFS directory entry size");
_Static_assert(sizeof(SpiceFSMetadata_t) == 544, "SpiceFS metadata size");
_Static_assert(sizeof(SpiceFSOnDiskMetadata_t) == SPICE_FS_SECTOR_SIZE * SPICE_FS_METADATA_SECTORS, "SpiceFS metadata sector size");
_Static_assert(sizeof(SpiceFSOnDiskDirectory_t) == 24, "SpiceFS directory header size");
_Static_assert(sizeof(SpiceFSOnDiskSuperblock_t) == SPICE_FS_SECTOR_SIZE, "SpiceFS superblock size");

static VirtioDeviceLibrary_t *__capability virtio;
static IORequest_t *disk_request;
static SpiceFSOnDiskDirectory_t *directory;
static size_t directory_bytes;
static uint32_t entry_capacity;
static uint32_t *path_index,index_capacity;
static SpiceFSMetadata_t *metadata_cache;
static uint32_t *metadata_lba_cache;
static uint8_t *metadata_ready;
static SpiceFSOnDiskSuperblock_t superblock;
static SpiceFSOnDiskDirectory_t *directory_candidates[2];
static uint8_t sector_buffer[SPICE_FS_SECTOR_SIZE] __attribute__((aligned(16)));
/* Whole-file scratch belongs to the heap, outside the fixed boot slot. */
static uint8_t *data_buffer;
#define FS_IO_BYTES (64U*1024U)
static int IOBuffer(void){if(!data_buffer)data_buffer=AllocVec(FS_IO_BYTES,MEMF_ANY);return data_buffer!=0;}
static uint32_t active_directory;
static uint64_t disk_sector_count;
static int mount_result = SPICE_FS_EIO;

static void PrintResult(const char *label, int result)
{
	uart_puts(label);
	uart_puts(result < 0 ? "-" : "");
	uint32_t value = result < 0 ? (uint32_t)(-result) : (uint32_t)result;
	char digits[10];
	uint32_t count = 0;
	do 
	{
		digits[count++] = (char)('0' + value % 10);
		value /= 10;
	} while (value);
	while (count) 
	{
		char text[2] = { digits[--count], '\0' };
		uart_puts(text);
	}
	uart_puts("\r\n");
}

void *memcpy(void *destination, const void *source, size_t length)
{
	volatile uint8_t *out = destination;
	const volatile uint8_t *in = source;
	for (size_t i = 0; i < length; i++) 
	{
		out[i] = in[i];
	}
	return destination;
}

static void CopyBytes(void *destination, const void *source, size_t length)
{
	uint8_t *out = destination;
	const uint8_t *in = source;
	for (size_t i = 0; i < length; i++) 
	{
		out[i] = in[i];
	}
}

static void ClearBytes(void *destination, size_t length)
{
	uint8_t *out = destination;
	for (size_t i = 0; i < length; i++) 
	{
		out[i] = 0;
	}
}

static int BytesEqual(const void *left, const void *right, size_t length)
{
	const uint8_t *a = left;
	const uint8_t *b = right;
	for (size_t i = 0; i < length; i++) 
	{
		if (a[i] != b[i]) 
		{
			return 0;
		}
	}
	return 1;
}

static int NamesMatch(const char *left, const char *right)
{
	if (!left || !right) 
	{
		return 0;
	}
	while (*left && *left == *right) 
	{
		left++;
		right++;
	}
	return *left == *right;
}

static int ValidName(const char *name)
{
	if (!name || !name[0]) 
	{
		return 0;
	}
	size_t length = 0;
	size_t component_length = 0;
	while (length < SPICE_FS_MAX_PATH + 1 && name[length])
	{
		if (name[length] == '/') 
		{
			if (component_length == 0 ||
				(component_length == 1 && name[length - 1] == '.') ||
				(component_length == 2 && name[length - 1] == '.' &&
					name[length - 2] == '.')) 
			{
				return 0;
			}
			component_length = 0;
		} 
		else 
		{
			component_length++;
		}
		length++;
	}
	return length > 0 && length <= SPICE_FS_MAX_PATH &&
		component_length > 0 &&
		!(component_length == 1 && name[length - 1] == '.') &&
		!(component_length == 2 && name[length - 1] == '.' &&
			name[length - 2] == '.');
}

static uint32_t Checksum(const void *data, size_t length, size_t checksum_offset)
{
	const uint8_t *bytes = data;
	uint32_t hash = 2166136261U;
	for (size_t i = 0; i < length; i++) 
	{
		uint8_t value = i >= checksum_offset && i < checksum_offset + sizeof(uint32_t) ? 0 : bytes[i];
		hash = (hash ^ value) * 16777619U;
	}
	return hash;
}

static int BufferIsZero(const uint8_t *buffer, size_t length)
{
	for (size_t i = 0; i < length; i++) 
	{
		if (buffer[i]) 
		{
			return 0;
		}
	}
	return 1;
}

static int BufferIsValid(const void *buffer, uint64_t length)
{
	if (!buffer || !__builtin_cheri_tag_get(buffer)) 
	{
		return 0;
	}
	uint64_t address = __builtin_cheri_address_get(buffer);
	uint64_t base = __builtin_cheri_base_get(buffer);
	uint64_t bound = __builtin_cheri_length_get(buffer);
	return address >= base && address - base <= bound && length <= bound - (address - base);
}

static int DiskTransferChunk(uint32_t command, uint64_t lba, uint64_t sectors, void *buffer)
{
	if (sectors == 0) 
	{
		return SPICE_FS_OK;
	}
	disk_request->command = command;
	disk_request->offset = lba * SPICE_FS_SECTOR_SIZE;
	disk_request->length = sectors * SPICE_FS_SECTOR_SIZE;
	/* Large odd-sector transfers need rounded CHERI bounds. Keep the
	 * allocation's authority; DMA still transfers exactly request->length. */
	void *__capability disk_buffer = __builtin_cheri_bounds_set(buffer, disk_request->length);

	if (!__builtin_cheri_tag_get(disk_buffer)) 
	{
		return SPICE_FS_EINVAL;
	}
	disk_request->data = disk_buffer;
	int result = (virtio->DoIO)(disk_request);
	if (result != VIRTIO_DEVICE_OK || disk_request->actual != disk_request->length) 
	{
		PrintResult("SpiceFS: block request failed: ", result);
		PrintResult("SpiceFS: block actual: ", (int)disk_request->actual);
		return result == VIRTIO_DEVICE_ENOTSUP ? SPICE_FS_ENOTSUP : SPICE_FS_EIO;
	}
	return SPICE_FS_OK;
}

/* Files can exceed one block request. Keep each DMA descriptor within the
 * driver's existing 1 MiB limit and retain exact sector-aligned bounds. */
static int DiskTransfer(uint32_t command, uint64_t lba, uint64_t sectors, void *buffer)
{
	const uint64_t max_sectors = (1024U * 1024U) / SPICE_FS_SECTOR_SIZE;
	uint8_t *bytes = buffer;
	while(sectors)
	{
		uint64_t count = sectors < max_sectors ? sectors : max_sectors;
		int result = DiskTransferChunk(command,lba,count,bytes);

		if(result != SPICE_FS_OK)return result;

		lba += count;
		sectors -= count;
		bytes += count * SPICE_FS_SECTOR_SIZE;
	}
	return SPICE_FS_OK;
}

static int FlushDisk(void)
{
	disk_request->command = VIRTIO_BLK_CMD_FLUSH;
	disk_request->offset = 0;
	disk_request->length = 0;
	disk_request->data = 0;
	int result = (virtio->DoIO)(disk_request);
	return result == VIRTIO_DEVICE_OK ? SPICE_FS_OK : (result == VIRTIO_DEVICE_ENOTSUP ? SPICE_FS_ENOTSUP : SPICE_FS_EIO);
}

static int ReadSectors(uint64_t lba, uint64_t count, void *buffer)
{
	return DiskTransfer(VIRTIO_BLK_CMD_READ, lba, count, buffer);
}

static int WriteSectors(uint64_t lba, uint64_t count, const void *buffer)
{
	return DiskTransfer(VIRTIO_BLK_CMD_WRITE, lba, count, (void *)buffer);
}

static int MetadataPolicyValid(const SpiceFSMetadata_t *metadata)
{
	if (metadata->allowed_user_count > SPICE_FS_MAX_ACL_ENTRIES ||
		metadata->pending_app_request_count > SPICE_FS_MAX_ACL_ENTRIES ||
		metadata->allowed_application_count > SPICE_FS_MAX_ACL_ENTRIES ||
		metadata->denied_application_count > SPICE_FS_MAX_ACL_ENTRIES)
	{
		return 0;
	}
	for (uint8_t i = 0; i < metadata->allowed_user_count; i++) 
	{
		if (metadata->allowed_users[i].permissions & ~SPICE_FS_PERM_ALL)
		{
			return 0;
		}
	}
	if (metadata->group_permissions & ~SPICE_FS_PERM_ALL)
	{
		return 0;
	}
	for (uint8_t i = 0; i < metadata->pending_app_request_count; i++) 
	{
		if (metadata->pending_app_requests[i].requested_permissions & ~SPICE_FS_PERM_ALL)
		{
			return 0;
		}
	}
	for (uint8_t i = 0; i < metadata->allowed_application_count; i++) 
	{
		if (metadata->allowed_applications[i].permissions &
			~SPICE_FS_PERM_ALL ||
			metadata->allowed_applications[i].inherit_to_children > 1) 
		{
			return 0;
		}
	}
	for (uint8_t i = 0; i < metadata->denied_application_count; i++) 
	{
		if (metadata->deny_applications[i].permissions &
			~SPICE_FS_PERM_ALL ||
			metadata->deny_applications[i].inherit_to_children > 1) 
		{
			return 0;
		}
	}
	return 1;
}

static int MetadataIndex(const SpiceFSOnDiskEntry_t *entry)
{
	if (entry < directory->entries || entry >= directory->entries + entry_capacity)
	{
		return -1;
	}
	return (int)(entry - directory->entries);
}

static void RememberMetadata(const SpiceFSOnDiskEntry_t *entry, const SpiceFSMetadata_t *metadata)
{
	int index = MetadataIndex(entry);
	if (index < 0) 
	{
		return;
	}
	metadata_cache[index] = *metadata;
	metadata_lba_cache[index] = entry->reserved;
	metadata_ready[index] = 1;
}

static int LoadMetadata(const SpiceFSOnDiskEntry_t *entry, SpiceFSMetadata_t *metadata)
{
	int index = MetadataIndex(entry);
	if (index >= 0 && metadata_ready[index] && metadata_lba_cache[index] == entry->reserved) 
	{
		*metadata = metadata_cache[index];
		return SPICE_FS_OK;
	}
	if (!entry->reserved) 
	{
		/* An entry without a metadata sector has no owner and no grants.
		 * It must never match owner_id 0 (the kernel/idle identity). */
		ClearBytes(metadata, sizeof(*metadata));
		metadata->owner_id = UINT64_MAX;
		CopyBytes(metadata->name, entry->name, sizeof(metadata->name));
		RememberMetadata(entry, metadata);
		return SPICE_FS_OK;
	}
	if (entry->reserved < superblock.data_start_lba || (uint64_t)entry->reserved + SPICE_FS_METADATA_SECTORS > disk_sector_count)
	{
		return SPICE_FS_EIO;
	}
	SpiceFSOnDiskMetadata_t sector;
	if (ReadSectors(entry->reserved, SPICE_FS_METADATA_SECTORS, &sector) != SPICE_FS_OK)
	{
		return SPICE_FS_EIO;
	}
	static const char expected_magic[8] = { 'S', 'A', 'S', 'M', 'E', 'T', '1', 0 };
	if (!BytesEqual(sector.magic, expected_magic, sizeof(expected_magic)) ||
		sector.version != SPICE_FS_METADATA_VERSION ||
		sector.checksum != Checksum(&sector, sizeof(sector),
			offsetof(SpiceFSOnDiskMetadata_t, checksum)) ||
		!MetadataPolicyValid(&sector.metadata) ||
		!NamesMatch(sector.metadata.name, entry->name)) 
	{
		return SPICE_FS_EIO;
	}
	*metadata = sector.metadata;
	RememberMetadata(entry, metadata);
	return SPICE_FS_OK;
}

static int StoreMetadata(uint32_t lba, const SpiceFSMetadata_t *metadata)
{
	if (lba < superblock.data_start_lba || (uint64_t)lba + SPICE_FS_METADATA_SECTORS > disk_sector_count || !MetadataPolicyValid(metadata))
	{
		return SPICE_FS_EINVAL;
	}
	SpiceFSOnDiskMetadata_t sector;
	ClearBytes(&sector, sizeof(sector));
	static const char magic[8] = { 'S', 'A', 'S', 'M', 'E', 'T', '1', 0 };
	CopyBytes(sector.magic, magic, sizeof(magic));
	sector.version = SPICE_FS_METADATA_VERSION;
	sector.metadata = *metadata;
	sector.checksum = Checksum(&sector, sizeof(sector), offsetof(SpiceFSOnDiskMetadata_t, checksum));

	if (WriteSectors(lba, SPICE_FS_METADATA_SECTORS, &sector) != SPICE_FS_OK || FlushDisk() != SPICE_FS_OK)
	{
		return SPICE_FS_EIO;
	}
	for (uint32_t index = 0; index < entry_capacity; index++) 
	{
		if ((directory->entries[index].flags & SPICE_FS_FLAG_USED) && directory->entries[index].reserved == lba)
		{
			metadata_cache[index] = *metadata;
			metadata_lba_cache[index] = lba;
			metadata_ready[index] = 1;
		}
	}
	return SPICE_FS_OK;
}

static int DirectoryRegionOverlap(uint64_t,uint64_t);
static int MetadataOverlaps(uint32_t metadata_lba, uint64_t start, uint64_t count)
{
	return metadata_lba && count && metadata_lba < start + count &&
		start < (uint64_t)metadata_lba + SPICE_FS_METADATA_SECTORS;
}

static int DirectoryValid(const SpiceFSOnDiskDirectory_t *candidate)
{
	static const char expected_magic[8] = { 'S', 'A', 'S', 'D', 'I', 'R', '1', 0 };
	if (!BytesEqual(candidate->magic, expected_magic, sizeof(expected_magic)) ||
		candidate->version != superblock.version ||
		candidate->checksum != Checksum(candidate, superblock.directory_sectors*SPICE_FS_SECTOR_SIZE,
			offsetof(SpiceFSOnDiskDirectory_t, checksum))) 
	{
		return 0;
	}
	for (uint32_t i = 0; i < entry_capacity; i++) 
	{
		const SpiceFSOnDiskEntry_t *entry = &candidate->entries[i];
		if (!(entry->flags & SPICE_FS_FLAG_USED))
		{
			continue;
		}
		if ((entry->flags != SPICE_FS_FLAG_USED &&
			entry->flags != (SPICE_FS_FLAG_USED | SPICE_FS_FLAG_DIRECTORY)) ||
			!ValidName(entry->name) || entry->size>disk_sector_count*512) 
		{
			return 0;
		}
		if ((entry->flags & SPICE_FS_FLAG_DIRECTORY) && (entry->size != 0 || entry->start_lba != 0))
		{
			return 0;
		}
		uint64_t sectors = (entry->size + SPICE_FS_SECTOR_SIZE - 1) / SPICE_FS_SECTOR_SIZE;
		if (DirectoryRegionOverlap(entry->start_lba,sectors) ||
			(entry->reserved && DirectoryRegionOverlap(entry->reserved, SPICE_FS_METADATA_SECTORS)) ||
			(!sectors && entry->start_lba != 0) ||
			(sectors && (entry->start_lba < superblock.data_start_lba ||
				entry->start_lba > disk_sector_count ||
				sectors > disk_sector_count - entry->start_lba))) 
		{
			return 0;
		}
		if (entry->reserved &&
			(entry->reserved < superblock.data_start_lba ||
			(uint64_t)entry->reserved + SPICE_FS_METADATA_SECTORS > disk_sector_count ||
			MetadataOverlaps(entry->reserved, entry->start_lba, sectors)))
		{
			return 0;
		}
		size_t path_length = 0;
		while (entry->name[path_length]) 
		{
			path_length++;
		}
		for (size_t separator = 0; separator < path_length; separator++) 
		{
			if (entry->name[separator] != '/') 
			{
				continue;
			}
			char parent[SPICE_FS_MAX_PATH + 1];
			CopyBytes(parent, entry->name, separator);
			parent[separator] = '\0';
			int parent_index = -1;
			for (uint32_t k = 0; k < entry_capacity; k++) 
			{
				if ((candidate->entries[k].flags &
					(SPICE_FS_FLAG_USED | SPICE_FS_FLAG_DIRECTORY)) ==
					(SPICE_FS_FLAG_USED | SPICE_FS_FLAG_DIRECTORY) &&
					NamesMatch(candidate->entries[k].name, parent)) 
				{
					parent_index = (int)k;
					break;
				}
			}
			if (parent_index < 0) 
			{
				return 0;
			}
		}
		for (uint32_t j = 0; j < i; j++) 
		{
			const SpiceFSOnDiskEntry_t *other = &candidate->entries[j];
			if (!(other->flags & SPICE_FS_FLAG_USED))
			{
				continue;
			}
			if (NamesMatch(entry->name, other->name)) 
			{
				return 0;
			}
			uint64_t other_sectors = (other->size + SPICE_FS_SECTOR_SIZE - 1) / SPICE_FS_SECTOR_SIZE;
			if ((other->reserved && MetadataOverlaps(entry->reserved, other->reserved, SPICE_FS_METADATA_SECTORS)) ||
				MetadataOverlaps(entry->reserved, other->start_lba, other_sectors) ||
				MetadataOverlaps(other->reserved, entry->start_lba, sectors))
			{
				return 0;
			}
			if (sectors && other_sectors &&
				entry->start_lba < other->start_lba + other_sectors &&
				other->start_lba < entry->start_lba + sectors) {
				return 0;
			}
		}
	}
	return 1;
}

static int SuperblockValid(const SpiceFSOnDiskSuperblock_t *candidate)
{
	static const char magic[8] = {'S','A','S','O','S','F','S',0};
	uint64_t n = candidate->directory_sectors,a = candidate->directory0_lba,b = candidate->directory1_lba;
	int legacy = candidate->version == 2 && a==1 &&
		((b == 13 && n == 12 && candidate->data_start_lba == 25)||(b == 7 && n == 6 && candidate->data_start_lba == 13));
	int dynamic = candidate->version == 3 && n && n <= SIZE_MAX / 512 &&
		a >= 1 && b >= 1 && a < disk_sector_count && b < disk_sector_count &&
		n <= disk_sector_count - a && n <= disk_sector_count - b &&
		(a + n <= b||b + n <= a) && candidate->data_start_lba >= 13 && candidate->data_start_lba < disk_sector_count;
	return BytesEqual(candidate->magic,magic,8) && (legacy||dynamic) &&
		candidate->sector_size == 512 && candidate->sector_count == disk_sector_count &&
		candidate->checksum == Checksum(candidate,sizeof(*candidate),offsetof(SpiceFSOnDiskSuperblock_t,checksum));
}

static uint32_t PathHash(const char *s)
{
	uint32_t h = 2166136261u;
	while(*s)
	{
		h ^= (uint8_t)*s++;
		h *= 16777619u;
	}

	return h;
}

static void RebuildIndex(void)
{
	ClearBytes(path_index,(size_t)index_capacity * sizeof(*path_index));
	for(uint32_t i = 0;i < entry_capacity;i++)
		if(directory->entries[i].flags&SPICE_FS_FLAG_USED)
		{
			uint32_t bucket = PathHash(directory->entries[i].name)&(index_capacity - 1);
			while(path_index[bucket])
				bucket = (bucket+1)&(index_capacity - 1);
			path_index[bucket] = i + 1;
		}
}

static int AllocateDirectoryBuffers(void)
{
	if(superblock.directory_sectors > SIZE_MAX / 512)return SPICE_FS_ENOSPC;

	directory_bytes = (size_t)superblock.directory_sectors * 512;
	size_t capacity = (directory_bytes - sizeof(SpiceFSOnDiskDirectory_t)) / sizeof(SpiceFSOnDiskEntry_t);

	if(!capacity||capacity > INT32_MAX / 2) return SPICE_FS_ENOSPC;

	entry_capacity = (uint32_t)capacity;
	index_capacity = 1;
	while(index_capacity < entry_capacity * 2) index_capacity *= 2;
	directory_candidates[0] = AllocVec(directory_bytes,MEMF_CLEAR);
	directory_candidates[1] = AllocVec(directory_bytes,MEMF_CLEAR);
	metadata_cache = AllocVec((size_t)entry_capacity * sizeof(*metadata_cache),MEMF_CLEAR);
	metadata_lba_cache = AllocVec((size_t)entry_capacity * sizeof(*metadata_lba_cache),MEMF_CLEAR);
	metadata_ready = AllocVec(entry_capacity,MEMF_CLEAR);
	path_index = AllocVec((size_t)index_capacity*sizeof(*path_index),MEMF_CLEAR);

	return directory_candidates[0] && directory_candidates[1] && metadata_cache && metadata_lba_cache && metadata_ready && path_index ? SPICE_FS_OK : SPICE_FS_ENOSPC;
}

static int DirectoryRegionOverlap(uint64_t start,uint64_t count)
{
	if(!count)return 0;
	return (start < superblock.directory0_lba + superblock.directory_sectors && superblock.directory0_lba < start + count)||
		(start < superblock.directory1_lba + superblock.directory_sectors && superblock.directory1_lba < start + count);
}

static void InitializeDirectory(SpiceFSOnDiskDirectory_t *target, uint64_t generation)
{
	static const char magic[8] = { 'S', 'A', 'S', 'D', 'I', 'R', '1', 0 };
	ClearBytes(target, directory_bytes);
	CopyBytes(target->magic, magic, sizeof(magic));
	target->generation = generation;
	target->version    = superblock.version;
	target->checksum   = Checksum(target, directory_bytes, offsetof(SpiceFSOnDiskDirectory_t, checksum));
}

static int FormatDisk(void)
{
	static const char magic[8] = { 'S', 'A', 'S', 'O', 'S', 'F', 'S', 0 };
	ClearBytes(&superblock, sizeof(superblock));
	CopyBytes(superblock.magic, magic, sizeof(magic));
	superblock.version           = 3;
	superblock.sector_size       = SPICE_FS_SECTOR_SIZE;
	superblock.sector_count      = disk_sector_count;
	superblock.directory0_lba    = SPICE_FS_DIRECTORY0_LBA;
	superblock.directory1_lba    = SPICE_FS_DIRECTORY1_LBA;
	superblock.directory_sectors = SPICE_FS_DIRECTORY_SECTORS;
	superblock.data_start_lba    = SPICE_FS_DATA_START;
	superblock.checksum          = Checksum(&superblock, sizeof(superblock), offsetof(SpiceFSOnDiskSuperblock_t, checksum));

	if(AllocateDirectoryBuffers() != SPICE_FS_OK)return SPICE_FS_ENOSPC;

	directory = directory_candidates[0];
	InitializeDirectory(directory, 1);
	int result = WriteSectors(SPICE_FS_DIRECTORY0_LBA, SPICE_FS_DIRECTORY_SECTORS, directory);

	if (result != SPICE_FS_OK)
	{
		PrintResult("SpiceFS: directory 0 write failed: ", result);
		return result;
	}

	directory = directory_candidates[1];
	InitializeDirectory(directory, 2);
	result = WriteSectors(SPICE_FS_DIRECTORY1_LBA, SPICE_FS_DIRECTORY_SECTORS, directory);

	if (result != SPICE_FS_OK || FlushDisk() != SPICE_FS_OK)
	{
		PrintResult("SpiceFS: directory 1 write failed: ", result);
		return SPICE_FS_EIO;
	}
	result = WriteSectors(0, 1, &superblock);
	if (result != SPICE_FS_OK || FlushDisk() != SPICE_FS_OK)
	{
		PrintResult("SpiceFS: superblock write failed: ", result);
		return SPICE_FS_EIO;
	}
	active_directory = 1;
	RebuildIndex();
	return SPICE_FS_OK;
}

static int MountFilesystem(void)
{
	disk_sector_count = virtio->GetCapacity(disk_request);
	if (disk_sector_count>UINT64_MAX/512 || disk_sector_count <= SPICE_FS_DATA_START || virtio->GetBlockSize(disk_request) != SPICE_FS_SECTOR_SIZE)
	{
		PrintResult("SpiceFS: invalid disk sector count: ", (int)disk_sector_count);
		PrintResult("SpiceFS: disk block size: ", (int)virtio->GetBlockSize(disk_request));
		return SPICE_FS_EIO;
	}

	int result = ReadSectors(0, 1, sector_buffer);
	if (result != SPICE_FS_OK)
	{
		return result;
	}
	CopyBytes(&superblock, sector_buffer, sizeof(superblock));
	if (!SuperblockValid(&superblock)) 
	{
		if (!BufferIsZero(sector_buffer, sizeof(sector_buffer))) 
		{
			uart_puts("SpiceFS: sector 0 is not blank or valid v2\r\n");
			return SPICE_FS_EIO;
		}
		int result = FormatDisk();
		if (result == SPICE_FS_OK)
		{
			uart_puts("SpiceFS: formatted blank disk\r\n");
		}
		return result;
	}

	if(AllocateDirectoryBuffers()!=SPICE_FS_OK)return SPICE_FS_ENOSPC;
	result = ReadSectors(superblock.directory0_lba, superblock.directory_sectors, directory_candidates[0]);

	if (result != SPICE_FS_OK)
	{
		return result;
	}
	result = ReadSectors(superblock.directory1_lba, superblock.directory_sectors, directory_candidates[1]);
	if (result != SPICE_FS_OK)
	{
		return result;
	}
	SpiceFSOnDiskDirectory_t *first = directory_candidates[0];
	SpiceFSOnDiskDirectory_t *second = directory_candidates[1];
	int first_valid = DirectoryValid(first);
	int second_valid = DirectoryValid(second);
	if (!first_valid && !second_valid) 
	{
		return SPICE_FS_EIO;
	}
	if (second_valid && (!first_valid || (int64_t)(second->generation - first->generation) > 0)) 
	{
		directory = second;
		active_directory = 1;
	} 
	else 
	{
		directory = first;
		active_directory = 0;
	}
	RebuildIndex();
	return SPICE_FS_OK;
}

static int FindEntry(const char *name)
{
	uint32_t bucket = PathHash(name)&(index_capacity-1);
	while(path_index[bucket])
	{
		uint32_t i = path_index[bucket]-1;

		if(NamesMatch(directory->entries[i].name,name))return (int)i;

		bucket = (bucket+1)&(index_capacity-1);
	}
	return -1;
}

static int ParentPath(const char *path, char *parent)
{
	size_t length = 0;
	while (path[length]) 
	{
		length++;
	}
	size_t separator = length;
	while (separator > 0 && path[separator - 1] != '/') 
	{
		separator--;
	}
	if (separator == 0) 
	{
		parent[0] = '\0';
		return 1;
	}
	size_t parent_length = separator - 1;
	for (size_t i = 0; i < parent_length; i++) 
	{
		parent[i] = path[i];
	}
	parent[parent_length] = '\0';
	return 1;
}

static int ParentExists(const char *path)
{
	char parent[SPICE_FS_MAX_PATH + 1];
	ParentPath(path, parent);
	if (parent[0] == '\0') {
		return 1;
	}
	int index = FindEntry(parent);
	return index >= 0 &&
		(directory->entries[index].flags &
			(SPICE_FS_FLAG_USED | SPICE_FS_FLAG_DIRECTORY)) ==
			(SPICE_FS_FLAG_USED | SPICE_FS_FLAG_DIRECTORY);
}

#include "consent.inc"

static int CheckPermission(const SpiceFSOnDiskEntry_t *entry, uint64_t user_id, uint64_t group_id, uint64_t application_id, uint8_t permission)
{
	SpiceFSMetadata_t metadata;
	int result = LoadMetadata(entry, &metadata);
	if (result != SPICE_FS_OK)
	{
		return result;
	}
	bool managed = (application_id & NOTIFICATION_MANAGED_BIT) != 0;
	if (!managed && user_id == metadata.owner_id)
	{
		return SPICE_FS_OK;
	}
	if (application_id) 
	{
		for (uint8_t i = 0; i < metadata.denied_application_count; i++) 
		{
			SpiceFSApplicationPermission_t *deny = &metadata.deny_applications[i];
			if (deny->app_id == application_id && ApplicationPermission(deny, permission))
			{
				return SPICE_FS_EACCES;
			}
		}
	}
	if (managed)
	{
		for (uint8_t i = 0; i < metadata.allowed_application_count; i++)
		{
			SpiceFSApplicationPermission_t *allow = &metadata.allowed_applications[i];
			if (allow->app_id == application_id && ApplicationPermission(allow, permission))
				return SPICE_FS_OK;
		}
		return QueueConsent(entry, &metadata, permission);
	}
	for (uint8_t i = 0; i < metadata.allowed_user_count; i++) 
	{
		if (metadata.allowed_users[i].user_id == user_id && (metadata.allowed_users[i].permissions & permission)) 
		{
			return SPICE_FS_OK;
		}
	}
	if (group_id && group_id == metadata.group_id && (metadata.group_permissions & permission)) 
	{
		return SPICE_FS_OK;
	}
	if (application_id) 
	{
		for (uint8_t i = 0; i < metadata.allowed_application_count; i++) 
		{
			SpiceFSApplicationPermission_t *allow = &metadata.allowed_applications[i];
			if (allow->app_id == application_id && (allow->permissions & permission)) 
			{
				return SPICE_FS_OK;
			}
		}
	}
	return SPICE_FS_EACCES;
}

static int CheckParentPermission(const SpiceFSRequest_t *request, const char *path, uint8_t permission)
{
	char parent[SPICE_FS_MAX_PATH + 1];
	ParentPath(path, parent);
	if (!parent[0]) 
	{
		return SPICE_FS_OK;
	}
	int index = FindEntry(parent);
	if (index < 0 || !(directory->entries[index].flags & SPICE_FS_FLAG_DIRECTORY))
	{
		return SPICE_FS_ENOENT;
	}
	return CheckPermission(&directory->entries[index], current_credentials.user_id,
		current_credentials.group_id, current_credentials.application_id, permission);
}

static int InitializeMetadata(const SpiceFSRequest_t *request, uint32_t metadata_lba, SpiceFSMetadata_t *metadata)
{
	ClearBytes(metadata, sizeof(*metadata));
	metadata->object_id = ((directory->generation + 1) << 32) | metadata_lba;
	metadata->owner_id = current_credentials.user_id;
	metadata->group_id = current_credentials.group_id;
	CopyBytes(metadata->name, request->name, sizeof(metadata->name));
	char parent[SPICE_FS_MAX_PATH + 1];
	ParentPath(request->name, parent);
	if (!parent[0]) 
	{
		return SPICE_FS_OK;
	}
	int parent_index = FindEntry(parent);
	if (parent_index < 0) 
	{
		return SPICE_FS_ENOENT;
	}
	SpiceFSMetadata_t parent_metadata;
	int result = LoadMetadata(&directory->entries[parent_index], &parent_metadata);
	if (result != SPICE_FS_OK)
	{
		return result;
	}
	for (uint8_t i = 0; i < parent_metadata.allowed_application_count; i++) 
	{
		if (parent_metadata.allowed_applications[i].inherit_to_children) 
		{
			metadata->allowed_applications[ metadata->allowed_application_count++] = parent_metadata.allowed_applications[i];
		}
	}
	for (uint8_t i = 0; i < parent_metadata.denied_application_count; i++) 
	{
		if (parent_metadata.deny_applications[i].inherit_to_children) 
		{
			metadata->deny_applications[metadata->denied_application_count++] = parent_metadata.deny_applications[i];
		}
	}
	return SPICE_FS_OK;
}

static int IsDirectChild(const char *path, const char *parent, char *child_name)
{
	size_t parent_length = 0;
	while (parent[parent_length]) 
	{
		parent_length++;
	}
	const char *child = path;
	if (parent_length) 
	{
		for (size_t i = 0; i < parent_length; i++) 
		{
			if (path[i] != parent[i]) 
			{
				return 0;
			}
		}
		if (path[parent_length] != '/') 
		{
			return 0;
		}
		child = path + parent_length + 1;
	}
	if (!child[0]) 
	{
		return 0;
	}
	size_t length = 0;
	while (child[length] && child[length] != '/') 
	{
		child_name[length] = child[length];
		length++;
	}
	if (child[length] != '\0') 
	{
		return 0;
	}
	child_name[length] = '\0';
	return 1;
}

static int GrowDirectory(void);
static int FindFreeEntry(void)
{
	unsigned capacity = entry_capacity;
	for (uint32_t i = 0; i < capacity; i++) 
	{
		if (!(directory->entries[i].flags & SPICE_FS_FLAG_USED))
		{
			return (int)i;
		}
	}
	uint32_t old_capacity = entry_capacity;
	if(GrowDirectory() == SPICE_FS_OK) return (int)old_capacity;

	return -1;
}

static int FindExtent(uint64_t sectors,int ignored_entry,uint32_t metadata_lba,uint64_t *start_lba);
static int FindMetadataSector(int ignored_entry,uint32_t *metadata_lba)
{
	(void)ignored_entry;

	/* Jump over live extents rather than rescanning every occupied sector.
	 * Existing payloads remain live until their catalog replacement commits. */

	uint64_t candidate;
	int result = FindExtent(SPICE_FS_METADATA_SECTORS, -1, 0, &candidate);

	if(result) return result;
	if(candidate > UINT32_MAX) return SPICE_FS_ENOSPC;

	*metadata_lba = (uint32_t)candidate;

	return SPICE_FS_OK;
}

static int FindExtent(uint64_t sectors, int ignored_entry, uint32_t metadata_lba, uint64_t *start_lba)
{
	if (sectors == 0) 
	{
		*start_lba = 0;
		return SPICE_FS_OK;
	}
	uint64_t candidate = superblock.data_start_lba;
	while (candidate <= disk_sector_count && sectors <= disk_sector_count - candidate) 
	{
		int overlap = 0;
		if(DirectoryRegionOverlap(candidate,sectors))
		{
			if(candidate < superblock.directory0_lba + superblock.directory_sectors && superblock.directory0_lba < candidate + sectors)
				candidate = superblock.directory0_lba + superblock.directory_sectors;
			else candidate = superblock.directory1_lba + superblock.directory_sectors;
			continue;
		}
		for (uint32_t i = 0; i < entry_capacity; i++) 
		{
			const SpiceFSOnDiskEntry_t *entry = &directory->entries[i];
			if (!(entry->flags & SPICE_FS_FLAG_USED))
			{
				continue;
			}
			if (MetadataOverlaps(entry->reserved, candidate, sectors))
			{
				candidate = (uint64_t)entry->reserved + SPICE_FS_METADATA_SECTORS;
				overlap = 1;
				break;
			}
			if ((int)i == ignored_entry || entry->size == 0) 
			{
				continue;
			}
			uint64_t occupied = (entry->size + SPICE_FS_SECTOR_SIZE - 1) / SPICE_FS_SECTOR_SIZE;
			if (candidate < entry->start_lba + occupied && entry->start_lba < candidate + sectors) 
			{
				candidate = entry->start_lba + occupied;
				overlap = 1;
				break;
			}
		}
		if (!overlap && MetadataOverlaps(metadata_lba, candidate, sectors))
		{
			candidate = (uint64_t)metadata_lba + SPICE_FS_METADATA_SECTORS;
			overlap = 1;
		}
		if (!overlap) 
		{
			*start_lba = candidate;
			return SPICE_FS_OK;
		}
	}
	return SPICE_FS_ENOSPC;
}

static int GrowDirectory(void)
{
	if(superblock.directory_sectors > disk_sector_count / 4)return SPICE_FS_ENOSPC;

	uint64_t sectors = superblock.directory_sectors * 2,start;
	int result = FindExtent(sectors*2,-1,0,&start);

	if(result)return result;

	SpiceFSOnDiskSuperblock_t old_super = superblock;
	SpiceFSOnDiskDirectory_t *old[2] = {
		directory_candidates[0],
		directory_candidates[1]
	},*old_directory = directory;

	SpiceFSMetadata_t *old_meta = metadata_cache;
	uint32_t *old_lba = metadata_lba_cache,*old_index = path_index;
	uint8_t *old_ready = metadata_ready;
	uint32_t old_capacity = entry_capacity,old_index_capacity = index_capacity;
	size_t old_bytes = directory_bytes;
	superblock.version           = 3;
	superblock.directory0_lba    = start;
	superblock.directory1_lba    = start + sectors;
	superblock.directory_sectors = sectors;
	result = AllocateDirectoryBuffers();

	if(!result)
	{
		for(unsigned i = 0;i < 2;i++)
		{
			InitializeDirectory(directory_candidates[i],old_directory->generation+1+i);
			CopyBytes(directory_candidates[i]->entries,old_directory->entries,(size_t)old_capacity * sizeof(*old_directory->entries));
			directory_candidates[i]->checksum = Checksum(directory_candidates[i],directory_bytes,20);
			result = WriteSectors(start+i*sectors,sectors,directory_candidates[i]);

			if(result)break;
		}
		if(!result)result = FlushDisk();
		if(!result)
		{
			superblock.checksum = Checksum(&superblock,sizeof(superblock),offsetof(SpiceFSOnDiskSuperblock_t,checksum));
			result = WriteSectors(0,1,&superblock);

			if(!result)result = FlushDisk();
			if(result) mount_result = SPICE_FS_EIO; /* Ambiguous publication: fail closed. */
		}
	}
	if(result)
	{
		for(unsigned i = 0;i < 2;i++)
			if(directory_candidates[i]) FreeVec(directory_candidates[i]);

		if(metadata_cache) FreeVec(metadata_cache);
		if(metadata_lba_cache) FreeVec(metadata_lba_cache);
		if(metadata_ready) FreeVec(metadata_ready);
		if(path_index) FreeVec(path_index);

		superblock = old_super;
		directory_candidates[0] = old[0];
		directory_candidates[1] = old[1];
		directory = old_directory;
		metadata_cache = old_meta;
		metadata_lba_cache = old_lba;
		metadata_ready = old_ready;
		path_index = old_index;
		entry_capacity = old_capacity;
		index_capacity = old_index_capacity;
		directory_bytes = old_bytes;

		return result;
	}
	directory = directory_candidates[1];
	active_directory = 1;
	CopyBytes(metadata_cache,old_meta,(size_t)old_capacity*sizeof(*old_meta));
	CopyBytes(metadata_lba_cache,old_lba,(size_t)old_capacity*sizeof(*old_lba));
	CopyBytes(metadata_ready,old_ready,old_capacity);RebuildIndex();
	FreeVec(old[0]);
	FreeVec(old[1]);
	FreeVec(old_meta);
	FreeVec(old_lba);
	FreeVec(old_ready);
	FreeVec(old_index);

	return SPICE_FS_OK;
}

static int CommitDirectory(SpiceFSOnDiskDirectory_t *updated)
{
	updated->generation = directory->generation + 1;
	updated->checksum = 0;
	updated->checksum = Checksum(updated, superblock.directory_sectors*SPICE_FS_SECTOR_SIZE, offsetof(SpiceFSOnDiskDirectory_t, checksum));
	uint32_t next_copy = active_directory ^ 1U;
	uint64_t lba = next_copy == 0 ? superblock.directory0_lba : superblock.directory1_lba;
	int result = WriteSectors(lba, superblock.directory_sectors, updated);

	if (result != SPICE_FS_OK)
	{
		return result;
	}
	result = FlushDisk();
	if (result != SPICE_FS_OK)
	{
		return result;
	}
	directory = updated;
	RebuildIndex();
	active_directory = next_copy;
	for (uint32_t index = 0; index < entry_capacity; index++) 
	{
		if (!metadata_ready[index] || !(directory->entries[index].flags & SPICE_FS_FLAG_USED) ||
			directory->entries[index].reserved != metadata_lba_cache[index]) 
		{
			metadata_ready[index] = 0;
		}
	}
	return SPICE_FS_OK;
}

static int WriteFile(SpiceFSRequest_t *request)
{
	if (!ValidName(request->name) || request->length>disk_sector_count*512 ||
	(request->length && (!BufferIsValid(request->buffer, request->length)||!(__builtin_cheri_perms_get(request->buffer)&__CHERI_CAP_PERMISSION_PERMIT_LOAD__)))) 
	{
		return SPICE_FS_EINVAL;
	}
	if (!ParentExists(request->name)) 
	{
		return SPICE_FS_ENOENT;
	}
	int entry_index = FindEntry(request->name);
	int result;
	if (entry_index >= 0 && (directory->entries[entry_index].flags & SPICE_FS_FLAG_DIRECTORY))
	{
		return SPICE_FS_EINVAL;
	}
	if (entry_index >= 0) 
	{
		int permission = CheckPermission(&directory->entries[entry_index],
			current_credentials.user_id, current_credentials.group_id,
			current_credentials.application_id,
			SPICE_FS_PERM_UPDATE);
		if (permission != SPICE_FS_OK)
		{
			return permission;
		}
	} 
	else 
	{
		int permission = CheckParentPermission(request, request->name, SPICE_FS_PERM_CREATE);
		if (permission != SPICE_FS_OK)
		{
			return permission;
	}
	if (entry_index < 0) 
	{
		entry_index = FindFreeEntry();
		if (entry_index < 0) 
		{
			return SPICE_FS_ENOSPC;
		}
	}
	}
	uint32_t metadata_lba = directory->entries[entry_index].reserved;
	if (!metadata_lba) 
	{
		result = FindMetadataSector(entry_index, &metadata_lba);
		if (result != SPICE_FS_OK)
		{
			return result;
		}
	}
	SpiceFSMetadata_t metadata;
	if (FindEntry(request->name) >= 0) 
	{
		result = LoadMetadata(&directory->entries[entry_index], &metadata);
	} 
	else 
	{
		result = InitializeMetadata(request, metadata_lba, &metadata);
	}
	if (result != SPICE_FS_OK)
	{
		return result;
	}

	uint64_t sectors = (request->length + SPICE_FS_SECTOR_SIZE - 1) / SPICE_FS_SECTOR_SIZE;
	uint64_t start_lba;
	result = FindExtent(sectors, -1, metadata_lba, &start_lba);
	if (result != SPICE_FS_OK)
	{
		return result;
	}
	if (sectors) 
	{
		if(!IOBuffer())return SPICE_FS_ENOSPC;
		for(uint64_t done = 0;done < sectors;)
		{
			uint64_t count = sectors - done;

			if(count > FS_IO_BYTES / 512) count = FS_IO_BYTES / 512;

			ClearBytes(data_buffer,count * 512);
			uint64_t bytes = request->length - done * 512;

			if(bytes > count * 512) bytes = count * 512;

			CopyBytes(data_buffer,(const uint8_t *)request->buffer + done * 512,bytes);
			result = WriteSectors(start_lba+done,count,data_buffer);

			if(result)return result;

			done += count;
		}
		if(FlushDisk() != SPICE_FS_OK)return SPICE_FS_EIO;
	}
	result = StoreMetadata(metadata_lba, &metadata);
	if (result != SPICE_FS_OK)
	{
		return result;
	}

	SpiceFSOnDiskDirectory_t *updated=directory_candidates[active_directory^1];
	CopyBytes(updated,directory,directory_bytes);
	SpiceFSOnDiskEntry_t *entry = &updated->entries[entry_index];
	ClearBytes(entry, sizeof(*entry));
	CopyBytes(entry->name, request->name, sizeof(entry->name));
	entry->start_lba = start_lba;
	entry->size = request->length;
	entry->flags = SPICE_FS_FLAG_USED;
	entry->reserved = metadata_lba;
	result = CommitDirectory(updated);
	if (result == SPICE_FS_OK)
	{
		request->actual = request->length;
	}
	return result;
}

static int ReadFile(SpiceFSRequest_t *request)
{
	if(!ValidName(request->name))return SPICE_FS_EINVAL;

	int index = FindEntry(request->name);

	if(index < 0)return SPICE_FS_ENOENT;

	const SpiceFSOnDiskEntry_t *entry = &directory->entries[index];

	if(entry->flags&SPICE_FS_FLAG_DIRECTORY) return SPICE_FS_EINVAL;

	int result = CheckPermission(entry,current_credentials.user_id,current_credentials.group_id,current_credentials.application_id,SPICE_FS_PERM_READ);

	if(result)return result;
	if(request->operation != SPICE_FS_READ)request->file_size=entry->size;
	if(request->operation == SPICE_FS_STAT)
	{
		request->actual = entry->size;
		return SPICE_FS_OK;
	}

	uint64_t offset = request->operation == SPICE_FS_READ_RANGE ? request->offset : 0;
	uint64_t count = offset < entry->size ? entry->size-offset : 0;
	request->actual = count;

	if(request->operation == SPICE_FS_READ && request->length < count)return SPICE_FS_E2BIG;
	if(count > request->length) count = request->length;
	if(count && (!BufferIsValid(request->buffer,count)||!(__builtin_cheri_perms_get(request->buffer)&__CHERI_CAP_PERMISSION_PERMIT_STORE__)))return SPICE_FS_EINVAL;
	if(count && !IOBuffer())return SPICE_FS_ENOSPC;

	for(uint64_t done = 0;done < count;)
	{
		uint64_t pos = offset+done,skip = pos%512,bytes = count - done;

		if(bytes > FS_IO_BYTES - skip) bytes = FS_IO_BYTES - skip;

		result = ReadSectors(entry->start_lba + pos / 512,(skip + bytes + 511) / 512,data_buffer);

		if(result) return result;

		CopyBytes((uint8_t *)request->buffer + done,data_buffer + skip,bytes);
		done += bytes;
	}
	request->actual = count;

	return SPICE_FS_OK;
}

static int WriteRange(SpiceFSRequest_t *request)
{
	if(!ValidName(request->name) || request->offset>disk_sector_count*512 ||
		request->length>disk_sector_count*512-request->offset ||
		(request->length && (!BufferIsValid(request->buffer,request->length)||!(__builtin_cheri_perms_get(request->buffer)&__CHERI_CAP_PERMISSION_PERMIT_LOAD__))))
		return SPICE_FS_EINVAL;

	int index = FindEntry(request->name);

	if(index < 0) return SPICE_FS_ENOENT;

	SpiceFSOnDiskEntry_t entry = directory->entries[index];

	if(entry.flags & SPICE_FS_FLAG_DIRECTORY)return SPICE_FS_EINVAL;

	int result = CheckPermission(&directory->entries[index],current_credentials.user_id,current_credentials.group_id,current_credentials.application_id,SPICE_FS_PERM_UPDATE);

	if(result)return result;

	request->actual = 0;request->file_size = entry.size;

	if(!request->length)return SPICE_FS_OK;

	uint64_t end = request->offset + request->length,size = end > entry.size ? end : entry.size;
	uint64_t sectors = (size + 511) / 512,target = entry.start_lba,candidate;

	if(size>entry.size || !target)
	{
		result = FindExtent(sectors,index,entry.reserved,&candidate);
		if(result)return result;
		if(candidate != entry.start_lba)
		{
			result = FindExtent(sectors,-1,entry.reserved,&candidate);

			if(result)return result;
		}
		target = candidate;
	}
	if(!IOBuffer())return SPICE_FS_ENOSPC;

	uint64_t begin = target == entry.start_lba ? (request->offset < entry.size ? request->offset : entry.size) : 0;
	begin = begin / 512 * 512;
	uint64_t limit = target == entry.start_lba ? (end + 511) / 512 * 512 : sectors * 512;
	for(uint64_t pos = begin;pos < limit;)
	{
		uint64_t bytes = limit-pos;

		if(bytes > FS_IO_BYTES)bytes = FS_IO_BYTES;

		ClearBytes(data_buffer,bytes);

		if(pos < entry.size)
		{
			uint64_t old = (entry.size - pos + 511) / 512;

			if(old > bytes / 512) old = bytes / 512;

			result = ReadSectors(entry.start_lba+pos/512,old,data_buffer);

			if(result)return result;
			if(entry.size - pos < bytes) ClearBytes(data_buffer + (entry.size - pos),bytes - (entry.size - pos));
		}
		uint64_t first = pos>request->offset ? pos : request->offset,last = pos + bytes < end ? pos + bytes : end;

		if(first < last)CopyBytes(data_buffer + first - pos,(uint8_t *)request->buffer + first - request->offset,last - first);

		result = WriteSectors(target + pos / 512,bytes / 512,data_buffer);

		if(result)return result;

		pos += bytes;
	}
	if(FlushDisk() != SPICE_FS_OK)return SPICE_FS_EIO;
	if(target != entry.start_lba||size != entry.size)
	{
		SpiceFSOnDiskDirectory_t *updated = directory_candidates[active_directory^1];
		CopyBytes(updated,directory,directory_bytes);
		updated->entries[index].start_lba = target;updated->entries[index].size = size;
		result = CommitDirectory(updated);

		if(result)return result;
	}
	request->actual    = request->length;
	request->file_size = size;

	return SPICE_FS_OK;
}

static int ResizeFile(SpiceFSRequest_t *request)
{
	if(!ValidName(request->name)) return SPICE_FS_EINVAL;
	uint64_t size = request->length;
	if(size > disk_sector_count * SPICE_FS_SECTOR_SIZE) return SPICE_FS_E2BIG;
	int index = FindEntry(request->name);
	if(index < 0) return SPICE_FS_ENOENT;
	const SpiceFSOnDiskEntry_t *entry = &directory->entries[index];
	if(entry->flags & SPICE_FS_FLAG_DIRECTORY) return SPICE_FS_EINVAL;
	if(size > entry->size)
	{
		/* The range writer zero-fills the gap before publishing the new size. */
		uint8_t zero = 0;
		SpiceFSRequest_t write = *request;
		write.offset = size - 1;
		write.length = 1;
		write.buffer = &zero;
		int result = WriteRange(&write);
		if(!result) request->file_size = write.file_size;
		return result;
	}
	int result = CheckPermission(entry,current_credentials.user_id,current_credentials.group_id,
		current_credentials.application_id,SPICE_FS_PERM_UPDATE);
	if(result) return result;
	if(size != entry->size)
	{
		SpiceFSOnDiskDirectory_t *updated = directory_candidates[active_directory^1];
		CopyBytes(updated,directory,directory_bytes);
		updated->entries[index].size = size;
		if(!size) updated->entries[index].start_lba = 0;
		result = CommitDirectory(updated);
		if(result) return result;
	}
	request->file_size = size;
	return SPICE_FS_OK;
}

static int SyncFile(SpiceFSRequest_t *request)
{
	if(!ValidName(request->name)) return SPICE_FS_EINVAL;
	int index = FindEntry(request->name);
	if(index < 0) return SPICE_FS_ENOENT;
	const SpiceFSOnDiskEntry_t *entry = &directory->entries[index];
	if(entry->flags & SPICE_FS_FLAG_DIRECTORY) return SPICE_FS_EINVAL;
	uint8_t permission = request->requested_permissions;
	if(permission != SPICE_FS_PERM_READ && permission != SPICE_FS_PERM_UPDATE) return SPICE_FS_EINVAL;
	int result = CheckPermission(entry,current_credentials.user_id,current_credentials.group_id,
		current_credentials.application_id,permission);
	return result ? result : FlushDisk();
}

static int DeleteFile(SpiceFSRequest_t *request)
{
	if (!ValidName(request->name)) 
	{
		return SPICE_FS_EINVAL;
	}
	int index = FindEntry(request->name);
	if (index < 0) 
	{
		return SPICE_FS_ENOENT;
	}
	if (directory->entries[index].flags & SPICE_FS_FLAG_DIRECTORY)
	{
		return SPICE_FS_EINVAL;
	}
	int permission = CheckPermission(&directory->entries[index],
		current_credentials.user_id, current_credentials.group_id,
		current_credentials.application_id,
		SPICE_FS_PERM_DELETE);
	if (permission != SPICE_FS_OK)
	{
		return permission;
	}
	SpiceFSOnDiskDirectory_t *updated=directory_candidates[active_directory^1];
	CopyBytes(updated,directory,directory_bytes);
	ClearBytes(&updated->entries[index], sizeof(updated->entries[index]));
	return CommitDirectory(updated);
}

static int ListFiles(SpiceFSRequest_t *request)
{
	if (request->name[0] && !ValidName(request->name)) 
	{
		return SPICE_FS_EINVAL;
	}
	if (request->name[0]) 
	{
		int parent_index = FindEntry(request->name);
		if (parent_index < 0)
		{
			return SPICE_FS_ENOENT;
		}
		if (!(directory->entries[parent_index].flags & SPICE_FS_FLAG_DIRECTORY))
		{
			return SPICE_FS_ENOTDIR;
		}
		int permission = CheckPermission(&directory->entries[parent_index],
			current_credentials.user_id, current_credentials.group_id,
			current_credentials.application_id,
			SPICE_FS_PERM_READ);
		if (permission != SPICE_FS_OK)
		{
			return permission;
		}
	}
	if (request->length % sizeof(SpiceFSFileInfo_t) != 0 || !BufferIsValid(request->buffer, request->length) || !(__builtin_cheri_perms_get(request->buffer)&__CHERI_CAP_PERMISSION_PERMIT_STORE__)) 
	{
		return SPICE_FS_EINVAL;
	}
	const char *parent = request->name;
	uint64_t capacity = request->length / sizeof(SpiceFSFileInfo_t);
	uint32_t count = 0;
	for (uint64_t i = request->operation==SPICE_FS_LIST_PAGE?request->cursor:0; i < entry_capacity; i++)
	{
		const SpiceFSOnDiskEntry_t *entry = &directory->entries[i];
		if (!(entry->flags & SPICE_FS_FLAG_USED))
		{
			continue;
		}
		char child[SPICE_FS_MAX_PATH + 1];
		if (!IsDirectChild(entry->name, parent, child)) 
		{
			continue;
		}
		const SpiceFSRequest_t *saved = consent_request;
		consent_request = NULL; /* Filter children without opening a prompt for each result. */
		int permission = CheckPermission(entry, current_credentials.user_id,
			current_credentials.group_id, current_credentials.application_id,
			SPICE_FS_PERM_READ);
		consent_request = saved;
		if (permission == SPICE_FS_EACCES)
		{
			continue;
		}
		if (permission != SPICE_FS_OK)
		{
			return permission;
		}
		if (count >= capacity) 
		{
			request->actual = count;

			if(request->operation == SPICE_FS_LIST_PAGE)request->cursor=i;

			return request->operation == SPICE_FS_LIST_PAGE ? SPICE_FS_OK : SPICE_FS_ENOSPC;
		}
		SpiceFSFileInfo_t *info = &((SpiceFSFileInfo_t *)request->buffer)[count++];
		ClearBytes(info, sizeof(*info));
		size_t name_length = 0;
		while (child[name_length]) 
		{
			name_length++;
		}
		CopyBytes(info->name, child, name_length + 1);
		info->size = entry->size;
		info->is_directory = (entry->flags & SPICE_FS_FLAG_DIRECTORY) != 0;
	}
	request->actual = count;

	if(request->operation == SPICE_FS_LIST_PAGE)request->cursor=UINT64_MAX;

	return SPICE_FS_OK;
}

static int MakeDirectory(SpiceFSRequest_t *request)
{
	if (!ValidName(request->name)) 
	{
		return SPICE_FS_EINVAL;
	}
	if (!ParentExists(request->name)) 
	{
		return SPICE_FS_ENOENT;
	}
	int permission = CheckParentPermission(request, request->name, SPICE_FS_PERM_CREATE);
	if (permission != SPICE_FS_OK)
	{
		return permission;
	}
	if (FindEntry(request->name) >= 0) 
	{
		return SPICE_FS_EEXIST;
	}
	int index = FindFreeEntry();
	if (index < 0) 
	{
		return SPICE_FS_ENOSPC;
	}
	uint32_t metadata_lba;
	int result = FindMetadataSector(index, &metadata_lba);
	if (result != SPICE_FS_OK)
	{
		return result;
	}
	SpiceFSMetadata_t metadata;
	result = InitializeMetadata(request, metadata_lba, &metadata);
	if (result != SPICE_FS_OK || StoreMetadata(metadata_lba, &metadata) != SPICE_FS_OK)
	{
		return result != SPICE_FS_OK ? result : SPICE_FS_EIO;
	}
	SpiceFSOnDiskDirectory_t *updated=directory_candidates[active_directory^1];
	CopyBytes(updated,directory,directory_bytes);
	SpiceFSOnDiskEntry_t *entry = &updated->entries[index];
	ClearBytes(entry, sizeof(*entry));
	CopyBytes(entry->name, request->name, sizeof(entry->name));
	entry->flags = SPICE_FS_FLAG_USED | SPICE_FS_FLAG_DIRECTORY;
	entry->reserved = metadata_lba;
	return CommitDirectory(updated);
}

static int RemoveDirectory(SpiceFSRequest_t *request)
{
	if (!ValidName(request->name)) 
	{
		return SPICE_FS_EINVAL;
	}
	int index = FindEntry(request->name);
	if (index < 0) 
	{
		return SPICE_FS_ENOENT;
	}
	if (!(directory->entries[index].flags & SPICE_FS_FLAG_DIRECTORY))
	{
		return SPICE_FS_ENOTDIR;
	}
	int permission = CheckPermission(&directory->entries[index],
		current_credentials.user_id, current_credentials.group_id,
		current_credentials.application_id,
		SPICE_FS_PERM_DELETE);
	if (permission != SPICE_FS_OK)
	{
		return permission;
	}
	for (uint32_t i = 0; i < entry_capacity; i++) 
	{
		const char *path = directory->entries[i].name;
		if ((directory->entries[i].flags & SPICE_FS_FLAG_USED) &&
			path[0] &&
			NamesMatch(path, request->name) == 0) 
		{
			size_t prefix = 0;
			while (request->name[prefix] && path[prefix] == request->name[prefix]) 
			{
				prefix++;
			}
			if (prefix && request->name[prefix] == '\0' && path[prefix] == '/') 
			{
				return SPICE_FS_EEXIST;
			}
		}
	}
	SpiceFSOnDiskDirectory_t *updated=directory_candidates[active_directory^1];
	CopyBytes(updated,directory,directory_bytes);
	ClearBytes(&updated->entries[index], sizeof(updated->entries[index]));
	return CommitDirectory(updated);
}

/* Atomically rename roots and their descendants; preserve data extents and ACLs.
 * New metadata is written copy-on-write before publishing one catalog commit. */

static size_t MoveNameLength(const char *s)
{
	size_t n = 0;
	while(s[n])n++;
	return n;
}

static int MoveRootFor(const char *name,const int32_t *roots)
{
	char ancestor[64];
	CopyBytes(ancestor,name,64);
	for(;;)
	{
		int i = FindEntry(ancestor);

		if(i >= 0 && roots[i] >= 0) return roots[i];

		char parent[64];
		ParentPath(ancestor,parent);

		if(!parent[0]) return -1;

		CopyBytes(ancestor,parent,64);}
}

static int MovePaths(SpiceFSRequest_t *request)
{
	if(!request->length||request->length%sizeof(SpiceFSMove_t)||
		request->length/sizeof(SpiceFSMove_t)>entry_capacity||
		!BufferIsValid(request->buffer,request->length)||
		!(__builtin_cheri_perms_get(request->buffer)&__CHERI_CAP_PERMISSION_PERMIT_LOAD__))
		return SPICE_FS_EINVAL;

	size_t count = request->length / sizeof(SpiceFSMove_t);
	SpiceFSMove_t *moves = AllocVec(request->length,MEMF_ANY);
	int32_t *roots = AllocVec((size_t)entry_capacity * sizeof(*roots),MEMF_ANY);
	uint32_t *names = AllocVec((size_t)index_capacity * sizeof(*names),MEMF_CLEAR);
	int result = SPICE_FS_ENOSPC;

	if(!moves||!roots||!names)goto finish;

	CopyBytes(moves,request->buffer,request->length);
	for(uint32_t i = 0;i < entry_capacity;i++)
		roots[i] = -1;
	for(size_t n = 0;n < count;n++)
	{
		if(!ValidName(moves[n].source)||!ValidName(moves[n].destination))
		{
			result = SPICE_FS_EINVAL;
			goto finish;
		}
		int source = FindEntry(moves[n].source);

		if(source < 0)
		{
			result = SPICE_FS_ENOENT;
			goto finish;
		}
		if(roots[source] >= 0)
		{
			result = SPICE_FS_EINVAL;
			goto finish;
		}
		roots[source] = n;
	}
	for(size_t n = 0;n < count;n++)
	{
		char parent[64];
		ParentPath(moves[n].source,parent);

		if(parent[0] && MoveRootFor(parent,roots) >= 0)
		{
			result = SPICE_FS_EINVAL;
			goto finish;
		}

		ParentPath(moves[n].destination,parent);

		if(parent[0] && MoveRootFor(parent,roots) >= 0)
		{
			result = SPICE_FS_EINVAL;
			goto finish;
		}
		if(!ParentExists(moves[n].destination))
		{
			result = SPICE_FS_ENOENT;
			goto finish;
		}
		if(FindEntry(moves[n].destination) >= 0)
		{
			result = SPICE_FS_EEXIST;
			goto finish;
		}
		result = CheckParentPermission(request,moves[n].source,SPICE_FS_PERM_DELETE);

		if(result)goto finish;

		result = CheckParentPermission(request,moves[n].destination,SPICE_FS_PERM_CREATE);

		if(result)goto finish;
	}

	SpiceFSOnDiskDirectory_t *updated=directory_candidates[active_directory^1];
	CopyBytes(updated,directory,directory_bytes);
	size_t changed = 0;
	for(uint32_t i = 0;i < entry_capacity;i++)
	{
		if(!(directory->entries[i].flags&SPICE_FS_FLAG_USED)) continue;

		int root = MoveRootFor(directory->entries[i].name,roots);
		roots[i] = root;

		if(root >= 0)
		{
			result = CheckPermission(&directory->entries[i],current_credentials.user_id,current_credentials.group_id,current_credentials.application_id,SPICE_FS_PERM_DELETE);

			if(result)goto finish;

			size_t old = MoveNameLength(moves[root].source),prefix = MoveNameLength(moves[root].destination),suffix = MoveNameLength(directory->entries[i].name + old);

			if(prefix + suffix > 63)
			{
				result = SPICE_FS_E2BIG;
				goto finish;
			}

			ClearBytes(updated->entries[i].name,64);
			CopyBytes(updated->entries[i].name,moves[root].destination,prefix);
			CopyBytes(updated->entries[i].name + prefix,directory->entries[i].name + old,suffix + 1);
			changed++;
		}
		uint32_t bucket = PathHash(updated->entries[i].name)&(index_capacity - 1);
		while(names[bucket])
		{
			if(NamesMatch(updated->entries[names[bucket] - 1].name,updated->entries[i].name))
			{
				result = SPICE_FS_EEXIST;
				goto finish;
			}

			bucket = (bucket + 1)&(index_capacity - 1);
		}
		names[bucket]=i + 1;
	}
	uint64_t metadata_start;
	uint64_t metadata_sectors = (uint64_t)changed * SPICE_FS_METADATA_SECTORS;
	result = FindExtent(metadata_sectors, -1, 0, &metadata_start);

	if(result)goto finish;
	if(metadata_start > UINT32_MAX||metadata_sectors > UINT32_MAX - metadata_start)
	{
		result= SPICE_FS_ENOSPC;
		goto finish;
	}

	size_t next = 0;
	for(uint32_t i = 0;i < entry_capacity;i++)
		if((directory->entries[i].flags&SPICE_FS_FLAG_USED) && roots[i] >= 0)
		{
			SpiceFSMetadata_t metadata;
			result = LoadMetadata(&directory->entries[i],&metadata);

			if(result)goto finish;

			CopyBytes(metadata.name, updated->entries[i].name, sizeof(metadata.name));
			updated->entries[i].reserved = (uint32_t)(metadata_start + next++ * SPICE_FS_METADATA_SECTORS);
			result = StoreMetadata(updated->entries[i].reserved,&metadata);

			if(result)goto finish;
	}

	result = FlushDisk();

	if(result)goto finish;

	result = CommitDirectory(updated);

	if(!result) request->actual = count;

finish:
	if(moves) FreeVec(moves);
	if(roots)FreeVec(roots);
	if(names)FreeVec(names);

	return result;
}

static int ChangeAccess(SpiceFSMetadata_t *metadata, const SpiceFSRequest_t *request)
{
	uint8_t permissions = request->requested_permissions;
	if (permissions & ~SPICE_FS_PERM_ALL) return SPICE_FS_EINVAL;
	if (request->offset == SPICE_FS_PROTECT_GROUP)
	{
		metadata->group_permissions = permissions;
		return SPICE_FS_OK;
	}
	if (request->offset != SPICE_FS_GRANT_USER && request->offset != SPICE_FS_REVOKE_USER)
		return SPICE_FS_EINVAL;

	uint64_t user = request->requested_application_id;
	unsigned i = 0;
	while (i < metadata->allowed_user_count && metadata->allowed_users[i].user_id != user) i++;
	if (request->offset == SPICE_FS_REVOKE_USER)
	{
		if (i == metadata->allowed_user_count) return SPICE_FS_ENOENT;
		metadata->allowed_user_count--;
		metadata->allowed_users[i] = metadata->allowed_users[metadata->allowed_user_count];
		ClearBytes(&metadata->allowed_users[metadata->allowed_user_count], sizeof(metadata->allowed_users[0]));
		return SPICE_FS_OK;
	}
	if (!permissions) return SPICE_FS_EINVAL;
	if (i == metadata->allowed_user_count)
	{
		if (i == SPICE_FS_MAX_ACL_ENTRIES) return SPICE_FS_ENOSPC;
		metadata->allowed_user_count++;
	}
	metadata->allowed_users[i] = (SpiceFSUserPermission_t){ .user_id = user, .permissions = permissions };
	return SPICE_FS_OK;
}

static void FilesystemSpace(SpiceFSRequest_t *request)
{
	uint64_t occupied = superblock.data_start_lba;
	request->cursor = 0;
	uint64_t starts[] = {superblock.directory0_lba, superblock.directory1_lba};
	for (unsigned i = 0; i < 2; i++)
	{
		uint64_t end = starts[i] + superblock.directory_sectors;
		uint64_t start = starts[i] > superblock.data_start_lba ? starts[i] : superblock.data_start_lba;
		if (end > start) occupied += end - start;
	}
	for (uint32_t i = 0; i < entry_capacity; i++)
	{
		const SpiceFSOnDiskEntry_t *entry = &directory->entries[i];
		if (!(entry->flags & SPICE_FS_FLAG_USED)) continue;
		request->cursor++;
		occupied += (entry->size + SPICE_FS_SECTOR_SIZE - 1) / SPICE_FS_SECTOR_SIZE;
		if (entry->reserved) occupied += SPICE_FS_METADATA_SECTORS;
	}
	request->file_size = disk_sector_count * SPICE_FS_SECTOR_SIZE;
	request->actual = (disk_sector_count > occupied ? disk_sector_count - occupied : 0) * SPICE_FS_SECTOR_SIZE;
}

static int ProbeAccess(const SpiceFSRequest_t *request)
{
	uint8_t permissions = request->requested_permissions;
	if(permissions & ~(SPICE_FS_PERM_READ | SPICE_FS_PERM_UPDATE | SPICE_FS_PERM_EXECUTE))
		return SPICE_FS_EINVAL;
	if(!request->name[0]) return SPICE_FS_OK;
	if(!ValidName(request->name)) return SPICE_FS_EINVAL;
	int index = FindEntry(request->name);
	if(index < 0) return SPICE_FS_ENOENT;
	const SpiceFSOnDiskEntry_t *entry = &directory->entries[index];
	if(entry->flags & SPICE_FS_FLAG_DIRECTORY)
	{
		if(permissions & SPICE_FS_PERM_UPDATE)
			permissions = (permissions & ~SPICE_FS_PERM_UPDATE) | SPICE_FS_PERM_CREATE;
		if(permissions & SPICE_FS_PERM_EXECUTE)
			permissions = (permissions & ~SPICE_FS_PERM_EXECUTE) | SPICE_FS_PERM_READ;
	}
	const SpiceFSRequest_t *saved = consent_request;
	consent_request = NULL;
	int result = SPICE_FS_OK;
	for(unsigned bit = SPICE_FS_PERM_READ; permissions && !result; bit <<= 1)
		if(permissions & bit)
		{
			permissions &= ~bit;
			result = CheckPermission(entry,current_credentials.user_id,current_credentials.group_id,
				current_credentials.application_id,bit);
		}
	consent_request = saved;
	return result;
}

static int HandleRequest(SpiceFSRequest_t *request)
{
	request->actual = 0;
	switch (request->operation) 
	{
		case SPICE_FS_CONSENT_NEXT:
		case SPICE_FS_CONSENT_DECIDE:
			return HandleConsent(request);
		case SPICE_FS_CHECK_EXECUTE:
		{
			if (!(current_credentials.application_id & NOTIFICATION_MANAGED_BIT)) return SPICE_FS_OK;
			if (!ValidName(request->name)) return SPICE_FS_EINVAL;
			int index = FindEntry(request->name);
			if (index < 0) return SPICE_FS_ENOENT;
			if (directory->entries[index].flags & SPICE_FS_FLAG_DIRECTORY) return SPICE_FS_EINVAL;
			return CheckPermission(&directory->entries[index], current_credentials.user_id,
			                       current_credentials.group_id, current_credentials.application_id,
			                       SPICE_FS_PERM_EXECUTE);
		}
		case SPICE_FS_SPACE:
			FilesystemSpace(request);
			return SPICE_FS_OK;
		case SPICE_FS_MOVE_BATCH:
			return MovePaths(request);
		case SPICE_FS_STAT:
		case SPICE_FS_READ_RANGE:
		case SPICE_FS_READ:
			return ReadFile(request);
		case SPICE_FS_WRITE_RANGE:
			return WriteRange(request);
		case SPICE_FS_RESIZE:
			return ResizeFile(request);
		case SPICE_FS_SYNC_FILE:
			return SyncFile(request);
		case SPICE_FS_CHECK_ACCESS:
			return ProbeAccess(request);
		case SPICE_FS_WRITE:
			return WriteFile(request);
		case SPICE_FS_CREATE:
			if (!ValidName(request->name)) 
			{
				return SPICE_FS_EINVAL;
			}
			if (FindEntry(request->name) >= 0) 
			{
				return SPICE_FS_EEXIST;
			}
			return WriteFile(request);
		case SPICE_FS_UPDATE:
			if (!ValidName(request->name)) 
			{
				return SPICE_FS_EINVAL;
			}
			if (FindEntry(request->name) < 0) 
			{
				return SPICE_FS_ENOENT;
			}
			return WriteFile(request);
		case SPICE_FS_DELETE:
			return DeleteFile(request);
		case SPICE_FS_LIST_PAGE:
		case SPICE_FS_LIST:
			return ListFiles(request);
		case SPICE_FS_MKDIR:
			return MakeDirectory(request);
		case SPICE_FS_RMDIR:
			return RemoveDirectory(request);
		case SPICE_FS_GET_METADATA:
			{
			if (!ValidName(request->name)) 
			{
				return SPICE_FS_EINVAL;
			}
			int index = FindEntry(request->name);
			if (index < 0) 
			{
				return SPICE_FS_ENOENT;
			}
			int result = CheckPermission(&directory->entries[index],
				current_credentials.user_id, current_credentials.group_id,
				current_credentials.application_id,
				SPICE_FS_PERM_READ);
			if (result != SPICE_FS_OK)
			{
				return result;
			}
			result = LoadMetadata(&directory->entries[index], &request->metadata);
			if (result == SPICE_FS_OK)
			{
				request->actual = sizeof(request->metadata);
				request->file_size = directory->entries[index].size;
				request->offset = (directory->entries[index].flags & SPICE_FS_FLAG_DIRECTORY) != 0;
			}
			return result;
		}
		case SPICE_FS_CHANGE_ACCESS:
		case SPICE_FS_SET_METADATA:
		{
			if (!ValidName(request->name) || !MetadataPolicyValid(&request->metadata)) 
			{
				return SPICE_FS_EINVAL;
			}
			int index = FindEntry(request->name);
			if (index < 0) 
			{
				return SPICE_FS_ENOENT;
			}
			SpiceFSMetadata_t metadata;
			int result = LoadMetadata(&directory->entries[index], &metadata);
			if (result != SPICE_FS_OK)
			{
				return result;
			}
			if (current_credentials.user_id != metadata.owner_id ||
			    (current_credentials.application_id & NOTIFICATION_MANAGED_BIT))
			{
				return SPICE_FS_EACCES;
			}
			if (request->operation == SPICE_FS_CHANGE_ACCESS)
			{
				result = ChangeAccess(&metadata, request);
				if (result != SPICE_FS_OK) return result;
			}
			else
			{
				metadata.allowed_user_count = request->metadata.allowed_user_count;
				metadata.pending_app_request_count = request->metadata.pending_app_request_count;
				metadata.allowed_application_count = request->metadata.allowed_application_count;
				metadata.denied_application_count = request->metadata.denied_application_count;
				metadata.group_permissions = request->metadata.group_permissions;
				CopyBytes(metadata.allowed_users, request->metadata.allowed_users, sizeof(metadata.allowed_users));
				CopyBytes(metadata.pending_app_requests, request->metadata.pending_app_requests, sizeof(metadata.pending_app_requests));
				CopyBytes(metadata.allowed_applications, request->metadata.allowed_applications, sizeof(metadata.allowed_applications));
				CopyBytes(metadata.deny_applications, request->metadata.deny_applications, sizeof(metadata.deny_applications));
			}
			uint32_t metadata_lba = directory->entries[index].reserved;

			if (!metadata_lba) 
			{
				result = FindMetadataSector(-1, &metadata_lba);
				if (result != SPICE_FS_OK)
				{
					return result;
				}
				if (!metadata.object_id) 
				{
					metadata.object_id = ((directory->generation + 1) << 32) | metadata_lba;
				}
			}
			result = StoreMetadata(metadata_lba, &metadata);
			if (result != SPICE_FS_OK || directory->entries[index].reserved)
			{
				return result;
			}
			SpiceFSOnDiskDirectory_t *updated=directory_candidates[active_directory^1];
			CopyBytes(updated,directory,directory_bytes);
			updated->entries[index].reserved = metadata_lba;
			return CommitDirectory(updated);
		}
		case SPICE_FS_REQUEST_PERMISSIONS:
		{
			if (!ValidName(request->name) ||
				!current_credentials.application_id ||
				(request->requested_permissions & ~SPICE_FS_PERM_ALL) ||
				!request->requested_permissions) 
			{
				return SPICE_FS_EINVAL;
			}
			int index = FindEntry(request->name);
			if (index < 0) 
			{
				return SPICE_FS_ENOENT;
			}
			SpiceFSMetadata_t metadata;
			int result = LoadMetadata(&directory->entries[index], &metadata);
			if (result != SPICE_FS_OK)
			{
				return result;
			}
			uint8_t slot = metadata.pending_app_request_count;
			for (uint8_t i = 0; i < metadata.pending_app_request_count; i++) 
			{
				if (metadata.pending_app_requests[i].app_id == current_credentials.application_id) 
				{
					slot = i;
					break;
				}
			}
			if (slot == metadata.pending_app_request_count) 
			{
				if (slot == SPICE_FS_MAX_ACL_ENTRIES)
				{
					return SPICE_FS_ENOSPC;
				}
				metadata.pending_app_request_count++;
				metadata.pending_app_requests[slot].app_id = current_credentials.application_id;
			}
			metadata.pending_app_requests[slot].requested_permissions |= request->requested_permissions;
			uint32_t metadata_lba = directory->entries[index].reserved;
			if (!metadata_lba) 
			{
				result = FindMetadataSector(-1, &metadata_lba);
				if (result != SPICE_FS_OK)
				{
					return result;
				}
				if (!metadata.object_id) 
				{
					metadata.object_id = ((directory->generation + 1) << 32) | metadata_lba;
				}
			}
			result = StoreMetadata(metadata_lba, &metadata);
			if (result != SPICE_FS_OK || directory->entries[index].reserved)
			{
				return result;
			}
			SpiceFSOnDiskDirectory_t *updated=directory_candidates[active_directory^1];
			CopyBytes(updated,directory,directory_bytes);
			updated->entries[index].reserved = metadata_lba;
			return CommitDirectory(updated);
		}
		default:
			return SPICE_FS_EINVAL;
	}
}

void SpiceOSFilesystemService(void)
{
	ExecLibrary_t *__capability exec = (ExecLibrary_t *__capability)OpenLibrary("exec.library", 1);
	if (!exec) 
	{
		uart_puts("SpiceFS: exec.library unavailable\r\n");
		return;
	}
	MessagePort_t *service_port = CurrentServicePort();
	if (!service_port) 
	{
		uart_puts("SpiceFS: service port is null\r\n");
		return;
	}
	virtio = (VirtioDeviceLibrary_t *__capability) OpenLibrary(VIRTIO_DEVICE_NAME, VIRTIO_DEVICE_VERSION);
	if (!virtio) 
	{
		uart_puts("SpiceFS: virtio.device unavailable\r\n");
		mount_result = SPICE_FS_EIO;
	} 
	else 
	{
		disk_request = CreateIORequest(service_port);
		if (!disk_request) 
		{
			uart_puts("SpiceFS: unable to allocate block I/O request\r\n");
			mount_result = SPICE_FS_EIO;
		} 
		else if ((virtio->OpenDevice)(VIRTIO_BLOCK_DRIVER_NAME, disk_request) != VIRTIO_DEVICE_OK) 
		{
			uart_puts("SpiceFS: unable to open virtio.block\r\n");
			mount_result = SPICE_FS_EIO;
		} 
		else 
		{
			mount_result = MountFilesystem();
		}
	}

	if (mount_result == SPICE_FS_OK)
	{
		uart_puts("SpiceFS: mounted virtio.block\r\n");
	} 
	else 
	{
		PrintResult("SpiceFS: mount failed: ", mount_result);
	}

	for (;;) 
	{
		if (!WaitPort(service_port)) 
		{
			continue;
		}
		Message_t *message = GetMsg(service_port);
		if (!message) 
		{
			continue;
		}
		SpiceFSRequest_t *request = (SpiceFSRequest_t *)message;
		if (!GetMessageCredentials(message, &current_credentials.user_id, &current_credentials.group_id, &current_credentials.application_id)) 
		{
			request->result = SPICE_FS_EACCES;
		} 
		else 
		{
			consent_request = request;
			request->result = mount_result == SPICE_FS_OK ? HandleRequest(request) : mount_result;
			consent_request = NULL;
		}
		ReplyMsg(message);
	}
}
