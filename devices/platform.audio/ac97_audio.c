#include "audio.h"
#include <devices/driver.h>
#include <exec/execbase.h>
#include <exec/smp_config.h>
#include <exec/internal.h>
#include <proto/exec.h>
#include <stddef.h>
#include <stdint.h>

#define DEVICE_ENOMEM    -1
#define DEVICE_ENOTSUP   -2

/* QEMU RISC-V 'virt' PCI ECAM & I/O-fönster */
#define PCI_ECAM_BASE	 0x30000000ULL
#define PCI_ECAM_SIZE	 0x10000000ULL
#define PCI_IO_BASE	 0x03000000ULL
#define PCI_IO_SIZE	 0x00010000ULL

#define AC97_VENDOR_ID	  0x8086u
#define AC97_DEVICE_ID	  0x2415u

/* AC97 Mixer (BAR0) */
#define AC97_RESET	    0x00
#define AC97_MASTER_VOL	    0x02
#define AC97_PCM_OUT_VOL    0x18
#define AC97_EXT_AUDIO_ID   0x28
#define AC97_EXT_AUDIO_CTRL 0x2A
#define AC97_PCM_FRONT_RATE 0x2C

/* AC97 Bus Master PCM Out (BAR1 + 0x10) */
#define AC97_PO_BDBAR	 0x10
#define AC97_PO_CIV	 0x14
#define AC97_PO_LVI	 0x15
#define AC97_PO_SR	 0x16
#define AC97_PO_PICB 0x18
#define AC97_PO_CR	 0x1B

#define BDL_ENTRIES	 32
#define DMA_BUF_BYTES	 12288u /* Up to 3072 stereo frames per descriptor. */
/* Eight 1024-frame buffers provide ~186 ms against rendering/scheduling jitter. */
#define DMA_QUEUE_TARGET 8u
#define DMA_BUF_SAMPLES	 (DMA_BUF_BYTES / sizeof(int16_t))

typedef struct {
	uint32_t addr;
	uint16_t samples;
	uint16_t flags;
} __attribute__((packed)) Ac97BdlEntry_t;

typedef struct {
	volatile uint8_t *__capability io;
	uint32_t bar0;
	uint32_t bar1;
	Ac97BdlEntry_t *bdl;
	void *bdl_allocation;
	uint8_t *dma_buffers[BDL_ENTRIES];
	uint8_t tail_idx;
	uint8_t initialized;
	uint32_t open_count;
	unsigned queue_target,priming,paused;
	uint8_t position_civ;
	uint32_t slot_frames[BDL_ENTRIES];
	uint64_t submitted,completed,position;
	uint32_t generation;
	volatile uint32_t lock;
} Ac97State_t;

static Ac97State_t ac97;
static uint32_t master_volume=65536,master_muted;
/* Diagnostic counter: distinguishes DMA starvation from host audio underruns. */
static volatile uint32_t ac97_underruns;
static Task_t *audio_owner;
/* AC97 microphone DMA has its own bus-master registers and descriptors. */
#define MIC_BASE 0x20u
#define MIC_BYTES (AUDIO_CAPTURE_FRAMES * 4)
#define MIC_QUEUE 8u
static struct {
	IORequest_t *owner;
	void *allocation;
	Ac97BdlEntry_t *bdl;
	uint8_t *samples;
	unsigned head;
} microphone;

static volatile uint32_t audio_sleep_word;
extern Task_t *CurrentTask(void);

/* A device call can come from the UI and its worker on the same hart.
 * Prevent task preemption while owning the spinlock, keeping input IRQs live.
 * AudioWaitProgress drops both the lock and its mask before sleeping. */

static struct __attribute__((aligned(64))) {
	uint64_t token; 
} audio_lock_state[MAX_HARTS];

static unsigned AudioHart(void)
{
	unsigned hart;
	__asm__ volatile("csrr %0,mhartid":"=r"(hart));
	return hart;
}

static void AudioLock(void)
{
	uint64_t token = DisableTimerInterrupts();
	Lock(&ac97.lock);
	audio_lock_state[AudioHart()].token = token;
}

static void AudioUnlock(void)
{
	uint64_t token = audio_lock_state[AudioHart()].token;
	Unlock(&ac97.lock);
	RestoreTimerInterrupts(token);
}

static void *__capability MapMmio(uint64_t phys, size_t size)
{
	void *__capability cap = __builtin_cheri_address_set(__builtin_cheri_global_data_get(), phys);
	cap = __builtin_cheri_bounds_set_exact(cap, size);
	if (!__builtin_cheri_tag_get(cap)) return NULL;
#if defined(__CHERI_CAP_PERMISSION_GLOBAL__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_LOAD__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_STORE__)
	cap = __builtin_cheri_perms_and(cap,
		__CHERI_CAP_PERMISSION_GLOBAL__ |
		__CHERI_CAP_PERMISSION_PERMIT_LOAD__ |
		__CHERI_CAP_PERMISSION_PERMIT_STORE__);
#endif
	return cap;
}

static inline void IoWrite8(uint32_t reg, uint8_t val)
{
	*(volatile uint8_t *__capability)(ac97.io + reg) = val;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
}
static inline uint8_t IoRead8(uint32_t reg)
{
	uint8_t v = *(volatile uint8_t *__capability)(ac97.io + reg);
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	return v;
}
static inline void IoWrite16(uint32_t reg, uint16_t val)
{
	*(volatile uint16_t *__capability)(ac97.io + reg) = val;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
}
static inline uint16_t IoRead16(uint32_t reg)
{
	uint16_t v = *(volatile uint16_t *__capability)(ac97.io + reg);
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	return v;
}
static inline void IoWrite32(uint32_t reg, uint32_t val)
{
	*(volatile uint32_t *__capability)(ac97.io + reg) = val;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
}

static int Ac97HardwareInit(void)
{
	if (ac97.initialized) return DEVICE_OK;

	volatile uint8_t *__capability ecam = MapMmio(PCI_ECAM_BASE, PCI_ECAM_SIZE);
	ac97.io = MapMmio(PCI_IO_BASE, PCI_IO_SIZE);
	if (!ecam || !ac97.io) return DEVICE_ENODEV;

	int found = 0;
	for (uint32_t dev = 0; dev < 32; dev++) 
	{
		volatile uint8_t *__capability cfg = ecam + (dev << 15);
		uint16_t vendor = *(volatile uint16_t *__capability)(cfg + 0x00);

		if (vendor == 0xFFFF) continue;

		uint16_t device = *(volatile uint16_t *__capability)(cfg + 0x02);

		if (vendor == AC97_VENDOR_ID && device == AC97_DEVICE_ID) 
		{
			ac97.bar0 = 0x1000;
			ac97.bar1 = 0x1400;
			*(volatile uint32_t *__capability)(cfg + 0x10) = ac97.bar0 | 0x1;
			*(volatile uint32_t *__capability)(cfg + 0x14) = ac97.bar1 | 0x1;
			uint16_t cmd = *(volatile uint16_t *__capability)(cfg + 0x04);
			*(volatile uint16_t *__capability)(cfg + 0x04) = cmd | 0x0005;
			__asm__ volatile("fence iorw, iorw" ::: "memory");
			found = 1;
			break;
		}
	}
	if (!found) return DEVICE_ENODEV;

	/* Återställ mixer och sätt volym + 44100 Hz */
	IoWrite16(ac97.bar0 + AC97_RESET, 0x0001);
	IoWrite16(ac97.bar0 + AC97_MASTER_VOL, 0x0000);
	IoWrite16(ac97.bar0 + AC97_PCM_OUT_VOL, 0x0808);
	if (IoRead16(ac97.bar0 + AC97_EXT_AUDIO_ID) & 0x0001) 
	{
		IoWrite16(ac97.bar0 + AC97_EXT_AUDIO_CTRL, IoRead16(ac97.bar0 + AC97_EXT_AUDIO_CTRL) | 0x0001);
		IoWrite16(ac97.bar0 + AC97_PCM_FRONT_RATE, 44100);
	}

	/* Återställ PCM Out DMA */
	IoWrite8(ac97.bar1 + AC97_PO_CR, 0x02);
	while (IoRead8(ac97.bar1 + AC97_PO_CR) & 0x02) {}

	/* Allokera BDL och 32 DMA-buffertar via AllocVec */
	ac97.bdl_allocation = AllocVec(sizeof(Ac97BdlEntry_t) * BDL_ENTRIES+127, MEMF_PUBLIC | MEMF_CLEAR);

	if (!ac97.bdl_allocation) return DEVICE_ENOMEM;

	uint64_t bdl_address = (__builtin_cheri_address_get(ac97.bdl_allocation)+127)&~UINT64_C(127);
	ac97.bdl=__builtin_cheri_bounds_set_exact(__builtin_cheri_address_set(ac97.bdl_allocation,bdl_address),sizeof(Ac97BdlEntry_t)*BDL_ENTRIES);

	for (uint32_t i = 0; i < BDL_ENTRIES; i++) 
	{
		ac97.dma_buffers[i] = AllocVec(DMA_BUF_BYTES, MEMF_PUBLIC | MEMF_CLEAR);
		if (!ac97.dma_buffers[i]) 
		{
			while(i)FreeVec(ac97.dma_buffers[--i]);
			FreeVec(ac97.bdl_allocation);
			ac97.bdl_allocation=NULL;
			ac97.bdl=NULL;
			return DEVICE_ENOMEM;
		}
		ac97.bdl[i].addr	= (uint32_t)__builtin_cheri_address_get(ac97.dma_buffers[i]);
		ac97.bdl[i].samples = DMA_BUF_SAMPLES;
		ac97.bdl[i].flags   = 0x8000;
	}

	IoWrite32(ac97.bar1 + AC97_PO_BDBAR, (uint32_t)__builtin_cheri_address_get(ac97.bdl));
	ac97.tail_idx = 0;
	ac97.initialized = 1;
	return DEVICE_OK;
}

static int MicOpen(Device_t *d,const char *name,IORequest_t *r,unsigned long flags)
{
	if(microphone.owner) return DEVICE_EBUSY;
	int result = Ac97HardwareInit();
	if(result) return result;

	if(!microphone.allocation)
	{
		microphone.allocation = AllocVec(127 + BDL_ENTRIES * (sizeof(Ac97BdlEntry_t) + MIC_BYTES),
			MEMF_PUBLIC | MEMF_CLEAR);
		if(!microphone.allocation) return DEVICE_ENOMEM;
		uintptr_t addr = __builtin_cheri_address_get(microphone.allocation);
		unsigned padding = (-addr) & 127;
		microphone.bdl = (Ac97BdlEntry_t *)((uint8_t *)microphone.allocation + padding);
		microphone.samples = (uint8_t *)(microphone.bdl + BDL_ENTRIES);
		for(unsigned i = 0; i < BDL_ENTRIES; ++i)
		{
			microphone.bdl[i].addr = (uint32_t)__builtin_cheri_address_get(microphone.samples + i*MIC_BYTES);
			microphone.bdl[i].samples = MIC_BYTES / 2;
		}
	}
	result = DeviceSimpleOpen(d,name,0,r,flags);
	if(result) return result;

	/* Unmute the microphone ADC at unity gain. */
	IoWrite16(ac97.bar0 + 0x1e, 0);
	IoWrite8(ac97.bar1 + MIC_BASE + 0x0b, 2);
	IoWrite32(ac97.bar1 + MIC_BASE, (uint32_t)__builtin_cheri_address_get(microphone.bdl));
	__asm__ volatile("fence rw, rw" ::: "memory");
	IoWrite8(ac97.bar1 + MIC_BASE + 5, MIC_QUEUE - 1);
	microphone.head = 0;
	microphone.owner = r;
	r->flags |= AUDIO_CAPTURE_FLAG;
	IoWrite8(ac97.bar1 + MIC_BASE + 0x0b, 1);
	return 0;
}

static int MicRead(IORequest_t *r)
{
	r->actual = 0;
	if(r->length != MIC_BYTES ||
		!DeviceBufferValid(r->data,r->length,__CHERI_CAP_PERMISSION_PERMIT_STORE__))
		return DEVICE_EINVAL;

	uint64_t start, now;
	__asm__ volatile("rdtime %0":"=r"(start));
	AudioLock();
	while(microphone.owner == r)
	{
		unsigned reg = ac97.bar1 + MIC_BASE;
		unsigned civ = IoRead8(reg + 4);
		if(civ != microphone.head || (IoRead16(reg + 6) & 1))
		{
			__asm__ volatile("fence iorw, iorw" ::: "memory");
			uint8_t *dst = r->data;
			const uint8_t *src = microphone.samples + microphone.head * MIC_BYTES;
			for(unsigned i = 0; i < MIC_BYTES; ++i) dst[i] = src[i];
			IoWrite8(reg + 5, (microphone.head + MIC_QUEUE) % BDL_ENTRIES);
			microphone.head = (microphone.head + 1) % BDL_ENTRIES;
			r->actual = MIC_BYTES;
			AudioUnlock();
			return 0;
		}
		__asm__ volatile("rdtime %0":"=r"(now));
		if(now - start > 5000000) break;
		AudioUnlock();
		WaitWordUntil(&audio_sleep_word,0,now + 20000);
		AudioLock();
	}
	AudioUnlock();
	return DEVICE_ENOTSUP;
}

static int AudioOpen(Device_t *d, const char *name, unsigned long unit, IORequest_t *r, unsigned long flags)
{
	/* The hardware has one PCM queue and no mixer. Two buffers from one task
	 * share it; another player must wait for that task to close both. */
	if(unit == AUDIO_CAPTURE_UNIT)
	{
		AudioLock();
		int result = MicOpen(d,name,r,flags);
		AudioUnlock();
		return result;
	}
	if(unit == AUDIO_CONTROL_UNIT)
	{
		AudioLock();
		int result = Ac97HardwareInit();

		if(result == DEVICE_OK) result = DeviceSimpleOpen(d,name,0,r,flags);
		if(result == DEVICE_OK)r->flags |= AUDIO_CONTROL_FLAG;

		AudioUnlock();
		return result;
	}
	if(unit)return DEVICE_ENODEV;

	Task_t *task = CurrentTask();
	AudioLock();
	if(ac97.open_count && audio_owner != task)
	{
		AudioUnlock();
		return DEVICE_EBUSY;
	}
	if(Ac97HardwareInit() != DEVICE_OK)
	{
		AudioUnlock();
		return DEVICE_ENODEV;
	}
	int res = DeviceSimpleOpen(d,name,unit,r,flags);
	if(res == DEVICE_OK)
	{
		if(!ac97.open_count){ac97.queue_target=DMA_QUEUE_TARGET;ac97.priming=1;ac97.paused=0;}
		ac97.open_count++;
		audio_owner=task;
	}
	AudioUnlock();
	return res;
}

static int AudioClose(Device_t *d, IORequest_t *r)
{
	if(r && (r->flags&AUDIO_CAPTURE_FLAG))
	{
		AudioLock();
		int result = DeviceSimpleClose(d,r);
		if(!result && microphone.owner == r)
		{
			IoWrite8(ac97.bar1 + MIC_BASE + 0x0b, 2);
			microphone.owner = NULL;
			r->flags &= ~AUDIO_CAPTURE_FLAG;
		}
		AudioUnlock();
		return result;
	}
	if(r && (r->flags&AUDIO_CONTROL_FLAG))
	{
		int result = DeviceSimpleClose(d,r);

		if(result == DEVICE_OK) r->flags &= ~AUDIO_CONTROL_FLAG;

		return result;
	}
	int res = DeviceSimpleClose(d, r);
	if (res == DEVICE_OK) 
	{
		AudioLock();
		if (ac97.open_count > 0 && --ac97.open_count == 0) 
		{
			ac97.generation++;
			audio_owner=NULL;
			IoWrite8(ac97.bar1 + AC97_PO_CR, 0x00); /* Pausa DMA när ingen använder kortet */
		}
		AudioUnlock();
	}
	return res;
}

/* Queue backpressure must not busy-poll PCI while audio is already playing.
 * Sleep for 10 ms (below one 23 ms DMA period) and let other tasks run.
 * Drop the spinlock while
 * sleeping; a flush/close cancels this wait through the generation check. */
static int AudioWaitProgress(uint32_t generation)
{
	uint64_t now;__asm__ volatile("rdtime %0":"=r"(now));
	AudioUnlock();
	WaitWordUntil(&audio_sleep_word,0,now+100000);
	AudioLock();
	return generation==ac97.generation;
}

/* Caller owns ac97.lock. CIV/PICB measure DMA progress, not queued bytes. */
static uint64_t PlaybackPosition(void)
{
	if(ac97.priming)return 0;
	uint8_t civ = 0,again = 0;
	uint16_t remaining = 0;

	for(unsigned i = 0;i < 3;i++)
	{
		civ = IoRead8(ac97.bar1+AC97_PO_CIV);
		remaining = IoRead16(ac97.bar1+AC97_PO_PICB);
		again = IoRead8(ac97.bar1+AC97_PO_CIV);
		if(civ == again)break;
	}

	if (civ != again) return ac97.position;
	civ %= BDL_ENTRIES;
	while(ac97.position_civ != civ)
	{
		ac97.completed += ac97.slot_frames[ac97.position_civ];
		ac97.position_civ = (ac97.position_civ+1)%BDL_ENTRIES;
	}
	unsigned total = ac97.slot_frames[civ],left = remaining / 2;
	uint64_t position = ac97.completed + (left < total ? total - left : 0);

	if(position > ac97.submitted) position = ac97.submitted;
	if(position > ac97.position) ac97.position = position;

	return ac97.position;
}

static int AudioBeginIO(Device_t *d, IORequest_t *r)
{
	if (!r || r->device != d || !ac97.initialized) return DEVICE_EINVAL;

	if(r->flags&AUDIO_CAPTURE_FLAG)
		return r->error = r->command == AUDIO_CMD_CAPTURE ? MicRead(r) : DEVICE_ENOTSUP;

	if(r->command == AUDIO_CMD_GET_MASTER||r->command == AUDIO_CMD_SET_MASTER)
	{
		if(r->command == AUDIO_CMD_SET_MASTER && (r->offset>65536||r->length>1))return r->error=DEVICE_EINVAL;

		AudioLock();

		if(r->command == AUDIO_CMD_SET_MASTER)
		{
			master_volume = r->offset;
			master_muted = r->length;
			unsigned attenuation = (65536 - master_volume) * 31 / 65536;
			IoWrite16(ac97.bar0 + AC97_MASTER_VOL,master_muted||!master_volume ? 0x8000 : (attenuation<<8)|attenuation);
		}
		r->offset = master_volume;
		r->length = master_muted;
		r->actual = 0;
		r->error  = 0;
		AudioUnlock();

		return 0;
	}
	if(r->flags&AUDIO_CONTROL_FLAG)return r->error=DEVICE_ENOTSUP;
	if(r->command == AUDIO_CMD_POSITION)
	{
		AudioLock();
		r->actual = PlaybackPosition();
		r->offset = ac97.submitted;
		r->length = !ac97.priming && !ac97.paused && (IoRead8(ac97.bar1 + AC97_PO_CR)&1) && !(IoRead16(ac97.bar1 + AC97_PO_SR)&1);
		AudioUnlock();
		r->error  = 0;

		return 0;
	}
	if(r->command == AUDIO_CMD_SET_BUFFERING)
	{
		if(r->offset<2||r->offset>24)
		{
			r->actual = 0;
			r->error  = DEVICE_EINVAL;
			return r->error;
		}
		AudioLock();ac97.queue_target=(unsigned)r->offset;AudioUnlock();
		r->actual=0;r->error=0;return 0;
	}
	if(r->command == AUDIO_CMD_PAUSE||r->command == AUDIO_CMD_RESUME)
	{
		AudioLock();
		ac97.paused = r->command == AUDIO_CMD_PAUSE;

		uint8_t control = IoRead8(ac97.bar1+AC97_PO_CR);
		/* Resume an active stream, or let the writer finish priming it. */
		if (ac97.paused) IoWrite8(ac97.bar1+AC97_PO_CR,control & ~1u);
		else if (!ac97.priming) IoWrite8(ac97.bar1+AC97_PO_CR,control | 1u);
		AudioUnlock();
		r->actual = 0;
		r->error  = 0;
		return 0;
	}
	if(r->command == AUDIO_CMD_START)
	{
		AudioLock();
		if(ac97.priming && !ac97.paused && ac97.submitted)
		{
			ac97.priming = 0;
			IoWrite8(ac97.bar1 + AC97_PO_CR,1);
		}
		AudioUnlock();
		r->actual = 0;
		return r->error = DEVICE_OK;
	}
	if(r->command == AUDIO_CMD_DRAIN)
	{
		uint64_t started;__asm__ volatile("rdtime %0":"=r"(started));AudioLock();
		uint32_t generation=ac97.generation;

		/* Short clips can finish before filling the startup queue. */
		if(ac97.priming && !ac97.paused && ac97.tail_idx)
		{
			ac97.priming = 0;
			IoWrite8(ac97.bar1+AC97_PO_CR,1);
		}

		while((IoRead8(ac97.bar1+AC97_PO_CR)&1)&&!(IoRead16(ac97.bar1+AC97_PO_SR)&1))
		{
			uint64_t now;
			__asm__ volatile("rdtime %0":"=r"(now));
		
			if(now-started > 10000000)
			{
				AudioUnlock();
				r->error = DEVICE_ENOTSUP;
				return r->error;
			}
			if(!AudioWaitProgress(generation))
			{
				AudioUnlock();
				r->actual = 0;
				r->error  = DEVICE_ENODEV;
				return r->error;
			}
		}
		AudioUnlock();r->actual=0;r->error=0;return 0;
	}
	if(r->command == AUDIO_CMD_SET_VOL)
	{
		if(r->offset>65536)
		{
			r->error = DEVICE_EINVAL;
			return r->error;
		}
		unsigned attenuation=(65536-r->offset)*31/65536;AudioLock();
		IoWrite16(ac97.bar0+AC97_PCM_OUT_VOL,r->offset ? (attenuation<<8)|attenuation : 0x8000);
		AudioUnlock();
		r->error  =  0;
		r->actual = 0;
		return 0;
	}
	if (r->command == AUDIO_CMD_FLUSH) 
	{
		AudioLock();
		IoWrite8(ac97.bar1 + AC97_PO_CR, 0x02);
		while (IoRead8(ac97.bar1 + AC97_PO_CR) & 0x02) {}
		IoWrite32(ac97.bar1 + AC97_PO_BDBAR, (uint32_t)__builtin_cheri_address_get(ac97.bdl));
		ac97.tail_idx     = 0;
		ac97.position_civ = 0;
		ac97.submitted    = ac97.completed = ac97.position = 0;

		for (unsigned i = 0; i < BDL_ENTRIES; ++i) ac97.slot_frames[i] = 0;

		ac97.priming = 1;
		ac97.paused  = 0;
		ac97.generation++;

		r->error  = DEVICE_OK;
		r->actual = 0;

		AudioUnlock();
		return DEVICE_OK;
	}

	if (r->command != AUDIO_CMD_WRITE) 
	{
		r->error = DEVICE_ENOTSUP;
		r->actual = 0;
		return DEVICE_ENOTSUP;
	}

	/* Validera användarens CHERI-kapabilitet */
	if (r->length == 0 || (r->length % 4) != 0 || !DeviceBufferValid(r->data, r->length, __CHERI_CAP_PERMISSION_PERMIT_LOAD__)) 
	{
		r->error = DEVICE_EINVAL;
		r->actual = 0;
		return DEVICE_EINVAL;
	}

	const uint8_t *src = (const uint8_t *)r->data;
	size_t remaining = r->length;

	AudioLock();

	if(ac97.paused)
	{
		AudioUnlock();
		r->actual = 0;
		r->error  = DEVICE_EBUSY;
		return r->error;
	}

	uint32_t generation=ac97.generation;
	while (remaining > 0) 
	{
		/* Vänta om ringbufferten är full tills AC97 spelat förbi nuvarande CIV */
		uint64_t wait_started;__asm__ volatile("rdtime %0":"=r"(wait_started));
		while ((IoRead8(ac97.bar1 + AC97_PO_CR) & 0x01) && ((ac97.tail_idx+BDL_ENTRIES-IoRead8(ac97.bar1+AC97_PO_CIV))%BDL_ENTRIES)>=ac97.queue_target)
		{
			uint64_t now;__asm__ volatile("rdtime %0":"=r"(now));
			if(now-wait_started>10000000)
			{
				r->error  = DEVICE_ENOTSUP;
				r->actual = r->length-remaining;
				AudioUnlock();
				return r->error;
			}

			/* Rensa ev. avbrottsflaggor under väntan */
			uint16_t sr = IoRead16(ac97.bar1 + AC97_PO_SR);
			if (sr & 0x1C) IoWrite16(ac97.bar1 + AC97_PO_SR, sr & 0x1C);

			if(!AudioWaitProgress(generation))
			{
				r->error  = DEVICE_ENODEV;
				r->actual = r->length-remaining;
				AudioUnlock();
				return r->error;
			}
		}

		if((IoRead8(ac97.bar1+AC97_PO_CR)&1)&&(IoRead16(ac97.bar1+AC97_PO_SR)&1))ac97_underruns++;
		PlaybackPosition();
		uint8_t next_idx = (ac97.tail_idx + 1) % BDL_ENTRIES;
		size_t chunk = remaining > DMA_BUF_BYTES ? DMA_BUF_BYTES : remaining;
		uint8_t *dst = ac97.dma_buffers[ac97.tail_idx];

		/* PCM carries numeric samples, not capabilities. The descriptor
		 * advertises exactly chunk bytes, so its unused tail is not read. */

		if (((uintptr_t)src & 3) == 0) 
		{
			typedef uint32_t SampleWord __attribute__((may_alias));
			SampleWord *out = (SampleWord *)dst;
			const SampleWord *in = (const SampleWord *)src;
			for (size_t i = 0; i < chunk / 4; ++i) out[i] = in[i];
		} 
		else 
		{
			for (size_t i = 0; i < chunk; ++i) dst[i] = src[i];
		}

		ac97.bdl[ac97.tail_idx].samples = (uint16_t)(chunk / sizeof(int16_t));
		ac97.slot_frames[ac97.tail_idx] = chunk / 4;
		ac97.submitted                 += chunk / 4;
		__asm__ volatile("fence rw, rw" ::: "memory");

		IoWrite8(ac97.bar1 + AC97_PO_LVI, ac97.tail_idx);
		ac97.tail_idx = next_idx;
		unsigned queued=(ac97.tail_idx+BDL_ENTRIES-IoRead8(ac97.bar1+AC97_PO_CIV))%BDL_ENTRIES;

		/* Start with a reserve instead of exposing the first 23 ms block
		 * to desktop initialization/redraw latency. */

		if(ac97.priming ? queued>=ac97.queue_target : !(IoRead8(ac97.bar1+AC97_PO_CR)&1))
		{
			ac97.priming = 0;
			IoWrite8(ac97.bar1+AC97_PO_CR,1);
		}

		src += chunk;
		remaining -= chunk;
	}
	r->error  = DEVICE_OK;
	r->actual = r->length;
	AudioUnlock();
	return DEVICE_OK;
}

Device_t AudioDevice = {
	.library = {
		.name    = AUDIO_DRIVER_NAME,
		.version = 1
	},
	.Open    = AudioOpen,
	.Close   = AudioClose,
	.BeginIO = AudioBeginIO,
	.AbortIO = DeviceUnsupportedAbort
};

