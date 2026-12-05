#include "whisper.h"
#include "voice.h"
#include <devices/platform.audio/audio.h>
#include <devices/platform.camera/camera.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include "libc/newlib/exec_startup.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAMPLE_RATE 16000u
#define MAX_SAMPLES (SAMPLE_RATE * 60u)

static uint32_t ReadLE(const unsigned char *bytes, unsigned width)
{
	uint32_t value = 0;
	for (unsigned i = 0; i < width; i++) value |= (uint32_t)bytes[i] << (8 * i);
	return value;
}

static float *ReadWave(FILE *file, int *count)
{
	unsigned char header[16];
	if (fread(header, 1, 12, file) != 12 ||
		memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4)) return NULL;

	uint32_t remaining = ReadLE(header + 4, 4);
	if (remaining < 4) return NULL;
	remaining -= 4;
	int valid_format = 0;
	while (remaining >= 8 && fread(header, 1, 8, file) == 8)
	{
		uint32_t size = ReadLE(header + 4, 4);
		remaining -= 8;
		if ((uint64_t)size + (size & 1) > remaining) return NULL;

		if (!memcmp(header, "fmt ", 4))
		{
			if (size < 16 || fread(header, 1, 16, file) != 16) return NULL;
			valid_format = ReadLE(header, 2) == 1 && ReadLE(header + 2, 2) == 1 &&
				ReadLE(header + 4, 4) == SAMPLE_RATE && ReadLE(header + 14, 2) == 16;
			size -= 16;
			remaining -= 16;
		}
		else if (!memcmp(header, "data", 4))
		{
			if (!valid_format || !size || size % 2 || size / 2 > MAX_SAMPLES) return NULL;
			size_t samples = size / 2;
			float *pcm = malloc(samples * sizeof(*pcm));
			if (!pcm) return NULL;
			unsigned char buffer[4096];
			for (size_t i = 0; i < samples;)
			{
				size_t batch = samples - i;
				if (batch > sizeof(buffer) / 2) batch = sizeof(buffer) / 2;
				if (fread(buffer, 2, batch, file) != batch)
				{
					free(pcm);
					return NULL;
				}
				for (size_t j = 0; j < batch; j++)
				{
					int sample = (int)ReadLE(buffer + 2*j, 2);
					if (sample >= 32768) sample -= 65536;
					pcm[i + j] = sample / 32768.0f;
				}
				i += batch;
			}
			*count = (int)samples;
			return pcm;
		}
		size += size & 1;
		if (size > INT32_MAX || fseek(file, (long)size, SEEK_CUR)) return NULL;
		remaining -= size;
	}
	return NULL;
}

static int Transcribe(int argc, char **argv)
{
	if (argc != 3)
	{
		fprintf(stderr, "Usage: whisper model.bin speech.wav\n");
		return 1;
	}
	FILE *file = fopen(argv[2], "rb");
	int count = 0;
	float *samples = file ? ReadWave(file, &count) : NULL;
	if (file) fclose(file);
	if (!samples)
	{
		fprintf(stderr, "whisper: expected a 16 kHz mono PCM16 WAV, up to 60 seconds\n");
		return 1;
	}

	struct whisper_context_params options = whisper_context_default_params();
	options.use_gpu = false;
	struct whisper_context *context = whisper_init_from_file_with_params(argv[1], options);
	if (!context)
	{
		free(samples);
		return 1;
	}

	struct whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
	params.n_threads = 1;
	/* Avoid computing the full 30-second encoder context for a short WAV.
	 * Keep a second of padding and the model default for long clips. */
	int frame_samples = 2 * WHISPER_HOP_LENGTH;
	int frames = (count + frame_samples - 1) / frame_samples + SAMPLE_RATE / frame_samples;
	if (frames < whisper_model_n_audio_ctx(context)) params.audio_ctx = frames;
	params.print_progress = false;
	params.print_timestamps = false;
	params.print_realtime = false;
	int result = whisper_full(context, params, samples, count);
	if (!result)
	{
		for (int i = 0; i < whisper_full_n_segments(context); i++)
			puts(whisper_full_get_segment_text(context, i));
		puts("whisper: transcription complete");
	}
	whisper_free(context);
	free(samples);
	return result != 0;
}

/* Keep recognition off the UI task and hold the microphone only while
 * listening. A bounded utterance ends after 300 ms of quiet. */
#define VOICE_FRAMES 160
#define VOICE_BLOCK 320
#define VOICE_PREROLL 4
#define VOICE_MIN_DECODE_BLOCKS 60

static const VoiceHost *voice_host;

static void Normalize(char *command, size_t capacity, const char *text)
{
	size_t used = 0;
	int space = 0;
	while(*text && used + 1 < capacity)
	{
		unsigned char ch = *text++;
		if(ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
		if(ch >= 'a' && ch <= 'z')
		{
			if(space && used)
			{
				if(used + 2 >= capacity) break;
				command[used++] = ' ';
			}
			command[used++] = ch;
			space = 0;
		}
		else space = 1;
	}
	command[used] = 0;
}

static bool MatchesCommand(const char *text, const char *command)
{
	size_t length = strlen(command);
	unsigned copies = 0;
	while (!strncmp(text,command,length))
	{
		text += length;
		if (!*text || !strcmp(text," please")) return true;
		if (*text++ != ' ') return false;
		++copies;
	}
	/* Whisper can repeat a short command until the token or text limit. */
	size_t tail = strlen(text);
	return copies >= 2 && tail < length && !strncmp(text,command,tail);
}

static int MatchSpeech(const char *text, bool armed)
{
	fprintf(stderr,"VoiceControl: heard \"%s\"\n",text);
	char normalized[96];
	Normalize(normalized,sizeof(normalized),text);
	const char *command = normalized;
	static const char *const wake[] = {
		"hey spice", "hey spices", "hey spice shell", "hey spiceshell",
		"hi spice", "hi spices", "hi spice shell", "hi spiceshell",
		"hey space", "hi space", "okay space", "ok space",
		"ok spice", "okay spice", "okay spices", "ok spices",
		"okay spice shell", "okay spiceshell", "ok spice shell", "ok spiceshell"
	};
	/* Try the longest matching name first so "Spice Shell" consumes both words. */
	size_t prefix = 0;
	for (unsigned i = 0; i < sizeof(wake)/sizeof(wake[0]); ++i)
	{
		size_t length = strlen(wake[i]);
		if (length > prefix && !strncmp(command,wake[i],length) &&
			(command[length] == 0 || command[length] == ' ')) prefix = length;
	}
	if (prefix)
	{
		command += prefix;
		if (!*command) return VOICE_WAKE;
		++command;
		/* The decoder can start to repeat the wake phrase at the end of a
		 * segment. Match the complete command before the repeated prefix. */
		const char *repeat = NULL;
		for (unsigned i = 0; i < sizeof(wake)/sizeof(wake[0]); ++i)
		{
			const char *match = strstr(command,wake[i]);
			if (match && match > command && match[-1] == ' ' &&
				(match[strlen(wake[i])] == 0 || match[strlen(wake[i])] == ' ') &&
				(!repeat || match < repeat)) repeat = match;
		}
		if (repeat) normalized[repeat - normalized - 1] = 0;
	}
	else if (!armed) return 0;

	if (!strncmp(command,"please ",7)) command += 7;
	static const struct { const char *text; enum VoiceEvent event; } commands[] = {
		{"open browser", 		VOICE_OPEN_BROWSER}, 
		{"open the browser", 		VOICE_OPEN_BROWSER},
		{"open spice net", 		VOICE_OPEN_BROWSER}, 
		{"open spicenet", 		VOICE_OPEN_BROWSER},
		{"notepad", 			VOICE_OPEN_NOTEPAD}, 
		{"note pad", 			VOICE_OPEN_NOTEPAD},
		{"open notepad", 		VOICE_OPEN_NOTEPAD}, 
		{"open note pad", 		VOICE_OPEN_NOTEPAD},
		{"open the notepad", 		VOICE_OPEN_NOTEPAD}, 
		{"open the note pad", 		VOICE_OPEN_NOTEPAD},
		{"volume up", 			VOICE_VOLUME_UP}, 
		{"turn up the volume", 		VOICE_VOLUME_UP},
		{"raise the volume", 		VOICE_VOLUME_UP}, 
		{"increase volume", 		VOICE_VOLUME_UP},
		{"volume down", 		VOICE_VOLUME_DOWN}, 
		{"turn down the volume", 	VOICE_VOLUME_DOWN},
		{"lower the volume", 		VOICE_VOLUME_DOWN}, 
		{"decrease volume", 		VOICE_VOLUME_DOWN},
		{"mute", 			VOICE_MUTE}, 
		{"mute audio", 			VOICE_MUTE},
		{"unmute", 			VOICE_UNMUTE}, 
		{"unmute audio", 		VOICE_UNMUTE},
		{"turn sound back on", 		VOICE_UNMUTE},
		{"play pause", 			VOICE_PLAY_PAUSE}, 
		{"toggle playback", 		VOICE_PLAY_PAUSE},
		{"todel playback", 		VOICE_PLAY_PAUSE},
		{"start gestures", 		VOICE_START_GESTURES}, 
		{"star gestures", 		VOICE_START_GESTURES},
		{"activate gestures", 		VOICE_START_GESTURES},
		{"stop gestures", 		VOICE_STOP_GESTURES}, 
		{"disable gestures", 		VOICE_STOP_GESTURES},
		{"swipe left", 			VOICE_SWIPE_LEFT}, 
		{"previous track", 		VOICE_SWIPE_LEFT},
		{"swipe right",			VOICE_SWIPE_RIGHT}, 
		{"next track", 			VOICE_SWIPE_RIGHT},
		{"swipe up", 			VOICE_SWIPE_UP}, 
		{"start casting", 		VOICE_SWIPE_UP},
		{"swipe down", 			VOICE_SWIPE_DOWN}, 
		{"stop casting", 		VOICE_SWIPE_DOWN},
		{"clockwise", 			VOICE_VOLUME_UP}, 
		{"rotate clockwise",        	VOICE_VOLUME_UP},
		{"rotating clockwise",      	VOICE_VOLUME_UP},
		{"anticlockwise",           	VOICE_VOLUME_DOWN}, 
		{"anti clockwise",          	VOICE_VOLUME_DOWN},
		{"counterclockwise",        	VOICE_VOLUME_DOWN}, 
		{"counter clockwise",       	VOICE_VOLUME_DOWN},
		{"rotate anticlockwise",    	VOICE_VOLUME_DOWN}, 
		{"rotate anti clockwise",   	VOICE_VOLUME_DOWN},
		{"rotate counterclockwise", 	VOICE_VOLUME_DOWN}, 
		{"rotate counter clockwise",	VOICE_VOLUME_DOWN},
		{"rotating anticlockwise",  	VOICE_VOLUME_DOWN}, 
		{"rotating anti clockwise", 	VOICE_VOLUME_DOWN}
	};
	for (unsigned i = 0; i < sizeof(commands)/sizeof(commands[0]); ++i)
		if (MatchesCommand(command,commands[i].text)) return commands[i].event;
	return prefix ? VOICE_WAKE : VOICE_COMMAND_MISSED;
}

/* Count 20 ms capture blocks so a delayed QEMU callback cannot compress
 * or stretch the measured interval between claps. */
typedef struct {
	unsigned block, onset, previous, noise, quiet, settled;
} ClapState;

static int DetectClaps(ClapState *clap, unsigned peak, unsigned mean)
{
	unsigned block = ++clap->block;
	unsigned quiet_limit = 100 + 2 * clap->noise;
	if (clap->onset)
	{
		unsigned age = block - clap->onset;
		if (mean <= quiet_limit && peak < 1000 + 4 * clap->noise) ++clap->settled;
		else clap->settled = 0;
		if (clap->settled >= 3 && age <= 9)
		{
			unsigned onset = clap->onset;
			unsigned interval = onset - clap->previous;
			clap->onset = 0;
			clap->quiet = 3;
			if (clap->previous && interval >= 10 && interval <= 32)
			{
				clap->previous = 0;
				clap->quiet = 0;
				return VOICE_DOUBLE_CLAP;
			}
			if (clap->previous && interval < 10)
			{
				clap->previous = 0;
				return 0;
			}
			clap->previous = onset;
			return VOICE_FIRST_CLAP;
		}
		if (age > 9) clap->onset = clap->previous = clap->settled = 0;
		return 0;
	}
	if (clap->quiet >= 3 && peak >= 1400 && peak >= 8 * clap->noise &&
		mean >= clap->noise + 18 && peak >= 3 * mean)
	{
		clap->onset = block;
		clap->quiet = clap->settled = 0;
		return 0;
	}
	if (mean <= quiet_limit || clap->quiet == 0)
		clap->noise = (7 * clap->noise + mean + 4) / 8;
	if (mean <= quiet_limit)
	{
		if (clap->quiet < 3) ++clap->quiet;
	}
	else clap->quiet = 0;
	return 0;
}

static bool VoiceInferencePause(void *data)
{
	uint64_t *next_pause = data;
	uint64_t now;
	static volatile uint32_t inference_wait;
	if (voice_host->enabled() != VOICE_SPEECH) return true;
	__asm__ volatile("rdtime %0":"=r"(now));
	if (now >= *next_pause)
	{
		/* Give the desktop time to run between batches of model operations. */
		WaitWordUntil(&inference_wait,0,now + 20000);
		*next_pause = now + 200000;
	}
	return voice_host->enabled() != VOICE_SPEECH;
}

static int Listen(struct whisper_context *context, float *samples, uint64_t deadline, ClapState *clap)
{
	int mode = voice_host->enabled();
	if (!mode) return 0;
	IORequest_t input = {0};
	int16_t pcm[AUDIO_CAPTURE_FRAMES * 2];
	if(OpenDevice(AUDIO_DEVICE_NAME,AUDIO_CAPTURE_UNIT,&input,0)) return -1;
	input.command = AUDIO_CMD_CAPTURE;
	input.data = pcm;
	input.length = sizeof(pcm);
	unsigned blocks = 0, quiet = 0, buffered = 0, speech_blocks = 0;
	int result = 0;
	while(blocks < VOICE_FRAMES && voice_host->enabled() == mode)
	{
		uint64_t now;
		__asm__ volatile("rdtime %0":"=r"(now));
		if(deadline && now >= deadline) break;
		if(DoIO(&input)) { result = -1; break; }

		unsigned signal[2] = {0}, peak = 0;
		for (unsigned i = 0; i < AUDIO_CAPTURE_FRAMES * 2; ++i)
		{
			unsigned amplitude = abs(pcm[i]);
			signal[i % 2] += amplitude;
			if (amplitude > peak) peak = amplitude;
		}
		unsigned mean = (signal[0] + signal[1]) / (AUDIO_CAPTURE_FRAMES * 2);
		voice_host->notify(peak >= 1000 ? VOICE_MIC_SOUND : peak ? VOICE_MIC_QUIET : VOICE_MIC_SILENT);
		int clap_event = mode == VOICE_CLAPS ? DetectClaps(clap,peak,mean) : 0;
		if (clap_event == VOICE_FIRST_CLAP) voice_host->notify(clap_event);
		if (clap_event == VOICE_DOUBLE_CLAP)
		{
			result = VOICE_DOUBLE_CLAP;
			break;
		}
		if (!context) continue;
		unsigned channel = signal[1] > signal[0];
		bool speaking = signal[channel] / AUDIO_CAPTURE_FRAMES > 180;
		bool preroll = !blocks && (!speaking || clap->onset || clap_event);
		if (preroll)
		{
			if (buffered == VOICE_PREROLL)
			{
				memmove(samples,samples + VOICE_BLOCK,(VOICE_PREROLL - 1) * VOICE_BLOCK * sizeof(*samples));
				--buffered;
			}
		}
		else if (!blocks) blocks = buffered;

		float *dst = samples + (blocks ? blocks : buffered) * VOICE_BLOCK;
		for (unsigned i = 0; i < VOICE_BLOCK; ++i)
		{
			unsigned input = 6*i + channel;
			int sum = pcm[input] + pcm[input + 2] + pcm[input + 4];
			dst[i] = sum / 98304.0f;
		}
		if (preroll)
		{
			++buffered;
			continue;
		}
		if (speaking)
		{
			quiet = 0;
			++speech_blocks;
		}
		else ++quiet;
		++blocks;
		if(quiet >= 15) break;
	}
	CloseDevice(&input);
	if(result) return result;
	if(!context || speech_blocks < 6 || voice_host->enabled() != VOICE_SPEECH) return 0;

	/* Whisper skips inputs around one second or shorter. Preserve short
	 * wake phrases and commands by padding only after capture has ended. */
	if (blocks < VOICE_MIN_DECODE_BLOCKS)
	{
		memset(samples + blocks * VOICE_BLOCK,0,
			(VOICE_MIN_DECODE_BLOCKS - blocks) * VOICE_BLOCK * sizeof(*samples));
		blocks = VOICE_MIN_DECODE_BLOCKS;
	}
	clap->previous = clap->onset = clap->quiet = 0;
	struct whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
	params.n_threads = 1;
	params.no_context = true;
	params.language = "en";
	params.no_timestamps = true;
	params.single_segment = true;
	params.max_tokens = 16;
	params.print_progress = params.print_realtime = params.print_timestamps = false;
	params.audio_ctx = blocks + 16;
	uint64_t next_pause = 0;
	params.abort_callback = VoiceInferencePause;
	params.abort_callback_user_data = &next_pause;
	voice_host->notify(VOICE_DECODING);
	uint64_t began, finished;
	__asm__ volatile("rdtime %0":"=r"(began));
	int decoded = whisper_full(context,params,samples,blocks * VOICE_BLOCK);
	__asm__ volatile("rdtime %0":"=r"(finished));
	if (voice_host->enabled() != VOICE_SPEECH) return 0;
	fprintf(stderr,"VoiceControl: decoded %u ms of audio in %lu ms\n",
		blocks * 20,(unsigned long)((finished - began) / 10000));
	int event = 0;
	if (!decoded && whisper_full_n_segments(context))
		event = MatchSpeech(whisper_full_get_segment_text(context,0),deadline != 0);
	return event ? event : deadline ? VOICE_COMMAND_MISSED : VOICE_WAKE_MISSED;
}

static int ListenHost(void)
{
	IORequest_t bridge = {0};
	if (OpenDevice(CAMERA_DEVICE_NAME,CAMERA_VOICE_UNIT,&bridge,0)) return 0;
	static volatile uint32_t wait_word;
	char text[CAMERA_VOICE_TEXT_BYTES];
	uint64_t armed_until = 0;
	unsigned previous = 0;
	bool armed_for_decode = false, ready = false;
	bridge.command = CAMERA_CMD_VOICE_POLL;
	bridge.data = text;
	bridge.length = sizeof(text);
	fputs("VoiceControl: using host Whisper\n",stderr);
	while (voice_host->enabled() == VOICE_SPEECH)
	{
		if (DoIO(&bridge) || bridge.actual == CAMERA_VOICE_ERROR)
		{
			CloseDevice(&bridge);
			return -1;
		}
		uint64_t now;
		__asm__ volatile("rdtime %0":"=r"(now));
		unsigned status = bridge.actual;
		if (status >= CAMERA_VOICE_READY && !ready)
		{
			ready = true;
			voice_host->notify(VOICE_READY);
		}
		if (status == CAMERA_VOICE_QUIET || status == CAMERA_VOICE_SOUND)
			voice_host->notify(status == CAMERA_VOICE_SOUND ? VOICE_MIC_SOUND : VOICE_MIC_QUIET);
		if (status == CAMERA_VOICE_DECODING && previous != status)
		{
			armed_for_decode = now < armed_until;
			voice_host->notify(VOICE_DECODING);
		}
		if (text[0])
		{
			bool armed = armed_for_decode || now < armed_until;
			int event = MatchSpeech(text,armed);
			if (event == VOICE_WAKE) armed_until = now + 100000000;
			else if (event == VOICE_COMMAND_MISSED && armed)
			{
				/* An unrelated fragment must not consume the wake window. */
				event = VOICE_RETRY_COMMAND;
			}
			else if (event) armed_until = 0;
			armed_for_decode = false;
			voice_host->notify(event ? event : VOICE_WAKE_MISSED);
		}
		else if (armed_until && now >= armed_until && status != CAMERA_VOICE_DECODING)
		{
			armed_until = 0;
			voice_host->notify(VOICE_COMMAND_MISSED);
		}
		previous = status;
		WaitWordUntil(&wait_word,0,now + 300000);
	}
	CloseDevice(&bridge);
	return 1;
}

static int VoiceService(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	struct whisper_context *ctx = NULL;
	float *samples = NULL;
	static volatile uint32_t idle_word;
	ClapState clap = {0};
	int previous_mode = VOICE_OFF;
	for (;;)
	{
		int mode = voice_host->enabled();
		if (mode == VOICE_OFF)
		{
			uint64_t now;
			__asm__ volatile("rdtime %0":"=r"(now));
			previous_mode = mode;
			WaitWordUntil(&idle_word,0,now + 1000000);
			continue;
		}
		if (mode != previous_mode)
		{
			clap = (ClapState){0};
			if (mode == VOICE_SPEECH)
			{
				int host = ListenHost();
				if (host < 0)
				{
					voice_host->notify(VOICE_HOST_UNAVAILABLE);
					previous_mode = mode;
					continue;
				}
				if (host) { previous_mode = VOICE_OFF; continue; }
			}
			if (mode == VOICE_SPEECH && !ctx)
			{
				struct whisper_context_params options = whisper_context_default_params();
				options.use_gpu = false;
				ctx = whisper_init_from_file_with_params("/Whisper/model.bin",options);
				samples = malloc(VOICE_FRAMES * VOICE_BLOCK * sizeof(*samples));
				if (!ctx || !samples)
				{
					if (ctx) whisper_free(ctx);
					free(samples);
					ctx = NULL;
					samples = NULL;
					voice_host->notify(VOICE_MODEL_UNAVAILABLE);
					previous_mode = mode;
					continue;
				}
			}
			if (voice_host->enabled() != mode) continue;
			previous_mode = mode;
			voice_host->notify(VOICE_READY);
		}
		if (mode == VOICE_SPEECH && (!ctx || !samples))
		{
			uint64_t now;
			__asm__ volatile("rdtime %0":"=r"(now));
			WaitWordUntil(&idle_word,0,now + 1000000);
			continue;
		}
		int event = Listen(mode == VOICE_SPEECH ? ctx : NULL,samples,0,&clap);
		if (event == VOICE_WAKE && voice_host->enabled() == VOICE_SPEECH)
		{
			uint64_t now;
			voice_host->notify(VOICE_WAKE);
			__asm__ volatile("rdtime %0":"=r"(now));
			event = Listen(ctx,samples,now + 70000000,&clap);
			if (!event || event == VOICE_WAKE) event = VOICE_COMMAND_MISSED;
		}
		if (event == VOICE_DOUBLE_CLAP && voice_host->enabled()) voice_host->notify(event);
		else if (event > 0 && voice_host->enabled() == VOICE_SPEECH) voice_host->notify(event);
		if (event < 0)
		{
			voice_host->notify(VOICE_UNAVAILABLE);
			break;
		}
	}
	if(ctx) whisper_free(ctx);
	free(samples);
	return 1;
}

int app_main(int argc, char **argv)
{
	if(!argc)
	{
		char *empty[] = {NULL};
		voice_host = (const VoiceHost *)argv;
		return SpiceOSNewlibRunMain(0, empty, VoiceService);
	}
	return SpiceOSNewlibRunMain(argc, argv, Transcribe);
}
