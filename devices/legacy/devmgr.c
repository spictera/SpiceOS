/*
 * Device manager.
 *
 *  1. enumerate the PCIe bus and the virtio-mmio slots
 *  2. for each PCI device, ask every registered driver "how well do you match?"
 *     and attach the best one (the NVMe module wins for class 01:08:02)
 *  3. keep a table of the block devices the drivers produced
 *
 * Drivers are linked in and registered here. Once the loader and namespace
 * exist, driver_register() is fed from a library lookup by class or ID
 * instead of this static list; the driver_t interface does not change.
 */
#include "driver.h"

#define MAX_DRIVERS 8
#define MAX_BLK     8
#define MAX_PCI     32

static const driver_t *drivers[MAX_DRIVERS];
static int             ndrivers;
static blockdev_t     *blks[MAX_BLK];
static int             nblks;

int driver_register(const driver_t *drv)
{
	if (ndrivers >= MAX_DRIVERS) return E_NOMEM;
	drivers[ndrivers++] = drv;
	return E_OK;
}

int blk_register(blockdev_t *bd)
{
	if (nblks >= MAX_BLK) return E_NOMEM;
	blks[nblks++] = bd;
	return E_OK;
}

int blk_count(void)
{ 
	return nblks; 
}

blockdev_t *blk_get(int i)
{ 
	return (i >= 0 && i < nblks) ? blks[i] : NULL; 
}

/* ---- names for the log -------------------------------------------------- */
static const char *pci_class_name(const pci_dev_t *d)
{
	switch ((d->class_code << 8) | d->subclass) 
	{
		case 0x0108: return "NVMe storage";
		case 0x0106: return "SATA storage";
		case 0x0200: return "ethernet";
		case 0x0300: return "display";
		case 0x0403: return "audio";
		case 0x0600: return "host bridge";
		case 0x0604: return "PCI bridge";
		case 0x0C03: return "USB";
		default      return "device";
	}
}

static const char *virtio_name(uint32_t id)
{
	switch (id) 
	{
		case 1:  return "network";
		case 2:  return "block";
		case 3:  return "console";
		case 4:  return "entropy";
		case 16: return "gpu";
		case 18: return "input";
		default: return "device";
	}
}

static void put_bdf(const pci_dev_t *d)
{
	static const char hx[] = "0123456789abcdef";
	char s[9];
	s[0] = hx[(d->bus >> 4) & 15]; s[1] = hx[d->bus & 15]; s[2] = ':';
	s[3] = hx[(d->dev >> 4) & 15]; s[4] = hx[d->dev & 15]; s[5] = '.';
	s[6] = (char)('0' + d->fn); s[7] = ' '; s[8] = 0;
	plat_puts(s);
}

/* ---- virtio-mmio slots (QEMU virt: 8 slots, 0x1000 apart) --------------- */
static void scan_virtio_mmio(void *root)
{
	plat_puts("virtio-mmio slots:\r\n");
	int found = 0;
	for (int i = 0; i < 8; i++) 
	{
		volatile uint8_t *r = mmio_cap(root, 0x10001000ULL + 0x1000ULL * (uint64_t)i, 0x1000);
		if (!r) continue;
		if (mmio_r32(r, 0x000) != 0x74726976) continue;	  /* "virt" */
		uint32_t id = mmio_r32(r, 0x008);
		if (id == 0) continue;							   /* empty slot */
		plat_puts("  slot "); plat_putdec((uint64_t)i);
		plat_puts(": virtio "); plat_puts(virtio_name(id));
		plat_puts(" (id "); plat_putdec(id);
		plat_puts(", v"); plat_putdec(mmio_r32(r, 0x004));
		plat_puts("), no driver\r\n");
		found++;
	}
	if (!found) plat_puts("  none\r\n");
}

/* ---- main entry ---------------------------------------------------------- */
int devmgr_init(void *root)
{
	static pci_dev_t devs[MAX_PCI];

	plat_init(root);
	driver_register(&nvme_driver);

	int n = pci_enumerate(root, devs, MAX_PCI);
	if (n < 0) 
	{ 
		plat_puts("PCIe enumeration failed\r\n");
		n = 0; 
	}

	plat_puts("PCIe devices: ");
	plat_putdec((uint64_t)n);
	plat_puts("\r\n");

	for (int i = 0; i < n; i++) 
	{
		pci_dev_t *d = &devs[i];
		plat_puts("  ");
		put_bdf(d);
		plat_puthex(d->vendor);
		plat_puts(":");
		plat_puthex(d->device);
		plat_puts("  class ");
		plat_puthex(((uint32_t)d->class_code << 16) | ((uint32_t)d->subclass << 8) | d->prog_if);
		plat_puts("  "); 
		plat_puts(pci_class_name(d));

		for (int b = 0; b < 6; b++)
			if (d->bar[b].valid) 
			{
				plat_puts("\r\n	  BAR");
				plat_putdec((uint64_t)b);
				plat_puts(d->bar[b].is_io ? " io  " : " mem ");
				plat_puthex(d->bar[b].base); 
				plat_puts(" +"); 
				plat_puthex(d->bar[b].size);
			}
		plat_puts("\r\n");

		/* pick the best-matching driver */
		const driver_t *best = NULL;
		int best_score = 0;
		for (int k = 0; k < ndrivers; k++) 
		{
			int s = drivers[k]->match(d);
			if (s > best_score)
			{
				best_score = s;
				best = drivers[k]; 
			}
		}
		if (!best) continue;

		plat_puts("	-> driver '"); 
		plat_puts(best->name); 
		plat_puts("'\r\n");
		blockdev_t *bd = NULL;
		int r = best->attach(d, &bd);
		if (r == E_OK && bd) 
		{
			blk_register(bd);
			plat_puts("	attached "); 
			plat_puts(bd->name);
			plat_puts(": "); 
			plat_putdec(bd->block_count);
			plat_puts(" blocks of "); 
			plat_putdec(bd->block_size);
			plat_puts(" bytes ("); 
			plat_putdec(bd->block_count * bd->block_size >> 20);
			plat_puts(" MiB)\r\n");
		} 
		else 
		{
			plat_puts("	attach failed, error "); 
			plat_putdec((uint64_t)(-r));
			plat_puts("\r\n");
		}
	}

	scan_virtio_mmio(root);
	return nblks;
}

/* ---- selftest -------------------------------------------------------------
 * Reads block 0 and prints its first bytes. Define DISK_WRITE_TEST to also
 * write a pattern to the LAST block and read it back (destroys that block). */
void devmgr_selftest(blockdev_t *bd)
{
	static uint8_t buf[4096] __attribute__((aligned(16)));
	if (bd->block_size > sizeof buf) 
	{
		plat_puts("block size too large for selftest\r\n");
		return; 
	}

	plat_puts("selftest "); 
	plat_puts(bd->name); 
	plat_puts(": read block 0 ... ");
	int r = bd->read(bd, 0, 1, buf);
	if (r) 
	{ 
		plat_puts("FAILED, error ");
		plat_putdec((uint64_t)(-r));
		plat_puts("\r\n");
		return; 
	}
	plat_puts("ok, first bytes:");
	for (int i = 0; i < 16; i++) 
	{ 
		plat_puts(" "); 
		plat_puthex(buf[i]); 
	}
	plat_puts("\r\n");

#ifdef DISK_WRITE_TEST
	uint64_t last = bd->block_count - 1;
	for (uint32_t i = 0; i < bd->block_size; i++) buf[i] = (uint8_t)(i * 7 + 1);
	plat_puts("selftest: write + verify last block ... ");
	if (bd->write(bd, last, 1, buf) || bd->flush(bd)) 
	{ 
		plat_puts("write FAILED\r\n"); 
		return; 
	}
	for (uint32_t i = 0; i < bd->block_size; i++) buf[i] = 0;
	if (bd->read(bd, last, 1, buf)) 
	{ 
		plat_puts("read-back FAILED\r\n"); 
		return; 
	}
	for (uint32_t i = 0; i < bd->block_size; i++)
		if (buf[i] != (uint8_t)(i * 7 + 1)) 
		{ 
			plat_puts("MISMATCH\r\n"); 
			return; 
		}
	plat_puts("ok\r\n");
#endif
}
