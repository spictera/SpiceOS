// SPDX-License-Identifier: GPL-2.0+
/* U-Boot command for loading the kernel from a SpiceFS v3 QEMU hard disk. */
#include <blk.h>
#include <command.h>
#include <cpu_func.h>
#include <elf.h>
#include <malloc.h>
#include <part.h>
#include <time.h>
#include <vsprintf.h>
#include <asm/cache.h>
#include <asm/smp.h>
#include <asm/unaligned.h>
#include <asm/u-boot-riscv.h>
#include <linux/string.h>

#define SECTOR_SIZE 512
#define ENTRY_SIZE 280
#define CATALOG_HEADER 24
#define MAX_CATALOG_SECTORS 8192
#define MAX_KERNEL_BYTES (64U * 1024 * 1024)

static bool correct_checksum(const u8 *bytes, size_t length, size_t offset)
{
	u32 checksum = 2166136261U;

	for (size_t i = 0; i < length; i++) 
	{
		u8 byte = i >= offset && i < offset + 4 ? 0 : bytes[i];

		checksum = (checksum ^ byte) * 16777619U;
	}
	return checksum == get_unaligned_le32(bytes + offset);
}

static bool load_catalog(struct blk_desc *disk, u8 *buffer, u64 start, u64 sectors)
{
	return start && start < disk->lba && sectors <= disk->lba - start &&
	       blk_dread(disk, start, sectors, buffer) == sectors &&
	       !memcmp(buffer, "SASDIR1", 8) &&
	       get_unaligned_le32(buffer + 16) == 3 &&
	       correct_checksum(buffer, sectors * SECTOR_SIZE, 20);
}

static int load_kernel(struct blk_desc *disk, void *target)
{
	static const char kernel[] = "Boot/kernel.elf";
	u8 *sector = memalign(ARCH_DMA_MINALIGN, SECTOR_SIZE);
	u8 *first = NULL, *second = NULL;
	int result = CMD_RET_FAILURE;
	u64 sectors, data_start;

	if (!sector || disk->blksz != SECTOR_SIZE || blk_dread(disk, 0, 1, sector) != 1 ||
		memcmp(sector, "SASOSFS", 8) || get_unaligned_le32(sector + 8) != 3 ||
		get_unaligned_le32(sector + 12) != SECTOR_SIZE ||
		get_unaligned_le64(sector + 16) != disk->lba ||
		!correct_checksum(sector, SECTOR_SIZE, 56))
		goto done;

	sectors = get_unaligned_le64(sector + 40);
	data_start = get_unaligned_le64(sector + 48);

	if (!sectors || sectors > MAX_CATALOG_SECTORS || data_start >= disk->lba)
		goto done;

	size_t bytes = sectors * SECTOR_SIZE;
	first = memalign(ARCH_DMA_MINALIGN, bytes);
	second = memalign(ARCH_DMA_MINALIGN, bytes);

	if (!first || !second)
		goto done;

	bool first_ok = load_catalog(disk, first, get_unaligned_le64(sector + 24), sectors);
	bool second_ok = load_catalog(disk, second, get_unaligned_le64(sector + 32), sectors);

	if (!first_ok && !second_ok)
		goto done;

	const u8 *active = second_ok &&
		(!first_ok || get_unaligned_le64(second + 8) >= get_unaligned_le64(first + 8))
		? second : first;

	for (size_t offset = CATALOG_HEADER; offset + ENTRY_SIZE <= bytes; offset += ENTRY_SIZE) 
	{
		const u8 *entry = active + offset;

		if (get_unaligned_le32(entry + 272) != 1 || memcmp(entry, kernel, sizeof(kernel)))
			continue;

		u64 start = get_unaligned_le64(entry + 256);
		u64 length = get_unaligned_le64(entry + 264);

		if (!length || length > MAX_KERNEL_BYTES || start < data_start || start >= disk->lba)
			break;
		u64 blocks = DIV_ROUND_UP(length, SECTOR_SIZE);

		if (blocks <= disk->lba - start && blk_dread(disk, start, blocks, target) == blocks) 
		{
			printf("SpiceFS: loaded %s (%llu bytes)\n", kernel, (unsigned long long)length);
			result = CMD_RET_SUCCESS;
		}
		break;
	}

done:
	free(second);
	free(first);
	free(sector);
	return result;
}

static int do_spiceosload(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	struct blk_desc *disk;

	if (argc != 2)
		return CMD_RET_USAGE;
	if (blk_get_device_by_str("virtio", "0", &disk) < 0 ||
		load_kernel(disk, (void *)hextoul(argv[1], NULL)) != CMD_RET_SUCCESS) 
	{
		puts("SpiceFS: no bootable kernel on VirtIO disk 0\n");
		return CMD_RET_FAILURE;
	}
	return CMD_RET_SUCCESS;
}

U_BOOT_CMD(spiceosload, 2, 0, do_spiceosload,
	   "load Boot/kernel.elf from SpiceFS on VirtIO disk 0", "address");

static struct {
	unsigned long entry;
	unsigned int ready;
} handoff;

static void wait_for_spiceos(ulong hart, ulong arg0, ulong arg1)
{
	unsigned long entry;

	__atomic_store_n(&handoff.ready, 1, __ATOMIC_RELEASE);
	do {
		entry = __atomic_load_n(&handoff.entry, __ATOMIC_ACQUIRE);
	} while (!entry);
	invalidate_icache_all();
	((void (*)(void))entry)();
}

static int do_spiceosgo(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	unsigned long address, entry, start;

	if (argc != 2)
		return CMD_RET_USAGE;

	address = hextoul(argv[1], NULL);

	if (!valid_elf_image(address))
		return CMD_RET_FAILURE;

	/* Move the second QEMU hart out of the original firmware image before
	 * loading the kernel over it. Clearing the IPI alone does not do that. */
	if (smp_call_function((ulong)wait_for_spiceos, 0, 0, 0))
		return CMD_RET_FAILURE;
	start = get_timer(0);
	while (!__atomic_load_n(&handoff.ready, __ATOMIC_ACQUIRE)) {
		if (get_timer(start) > 2000) {
			puts("SpiceOS: second hart did not reach firmware handoff\n");
			return CMD_RET_FAILURE;
		}
	}

	entry = load_elf_image_phdr(address);
	cleanup_before_linux();
	__atomic_store_n(&handoff.entry, entry, __ATOMIC_RELEASE);
	((void (*)(void))entry)();
	return CMD_RET_FAILURE;
}

U_BOOT_CMD(spiceosgo, 2, 0, do_spiceosgo, "load a SpiceOS ELF and enter it on both QEMU harts", "address");
