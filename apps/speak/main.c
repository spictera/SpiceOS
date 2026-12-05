#include <exec/devices.h>
#include <exec/execbase.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <exec/types.h>
#include <proto/exec.h>
#include <devices/platform.audio/audio.h>
#include <stdio.h>
#include <devices/narrator.h>
#include <espeak-ng/speak_lib.h>
#include <stdint.h>
#include <string.h>
#include <libc/newlib/exec_startup.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <libraries/dos_library.h>

static MessagePort_t *narrator_port;
static IORequest_t *ahi_req;
static int synth_audio_error;
static volatile uint32_t narrator_open_count;

static int BufferReadable(const void *p, size_t bytes)
{
	if (!p || !__builtin_cheri_tag_get(p) || __builtin_cheri_sealed_get(p))
		return 0;
	if ((__builtin_cheri_perms_get(p) & __CHERI_CAP_PERMISSION_PERMIT_LOAD__) != __CHERI_CAP_PERMISSION_PERMIT_LOAD__)
		return 0;
	uint64_t a = __builtin_cheri_address_get(p);
	uint64_t b = __builtin_cheri_base_get(p);
	size_t n = __builtin_cheri_length_get(p);
	return a >= b && a - b <= n && bytes <= n - (a - b);
}

/* eSpeak produces 22050 Hz mono int16_t; ahi.device expects 44100 Hz stereo int16_t */
static int NarratorSynthCallback(short *wav, int numsamples, espeak_EVENT *events)
{
	(void)events;
	if (!wav || numsamples <= 0)
		return 0;

	int16_t stereo_buf[1024 * 4];
	int offset = 0;

	while (offset < numsamples) 
	{
		int chunk = numsamples - offset;
		if (chunk > 1024)
			chunk = 1024;

		for (int i = 0; i < chunk; i++) 
		{
			int16_t s = wav[offset + i];
			stereo_buf[i * 4 + 0] = s;
			stereo_buf[i * 4 + 1] = s;
			int next = offset + i + 1;
			int16_t midpoint = next < numsamples ? (s + wav[next]) / 2 : s;
			stereo_buf[i * 4 + 2] = midpoint;
			stereo_buf[i * 4 + 3] = midpoint;
		}

		ahi_req->command = AUDIO_CMD_WRITE;
		ahi_req->data    = stereo_buf;
		ahi_req->length  = (size_t)chunk * 4 * sizeof(int16_t);
		ahi_req->offset  = 0;
		int err = DoIO(ahi_req);
		if (err != 0)
		{
			synth_audio_error = err;
			return 1; /* Abort synthesis if audio device errors */
		}

		offset += chunk;
	}
	return 0;
}

static int NarratorOpen(Device_t *d, const char *name, unsigned long unit, IORequest_t *r, unsigned long flags)
{
	(void)name;
	(void)flags;
	if (unit != 0)
		return DEVICE_ENODEV;
	if (!r || r->device || r->message.queued)
		return DEVICE_EINVAL;
	r->device = d;
	__atomic_add_fetch(&narrator_open_count, 1, __ATOMIC_RELAXED);
	return DEVICE_OK;
}

static int NarratorClose(Device_t *d, IORequest_t *r)
{
	if (!r || r->device != d || r->message.queued)
		return DEVICE_EINVAL;
	r->device = NULL;
	__atomic_sub_fetch(&narrator_open_count, 1, __ATOMIC_RELAXED);
	return DEVICE_OK;
}

static int NarratorBeginIO(Device_t *d, IORequest_t *r)
{
	fprintf(stderr, "NarratorBeginIO: cmd=%u\r\n", r ? r->command : 999);

	if (!r || r->device != d)
	{
		fprintf(stderr, "NarratorBeginIO: return DEVICE_EINVAL\r\n");
		return DEVICE_EINVAL;
	}

	if (r->command == NARRATOR_CMD_FLUSH) 
	{
		fprintf(stderr, "NarratorBeginIO: NARRATOR_CMD_FLUSH: return DEVICE_OK\r\n");
		r->actual = 0;
		r->error  = DEVICE_OK;
		return DEVICE_OK;
	}

	if (r->command != NARRATOR_CMD_WRITE) 
	{
		fprintf(stderr, "NarratorBeginIO: NARRATOR_CMD_WRITE: return DEVICE_ENOTSUP\r\n");
		r->actual = 0;
		r->error  = DEVICE_ENOTSUP;
		return DEVICE_ENOTSUP;
	}

	if (r->length == 0) 
	{
		fprintf(stderr, "NarratorBeginIO: length=0: return DEVICE_OK\r\n");
		r->actual = 0;
		r->error  = DEVICE_OK;
		return DEVICE_OK;
	}

	if (!BufferReadable(r->data, r->length)) 
	{
		fprintf(stderr, "NarratorBeginIO: BufferReadable: return DEVICE_EINVAL\r\n");
		r->actual = 0;
		r->error  = DEVICE_EINVAL;
		return DEVICE_EINVAL;
	}

	if (!r->message.reply_port) 
	{
		fprintf(stderr, "NarratorBeginIO: reply_port: return DEVICE_EINVAL\r\n");
		r->actual = 0;
		r->error  = DEVICE_EINVAL;
		return DEVICE_EINVAL;
	}

	/* Hand the request to the narrator worker task (which owns the newlib/eSpeak
	 * context) and wait for ReplyMsg() on the caller's reply_port before returning
	 * from synchronous DoIO(). */

	if (!PutMsg(narrator_port, &r->message))
	{
		r->actual = 0;
		r->error = DEVICE_EBUSY;
		return r->error;
	}
	WaitPort(r->message.reply_port);
	GetMsg(r->message.reply_port);
	return r->error;
}

static int NarratorAbortIO(Device_t *d, IORequest_t *r)
{
	(void)d;
	(void)r;
	return DEVICE_EINVAL;
}

static Device_t NarratorDevice = {
	.library = {
		.name    = NARRATOR_DEVICE_NAME,
		.version = 1
	},
	.Open    = NarratorOpen,
	.Close   = NarratorClose,
	.BeginIO = NarratorBeginIO,
	.AbortIO = NarratorAbortIO
};

int _stat(const char *path, struct stat *st)
{
	if (!path || !st)
		return -1;

	/* 1. Try opening as a regular file via newlib stdio/fd */
	int fd = open(path, O_RDONLY);
	if (fd >= 0) 
	{
		int res = fstat(fd, st);
		close(fd);
		return res;
	}

	/* 2. eSpeak also calls stat() on directories (e.g. "/espeak/espeak-ng-data").
	 * Check via dos.library's OpenDir / CloseDir. */
	DOSLibrary_t *__capability dos = (DOSLibrary_t *__capability)OpenLibrary(DOS_LIBRARY_NAME, 1);
	if (dos) 
	{
		DOSDirectory_t *dir = dos->OpenDir(path);
		if (dir) 
		{
			dos->CloseDir(dir);
			CloseLibrary((Library_t *)dos);
			memset(st, 0, sizeof(*st));
			st->st_mode = S_IFDIR | 0755;
			return 0;
		}
		CloseLibrary((Library_t *)dos);
	}

	return -1;
}

static int NarratorSpeak(const char *text, size_t length)
{
	int result = OpenDevice(AUDIO_DEVICE_NAME, 0, ahi_req, 0);
	if (result != DEVICE_OK) return result;

	synth_audio_error = DEVICE_OK;
	espeak_ERROR spoken = espeak_Synth(text, length + 1, 0, POS_CHARACTER, 0, espeakCHARS_UTF8, NULL, NULL);
	result = synth_audio_error;

	if (result == DEVICE_OK && spoken != EE_OK)
		result = DEVICE_ENOTSUP;
	if (result == DEVICE_OK)
	{
		ahi_req->command = AUDIO_CMD_DRAIN;
		ahi_req->data = NULL;
		ahi_req->length = 0;
		result = DoIO(ahi_req);
	}
	CloseDevice(ahi_req);
	return result;
}

static int narrator_main(int argc, char **argv)
{
	fprintf(stderr, "Narrator: initializing eSpeak NG\r\n");
	int sample_rate = espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 60, "/espeak", espeakINITIALIZE_DONT_EXIT);
	if (sample_rate != 22050)
	{
		fprintf(stderr, "Narrator: expected 22050 Hz from eSpeak, got %d\r\n", sample_rate);
		return 1;
	}

	espeak_SetSynthCallback(NarratorSynthCallback);
	espeak_ERROR voice = espeak_SetVoiceByName("en");
	if (voice != EE_OK)
	{
		espeak_VOICE spec = {0};
		spec.languages = "en";
		voice = espeak_SetVoiceByProperties(&spec);
	}
	if (voice != EE_OK)
	{
		fprintf(stderr, "Narrator: could not load the English voice\r\n");
		espeak_Terminate();
		return 1;
	}
	espeak_SetParameter(espeakRATE, 165, 0);
	espeak_SetParameter(espeakPITCH, 50, 0);
	espeak_SetParameter(espeakRANGE, 60, 0);

	narrator_port = CreateMsgPort();
	MessagePort_t *audio_reply = CreateMsgPort();
	ahi_req = audio_reply ? CreateIORequest(audio_reply) : NULL;

	if (!narrator_port || !ahi_req)
	{
		if (ahi_req) DeleteIORequest(ahi_req);
		if (audio_reply) DeleteMsgPort(audio_reply);
		if (narrator_port) DeleteMsgPort(narrator_port);
		espeak_Terminate();
		fprintf(stderr, "Narrator: device setup failed\r\n");
		return 1;
	}

	AddDevice(&NarratorDevice);
	fprintf(stderr, "Narrator: narrator.device ready (English voice)\r\n");

	if (argc > 1 && strcmp(argv[1], "--greet") == 0)
	{
		static const char greeting[] = "Welcome to SpiceOS on CHERI RISC-V.";
		fprintf(stderr, "Narrator: starting boot greeting\r\n");
		int result = NarratorSpeak(greeting, sizeof(greeting) - 1);
		fprintf(stderr, "Narrator: boot greeting finished (%d)\r\n", result);
	}

	for (;;)
	{
		WaitPort(narrator_port);
		Message_t *msg;
		while ((msg = GetMsg(narrator_port)) != NULL)
		{
			IORequest_t *req = (IORequest_t *)msg;
			char text[4096];
			size_t length = req->length < sizeof(text) ? req->length : sizeof(text) - 1;
			memcpy(text, req->data, length);
			text[length] = 0;
			req->error = NarratorSpeak(text, length);
			req->actual = req->error == DEVICE_OK ? length : 0;
			ReplyMsg(&req->message);
		}
	}
}

int app_main(int argc, char **argv)
{
	return SpiceOSNewlibRunMain(argc, argv, narrator_main);
}

