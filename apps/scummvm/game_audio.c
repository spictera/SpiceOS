#include "devices/platform.audio/audio.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>

enum { BLOCKS = 8, SAMPLES = 1024 };
enum { AUDIO_PENDING, AUDIO_OPEN, AUDIO_CLOSED };
static Task_t task = {.tc_Name = "LureAudio"};
static _Alignas(4096) uint8_t stack[32768];
static int16_t pcm[BLOCKS][SAMPLES];
static uint32_t written, consumed, ending, state;
static volatile uint32_t signal;

static void WakeAudio(void)
{
	__atomic_add_fetch(&signal,1,__ATOMIC_RELEASE);
	WakeWord(&signal,1);
}

static void PlayAudio(void)
{
	IORequest_t io = {0};
	if (!OpenDevice(AUDIO_DEVICE_NAME,0,&io,0))
	{
		__atomic_store_n(&state,AUDIO_OPEN,__ATOMIC_RELEASE);
		while (!__atomic_load_n(&ending,__ATOMIC_ACQUIRE))
		{
			uint32_t update = __atomic_load_n(&signal,__ATOMIC_ACQUIRE);
			uint32_t read = __atomic_load_n(&consumed,__ATOMIC_RELAXED);
			if (read == __atomic_load_n(&written,__ATOMIC_ACQUIRE))
			{
				WaitWord(&signal,update);
				continue;
			}
			io.command = AUDIO_CMD_WRITE;
			io.data = pcm[read % BLOCKS];
			io.length = sizeof(pcm[0]);
			if (DoIO(&io)) break;
			__atomic_store_n(&consumed,read+1,__ATOMIC_RELEASE);
			io.command = AUDIO_CMD_START;
			if (DoIO(&io)) break;
		}
		CloseDevice(&io);
	}
	__atomic_store_n(&state,AUDIO_CLOSED,__ATOMIC_RELEASE);
}

int lure_audio_start(void)
{
	if (AddTask(&task,PlayAudio,stack,sizeof(stack),2)) return 1;
	__atomic_store_n(&state,AUDIO_CLOSED,__ATOMIC_RELEASE);
	return 0;
}

void lure_audio_stop(void)
{
	__atomic_store_n(&ending,1,__ATOMIC_RELEASE);
	WakeAudio();
}

int lure_audio_available(void)
{
	return __atomic_load_n(&state,__ATOMIC_ACQUIRE) != AUDIO_CLOSED;
}

void lure_audio_submit(const int16_t *samples)
{
	if (__atomic_load_n(&state,__ATOMIC_ACQUIRE) != AUDIO_OPEN) return;
	uint32_t write = __atomic_load_n(&written,__ATOMIC_RELAXED);
	if (write - __atomic_load_n(&consumed,__ATOMIC_ACQUIRE) >= BLOCKS) return;
	memcpy(pcm[write % BLOCKS],samples,sizeof(pcm[0]));
	__atomic_store_n(&written,write+1,__ATOMIC_RELEASE);
	WakeAudio();
}
