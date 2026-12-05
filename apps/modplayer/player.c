#include "player.h"
#include "decoder.h"
#include "apps/common/runtime.h"
#include "apps/common/pcm_spectrum.h"
#include "libraries/dos_library.h"
#include "devices/platform.audio/audio.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <stdatomic.h>

#define BUFFER_FRAMES 1024
#define COMMANDS 8

typedef struct PlayCommand {Message_t message;atomic_uint busy;unsigned serial,track;char path[64];} PlayCommand;
static MessagePort_t *commands;
static Message_t wake;
static PlayCommand pool[COMMANDS];
static atomic_uint generation,volume=75,state,error_code,current_track,frames_played,status_serial,paused,spectrum;
static Task_t audio_task={.tc_Name="MODPlayer.audio"};
static _Alignas(65536) uint8_t audio_stack[65536];
static ModDecoder decoder;
static int16_t buffers[2][BUFFER_FRAMES*2];
static IORequest_t requests[2];static unsigned opened;
static void (*logger)(const char *);
static void CloseAudio(void)
{
	if(opened)
	{
		requests[0].command = AUDIO_CMD_FLUSH;
		DoIO(&requests[0]);
	}
	while(opened)
		CloseDevice(&requests[--opened]);
	ModDecoderUnload(&decoder);
}

static int OpenAudio(void)
{
	for(unsigned i=0;i<2;i++)
	{
		if(OpenDevice(AUDIO_DEVICE_NAME,0,&requests[i],0))
		{
			while(opened)CloseDevice(&requests[--opened]);return 0;
		}

		opened++;
		requests[i].command=AUDIO_CMD_WRITE;
		requests[i].data=buffers[i];
		requests[i].length=sizeof(buffers[i]);
	}
	return 1;
}

static int Load(const char *path)
{
	DOSLibrary_t *dos = (DOSLibrary_t *) OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
	if(!dos) return MOD_ERROR_FILE;

	DOSFile_t *file = dos->OpenFile(path,DOS_MODE_READ);

	unsigned char *data = NULL;
	int result = MOD_ERROR_FILE;

	if(file)
	{
		int64_t size = dos->SeekFile(file,0,2);
		if(size >= 1084 && size <= MOD_FILE_LIMIT && !dos->SeekFile(file,0,0))
		{
			data = AllocVec(size,MEMF_ANY);

			if(data)
			{
				size_t used = 0;
				while(used < (size_t)size)
				{
					int64_t n = dos->ReadFile(file,data+used,size-used);
					if(n <= 0)break;
					used += n;
				}
			  if(used == (size_t)size) result = ModDecoderLoad(&decoder,data,size)?0:MOD_ERROR_FORMAT;
			}
		}
		else 
			result = MOD_ERROR_FORMAT;
		dos->CloseFile(file);
	}

	if(data) FreeVec(data);

	CloseLibrary(&dos->library);

	return result;
}

static void AudioWorker(void)
{
	unsigned active = 0,serial = 0,cur = 0;
	unsigned was_paused = 0;
	uint32_t sleep_word = 0;

	for(;;)
	{
		if(active && serial != atomic_load_explicit(&generation,memory_order_acquire))
		{
			CloseAudio();
			active = 0;
			atomic_store(&state,MOD_STOPPED);
			if(logger) logger("MODPlayer: stopped\r\n");
		}

		Message_t *message;

		while((message=GetMsg(commands)))
		{
			if(message == &wake) continue;

			PlayCommand *command = (PlayCommand *)message;

			if(command->serial == atomic_load_explicit(&generation,memory_order_acquire))
			{
				CloseAudio();
				active = 0;
				atomic_store(&state,MOD_LOADING);
				atomic_store(&error_code,0);
				serial = command->serial;

				int error = Load(command->path);

				if(!error && serial == atomic_load(&generation) && !OpenAudio()) 
					error=MOD_ERROR_AUDIO;

				atomic_store(&current_track,command->track);
				atomic_store(&frames_played,0);
				atomic_store(&status_serial,serial);

				if(serial != atomic_load(&generation))
				{
					CloseAudio();
					atomic_store(&state,MOD_STOPPED);
				}
				else if(error)
				{
					CloseAudio();
					atomic_store(&error_code,error);
					atomic_store(&state,MOD_ERROR);
					if(logger)logger("MODPlayer: playback error\r\n");
				}
				else
				{
					active = 1;
					cur = was_paused = 0;
					atomic_store(&spectrum,0);
					atomic_store(&state,MOD_PLAYING);
					if(logger)
					{
						logger("MODPlayer: playing ");
						logger(command->path);
						logger("\r\n");
					}
				}
			}
			atomic_store_explicit(&command->busy,0,memory_order_release);
		}

		if(!active)
		{
			WaitPort(commands);
			continue;
		}

		if(atomic_load(&paused))
		{
			if(!was_paused)
			{
				requests[0].command = AUDIO_CMD_PAUSE;
				DoIO(&requests[0]);
				was_paused = 1;
				atomic_store(&state,MOD_PAUSED);
			}
			uint64_t now;
			__asm__ volatile("rdtime %0":"=r"(now));
			WaitWordUntil(&sleep_word,0,now+100000);
			continue;
		}
		if(was_paused)
		{
			requests[0].command = AUDIO_CMD_RESUME;
			DoIO(&requests[0]);
			was_paused = 0;
			atomic_store(&state,MOD_PLAYING);
		}
		unsigned gain = atomic_load_explicit(&volume,memory_order_relaxed);
		ModDecoderFill(&decoder,buffers[cur],BUFFER_FRAMES,gain);

		if(serial != atomic_load_explicit(&generation,memory_order_acquire))
			continue;

		requests[cur].command = AUDIO_CMD_WRITE;
		requests[cur].length = sizeof(buffers[cur]);

		if(DoIO(&requests[cur]))
		{
			CloseAudio();
			active = 0;
			atomic_store(&error_code,MOD_ERROR_WRITE);
			atomic_store(&state,MOD_ERROR);
			continue;
		}

		if(!cur)atomic_store(&spectrum,PCMSpectrum(buffers[cur],BUFFER_FRAMES));
		requests[cur].command = AUDIO_CMD_POSITION;
		if(!DoIO(&requests[cur]))atomic_store(&frames_played,(unsigned)requests[cur].actual);
		cur^=1;

		if(decoder.state.loopcount)
		{
			requests[0].command = AUDIO_CMD_DRAIN;
			int drained = DoIO(&requests[0]);
			CloseAudio();
			active = 0;
			atomic_store(&state,serial == atomic_load(&generation) && !drained?MOD_FINISHED:MOD_STOPPED);

			if(logger) logger("MODPlayer: track finished\r\n");
		}
	}
}

int ModPlayerInit(void (*log)(const char *))
{
	if(commands) return 1;

	logger = log;
	commands = CreateMsgPort();

	if(!commands) return 0;
	if(!AddTask(&audio_task,AudioWorker,audio_stack,sizeof(audio_stack),4))
	{
		DeleteMsgPort(commands);
		commands = NULL;
		return 0;
	}

	return 1;
}

int ModPlayerPlay(const char *path,unsigned track)
{
	if(!commands || !path || strlen(path) >= sizeof(pool[0].path))
		return 0;

	for(unsigned i = 0;i < COMMANDS;i++)
		if(!atomic_load_explicit(&pool[i].busy,memory_order_acquire))
		{
			PlayCommand *command = &pool[i];
			strcpy(command->path,path);
			atomic_store(&paused,0);
			command->track  = track;
			command->serial = atomic_fetch_add_explicit(&generation,1,memory_order_acq_rel) + 1;
			atomic_store_explicit(&command->busy,1,memory_order_release);

			if(PutMsg(commands,&command->message))
				return 1;

			atomic_store(&command->busy,0);

			return 0;
	}
	return 0;
}

void ModPlayerPause(void)
{
	unsigned current = atomic_load(&state);
	if(current == MOD_PLAYING || current == MOD_PAUSED)
		atomic_fetch_xor(&paused,1);
}

uint32_t ModPlayerSpectrum(void)
{
	return atomic_load(&spectrum);
}

void ModPlayerStop(void)
{
	atomic_store(&paused,0);
	atomic_store(&state,MOD_STOPPED);
	atomic_store(&frames_played,0);
	atomic_store(&error_code,0);
	atomic_fetch_add_explicit(&generation,1,memory_order_release);

	if(commands)
		PutMsg(commands,&wake);
}

void ModPlayerVolume(unsigned percent)
{
		atomic_store_explicit(&volume,percent>100?100:percent,memory_order_relaxed);
}

ModPlayerStatus ModPlayerGetStatus(void)
{
	return (ModPlayerStatus)
	{
		atomic_load(&state),
		atomic_load(&error_code),
		atomic_load(&current_track),
		atomic_load(&frames_played),
		atomic_load(&status_serial)};
}
