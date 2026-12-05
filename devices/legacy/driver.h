#ifndef DRIVER_H
#define DRIVER_H

#include <stdint.h>
#include <stddef.h>

#ifndef __CHERI_PURE_CAPABILITY__
#error "These drivers are written for purecap: every pointer here is a bounded capability"
#endif

/* ---- error codes -------------------------------------------------------- */
#define E_OK	     0
#define E_IO	   (-1)
#define E_TIMEOUT  (-2)
#define E_NOMEM    (-3)
#define E_INVAL    (-4)
#define E_NODEV    (-5)

/* ---- barriers and MMIO ---------------------------------------------------
 * Normal-memory writes (queue entries) must be visible to the device BEFORE
 * the doorbell write that tells it to look. Fence first, then ring the bell. */
static inline void io_fence(void) { __asm__ volatile("fence iorw, iorw" ::: "memory"); }

static inline uint32_t mmio_r32(volatile uint8_t *base, uint32_t off)
{ return *(volatile uint32_t *)(base + off); }

static inline void mmio_w32(volatile uint8_t *base, uint32_t off, uint32_t v)
{ *(volatile uint32_t *)(base + off) = v; }

/* No MMU: a capability's address IS the physical address the device must use. */
static inline uint64_t phys_of(const void *p) { return __builtin_cheri_address_get(p); }

/* ---- platform hooks (plat_virt.c) --------------------------------------- */
void	 plat_init(void *root);
void	 plat_puts(const char *s);
void	 plat_puthex(uint64_t v);
void	 plat_putdec(uint64_t v);
uint64_t plat_time_us(void);

/* ---- PCI ---------------------------------------------------------------- */
typedef struct pci_bar {
	uint64_t base, size;
	uint8_t  valid, is_io, is_64, prefetch;
} pci_bar_t;

typedef struct pci_dev {
	uint8_t   bus, dev, fn;
	uint16_t  vendor, device;
	uint8_t   class_code, subclass, prog_if, header_type;
	pci_bar_t bar[6];
} pci_dev_t;

/* A capability bounded to [phys, phys+len), derived from the root.
 * Returns NULL if the root does not cover it or the bounds are not exact. */
void *mmio_cap(void *root, uint64_t phys, uint64_t len);

int   pci_enumerate(void *root, pci_dev_t *out, int max);
void *pci_map_bar(const pci_dev_t *d, int bar);   /* bounded to that BAR only */
void  pci_enable(const pci_dev_t *d);			 /* memory space + bus master */

/* ---- block devices: what the storage service consumes -------------------- */
typedef struct blockdev blockdev_t;
struct blockdev {
	char	 name[16];
	uint64_t block_count;
	uint32_t block_size;
	int (*read) (blockdev_t *bd, uint64_t lba, uint32_t count, void *buf);
	int (*write)(blockdev_t *bd, uint64_t lba, uint32_t count, const void *buf);
	int (*flush)(blockdev_t *bd);
	void	*priv;
};

/* ---- drivers -------------------------------------------------------------
 * A driver module exports one driver_t. The device manager asks every
 * registered driver how well it matches a device and attaches the best one.
 * Later, the same struct becomes the interface of a shared library found
 * through the namespace instead of a statically linked table entry. */
typedef struct driver {
	const char *name;
	int (*match) (const pci_dev_t *d);				   /* 0 = no, higher = better */
	int (*attach)(pci_dev_t *d, blockdev_t **out);	  /* E_OK on success		 */
} driver_t;

extern const driver_t nvme_driver;

int		 driver_register(const driver_t *drv);
int		 devmgr_init(void *root);	   /* enumerate, probe, attach; returns #block devices */
int		 blk_register(blockdev_t *bd);
int		 blk_count(void);
blockdev_t *blk_get(int index);
void		devmgr_selftest(blockdev_t *bd);

#endif
