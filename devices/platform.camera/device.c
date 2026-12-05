#include "camera.h"
#include <devices/virtio.h>
#include <devices/driver.h>
#include <exec/internal.h>
#include <exec/execbase.h>

#define MIRROR_AVAILABLE (CAMERA_SHARED_BYTES / 4 - 2)
#define MIRROR_REQUEST (CAMERA_SHARED_BYTES / 4 - 1)
#define CAMERA_BAR 0x41000000u
static volatile uint32_t *mailbox;
static volatile uint32_t camera_lock;
static IORequest_t *owner, *voice_owner;
static uint32_t voice_request;
static uint32_t gesture_event;

static void Fence(void)
{
	__asm__ volatile("fence iorw, iorw" ::: "memory");
}

int RegisterPciCamera(void)
{
	void *root = __builtin_cheri_global_data_get();
	volatile uint32_t *ecam = __builtin_cheri_bounds_set_exact( __builtin_cheri_address_set(root, 0x30000000), 0x10000000);

	if (!__builtin_cheri_tag_get(ecam)) return DEVICE_OK;

	for (unsigned slot = 0; slot < 32; ++slot)
	{
		volatile uint32_t *cfg = ecam + (slot << 13);

		if (cfg[0] != 0x11101af4) continue; /* QEMU ivshmem-plain */

		volatile uint16_t *command = (volatile uint16_t *)cfg + 2;
		uint16_t previous_command = *command;
		uint32_t previous_low = cfg[6], previous_high = cfg[7];
		*command = previous_command & ~2u;
		cfg[6] = ~0u;
		cfg[7] = ~0u;
		Fence();

		if ((cfg[6] & ~15u) != (uint32_t)-CAMERA_SHARED_BYTES || cfg[7] != ~0u)
		{
			cfg[6] = previous_low;
			cfg[7] = previous_high;
			*command = previous_command;
			continue;
		}

		cfg[6] = CAMERA_BAR;
		cfg[7] = 0;
		*command = previous_command | 2u;
		Fence();
		mailbox = __builtin_cheri_bounds_set_exact( __builtin_cheri_address_set(root, CAMERA_BAR), CAMERA_SHARED_BYTES);

		if (!__builtin_cheri_tag_get(mailbox)) return DEVICE_OK;

		mailbox[1] = 0;
		mailbox[CAMERA_VOICE_REQUEST_OFFSET / 4] = 0;
		mailbox[MIRROR_REQUEST] = 0;
		Fence();
		return RegisterPlatformDevice("camera0", CAMERA_BAR, CAMERA_SHARED_BYTES);
	}
	return DEVICE_OK;
}

static int Open(Device_t *d, const char *name, unsigned long unit, IORequest_t *r, unsigned long flags)
{
	Lock(&camera_lock);
	if (unit == CAMERA_VOICE_UNIT)
	{
		int result = DEVICE_ENODEV;
		if (mailbox[CAMERA_VOICE_AVAILABLE_OFFSET / 4] == 1)
			result = voice_owner ? DEVICE_EBUSY : DeviceSimpleOpen(d,name,0,r,flags);
		if (!result)
		{
			voice_owner = r;
			r->offset = mailbox[CAMERA_VOICE_SEQUENCE_OFFSET / 4];
			if (!++voice_request) ++voice_request;
			mailbox[CAMERA_VOICE_REQUEST_OFFSET / 4] = voice_request;
			Fence();
		}
		Unlock(&camera_lock);
		return result;
	}
	int result = owner ? DEVICE_EBUSY : DeviceSimpleOpen(d,name,unit,r,flags);
	if (!result)
	{
		owner = r;
		r->offset = mailbox[0];
		gesture_event = mailbox[CAMERA_GESTURE_EVENT_OFFSET / 4];
		mailbox[1] = 1;
		Fence();
	}
	Unlock(&camera_lock);
	return result;
}

static int Close(Device_t *d, IORequest_t *r)
{
	Lock(&camera_lock);
	if (r && voice_owner == r)
	{
		int result = DeviceSimpleClose(d,r);
		if (!result)
		{
			mailbox[CAMERA_VOICE_REQUEST_OFFSET / 4] = 0;
			Fence();
			voice_owner = NULL;
		}
		Unlock(&camera_lock);
		return result;
	}
	int result = owner == r ? DeviceSimpleClose(d,r) : DEVICE_EINVAL;

	if (!result)
	{
		mailbox[1] = 0;
		Fence();
		owner = NULL;
	}

	Unlock(&camera_lock);
	return result;
}

static int PollVoice(IORequest_t *r)
{
	if (r->length < CAMERA_VOICE_TEXT_BYTES ||
		!DeviceBufferValid(r->data,CAMERA_VOICE_TEXT_BYTES,__CHERI_CAP_PERMISSION_PERMIT_STORE__))
		return DEVICE_EINVAL;
	Lock(&camera_lock);
	if (r != voice_owner || mailbox[CAMERA_VOICE_AVAILABLE_OFFSET / 4] != 1)
	{
		Unlock(&camera_lock);
		return DEVICE_ENODEV;
	}
	r->actual = mailbox[CAMERA_VOICE_STATUS_OFFSET / 4];
	((char *)r->data)[0] = 0;
	uint32_t seq = mailbox[CAMERA_VOICE_SEQUENCE_OFFSET / 4];
	if (seq && !(seq & 1) && seq != r->offset)
	{
		Fence();
		char *out = r->data;
		for (unsigned i = 0; i < CAMERA_VOICE_TEXT_BYTES / 4; ++i)
		{
			uint32_t word = mailbox[CAMERA_VOICE_TEXT_OFFSET / 4 + i];
			for (unsigned j = 0; j < 4; ++j) out[4*i+j] = word >> (8*j);
		}
		Fence();
		out[CAMERA_VOICE_TEXT_BYTES - 1] = 0;
		if (seq == mailbox[CAMERA_VOICE_SEQUENCE_OFFSET / 4]) r->offset = seq;
		else out[0] = 0;
	}
	Unlock(&camera_lock);
	return DEVICE_OK;
}

static int BeginIO(Device_t *d, IORequest_t *r)
{
	if (!r || r->device != d) return DEVICE_EINVAL;
	if (r->command == CAMERA_CMD_VOICE_POLL) return PollVoice(r);
	if (r->command == CAMERA_CMD_GESTURE_STATUS)
	{
		Lock(&camera_lock);
		int result = DEVICE_EINVAL;
		if (owner == r)
		{
			unsigned status = mailbox[CAMERA_GESTURE_STATUS_OFFSET / 4];
			r->actual = mailbox[CAMERA_GESTURE_AVAILABLE_OFFSET / 4] == 1 &&
				status <= CAMERA_HAND_FIST ? status : CAMERA_HAND_UNKNOWN;
			result = DEVICE_OK;
		}
		Unlock(&camera_lock);
		return result;
	}
	if (r->command == CAMERA_CMD_GESTURE)
	{
		Lock(&camera_lock);
		int result = DEVICE_EINVAL;
		if (owner == r)
		{
			r->actual = 0;
			r->length = mailbox[CAMERA_GESTURE_AVAILABLE_OFFSET / 4] == 1;
			uint32_t event = mailbox[CAMERA_GESTURE_EVENT_OFFSET / 4];
			if (r->length && event && event != gesture_event)
			{
				unsigned action = event & 255;
				if (action <= CAMERA_GESTURE_PALM) r->actual = action;
			}
			gesture_event = event;
			result = DEVICE_OK;
		}
		Unlock(&camera_lock);
		return result;
	}
	if (r->command == CAMERA_CMD_MIRROR)
	{
		Lock(&camera_lock);
		int result = DEVICE_ENOTSUP;

		if (owner == r && mailbox[MIRROR_AVAILABLE] == 1 && r->length <= 1)
		{
			mailbox[MIRROR_REQUEST] = r->length;
			Fence();
			result = DEVICE_OK;
		}

		Unlock(&camera_lock);
		return result;
	}
	if (r->command != IO_CMD_READ ||
		r->length < CAMERA_FRAME_BYTES ||
		!DeviceBufferValid(r->data, CAMERA_FRAME_BYTES, __CHERI_CAP_PERMISSION_PERMIT_STORE__))
		return DEVICE_EINVAL;

	Lock(&camera_lock);
	uint32_t seq = mailbox[0];
	r->actual = 0;

	if (owner == r && seq && !(seq & 1) && seq != r->offset)
	{
		Fence();
		uint8_t *out = r->data;
		for (unsigned i = 0; i < CAMERA_FRAME_BYTES / 4; ++i)
		{
			uint32_t pixels = mailbox[2 + i];
			for (unsigned j = 0; j < 4; ++j) out[4*i+j] = pixels >> (8*j);
		}
		Fence();
		if (seq == mailbox[0])
		{
			r->offset = seq;
			r->actual = CAMERA_FRAME_BYTES;
		}
	}
	Unlock(&camera_lock);
	return DEVICE_OK;
}

Device_t CameraDevice = {
	.library = {
		.name    = CAMERA_DEVICE_NAME, 
		.version = 1
	},
	.Open    = Open, 
	.Close   = Close, 
	.BeginIO = BeginIO, 
	.AbortIO = DeviceUnsupportedAbort
};
