#include "player.h"
#include "decoder.h"
#include "mp3.h"
#include "apps/common/runtime.h"
#include "libraries/dos_library.h"
#include "devices/platform.audio/audio.h"
#include <exec/execbase.h>
#include <exec/smp_config.h>
#include <proto/exec.h>
#include <stdatomic.h>

#define COMMANDS 8
#define FRAME_SLOTS 8
#define VIDEO_LEAD_SAMPLES 7938u /* 180 ms of decode headroom. */
#define VIDEO_PCM_FRAMES 3072
#define VIDEO_AUDIO_BLOCKS 24
/* FREE -> WRITING -> READY -> READING -> FREE; only the GUI calls LVGL. */
enum {
	FREE,
	WRITING,
	READY,
	READING
};

typedef struct {
	Message_t message;
	atomic_uint busy;
	unsigned serial,track;
	char path[64];
} PlayCommand;

static MessagePort_t *commands;
static Message_t wake;
static atomic_uint wake_queued;
static PlayCommand pool[COMMANDS];
static atomic_uint generation,volume = 75,state,error_code,current_track,frames_played,status_serial,paused;

typedef struct __attribute__((aligned(64)))
{
	atomic_uint state;
	uint64_t pts;
	unsigned generation;
} FrameSlot;

static FrameSlot frame_slots[FRAME_SLOTS];
static _Alignas(64) atomic_uint_fast64_t audio_played;
static atomic_uint has_audio;
static uint64_t video_offset, audio_gap;
static uint64_t decode_ticks, peak_decode_ticks;
static unsigned decoded_frames, late_frames, full_queue, resyncs;
static atomic_uint presented_frames, peak_present_late_ms;
static uint64_t audio_submitted;
static atomic_uint duration, source_width, source_height, sample_rate, fps100, aspect100;
static _Alignas(4096) uint32_t pictures[FRAME_SLOTS][VIDEO_WIDTH*VIDEO_HEIGHT];
static Task_t video_task={.tc_Name="VideoPlayer.decode"};
static _Alignas(65536) uint8_t video_stack[65536];
static plm_t *decoder, *audio_decoder;
static VideoMp3 *mp3_decoder;
static uint8_t *encoded;
static IORequest_t audio;
static unsigned opened,worker_serial,audio_error,audio_eof,source_rate,phase,have_sample;
static float previous[2];
static int16_t pcm[VIDEO_PCM_FRAMES*2];
static unsigned pcm_used;
static void (*logger)(const char *);

static uint64_t Clock(void)
{
	uint64_t t;
	__asm__ volatile("rdtime %0":"=r"(t));
	return t;
}

static void Log(const char *s)
{
	if(logger)logger(s);
}

static void DiscardReady(void)
{
	for(unsigned i = 0;i < FRAME_SLOTS;i++)
	{
		unsigned expected = READY;
		atomic_compare_exchange_strong(&frame_slots[i].state,&expected,FREE);
	}
}

static void Close(bool keep_picture)
{
	if(opened)
	{
		audio.command = AUDIO_CMD_FLUSH;
		DoIO(&audio);
		CloseDevice(&audio);
		opened = 0;
	}
	if(decoder)
	{
		plm_destroy(decoder);
		decoder = NULL;
	}
	if (audio_decoder)
	{
		plm_destroy(audio_decoder);
		audio_decoder = NULL;
	}
	if (mp3_decoder)
	{
		VideoMp3Destroy(mp3_decoder);
		mp3_decoder = NULL;
	}
	if(encoded)
	{
		FreeVec(encoded);
		encoded = NULL;
	}
	if (!keep_picture) DiscardReady();
	if (!keep_picture) atomic_store(&audio_played,0);
	audio_submitted = 0;
	atomic_store(&has_audio,0);
	have_sample = phase = pcm_used = 0;
}

static void PublishFrame(plm_frame_t *frame)
{

	if(worker_serial != atomic_load(&generation)) return;

	/* Keep a short queue so decode can run ahead of scanout. */
	uint64_t pts = video_offset;
	if (frame->time > 0) pts += (uint64_t)(frame->time * 44100.0 + .5);

	if (pts + 4410 < atomic_load(&audio_played))
	{
		++late_frames;
		return;
	}

	for(unsigned i = 0;i < FRAME_SLOTS;i++)
	{
		unsigned expected = FREE;
		if(!atomic_compare_exchange_strong(&frame_slots[i].state,&expected,WRITING))continue;
		VideoConvertFrame(decoder,frame,pictures[i]);
		static unsigned first_frame;
		if (first_frame != worker_serial) { first_frame = worker_serial; Log("VideoPlayer: first frame decoded\r\n"); }
		frame_slots[i].pts        = pts;
		frame_slots[i].generation = worker_serial;

		if(worker_serial == atomic_load(&generation))
			atomic_store_explicit(&frame_slots[i].state,READY,memory_order_release);
		else atomic_store(&frame_slots[i].state,FREE);
		return;
	}
	++full_queue;
}

static int16_t Sample(float value,float scale)
{
	if(value != value)return 0;
	float v = value * scale;
	if(v > 32767) v = 32767;
	if(v < -32768) v= -32768;

	return (int16_t)v;
}

static void FlushPcm(void)
{
	if(audio_error||worker_serial != atomic_load(&generation))
	{
		pcm_used = 0;
		return;
	}
	if(!pcm_used)return;

	audio.command = AUDIO_CMD_WRITE;
	audio.data    = pcm;
	audio.length  = pcm_used * 4;

	if(DoIO(&audio)) audio_error = 1;
	else audio_submitted += pcm_used;
	pcm_used = 0;
}

static void Emit(float left,float right,float scale)
{
	/* FlushPcm validates generation at each DMA block. Avoid a sequentially
	 * consistent cross-hart load for every stereo sample. */

	if(audio_error)return;

	pcm[pcm_used * 2] = Sample(left,scale);
	pcm[pcm_used * 2 + 1] = Sample(right,scale);

	if(++pcm_used == VIDEO_PCM_FRAMES) FlushPcm();
}

static void Audio(plm_samples_t *samples)
{
	if(!opened||audio_error||worker_serial != atomic_load(&generation)) return;

	float scale = 32767.0f * (float)atomic_load(&volume) / 100.0f;

	if(source_rate == 44100)
	{
		for(unsigned i = 0;i < samples->count;i++)
			Emit(samples->interleaved[i*2],samples->interleaved[i*2+1],scale);
		return;
	}
	for(unsigned i = 0;i < samples->count;i++)
	{
		const float *cur = &samples->interleaved[i * 2];
		if(!have_sample)
		{
			previous[0] = cur[0];
			previous[1] = cur[1];
			have_sample = 1;
			Emit(cur[0],cur[1],scale);
		}
		else
		{
			phase += 44100;
			while(phase >= source_rate)
			{
				phase -= source_rate;
				float f = 1.0f - (float)phase / 44100.0f;
				Emit(previous[0] + (cur[0] - previous[0]) * f,previous[1] + (cur[1] - previous[1]) * f,scale);
			}
			previous[0] = cur[0];
			previous[1] = cur[1];
		}
	}
}

static unsigned Load(const char *path)
{
	DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
	if(!dos)return VIDEO_ERROR_FILE;

	DOSFile_t *file = dos->OpenFile(path,DOS_MODE_READ);
	unsigned error = VIDEO_ERROR_FILE;
	size_t size = 0;
	if(file)
	{
		int64_t n = dos->SeekFile(file,0,2);

		if(n >= 16 && n <= VIDEO_FILE_LIMIT && !dos->SeekFile(file,0,0))
		{
			encoded = AllocVec((size_t)n,MEMF_ANY);
			size_t used = 0;
			while(encoded && used < (size_t)n && worker_serial == atomic_load(&generation))
			{

				int64_t got = dos->ReadFile(file,encoded + used,n-used);
				if(got <= 0) break;

				used += (size_t)got;
			}
			if(used == (size_t)n)
			{
				size = used;
				decoder = VideoDecoderCreate(encoded,size);
				error = decoder ? 0 : VIDEO_ERROR_FORMAT;
			}
		}
		else error = VIDEO_ERROR_FORMAT;
		dos->CloseFile(file);
	}
	CloseLibrary(&dos->library);

	if(error)return error;

	source_rate = (unsigned)plm_get_samplerate(decoder);
	double length = plm_get_duration(decoder);
	unsigned width = plm_get_width(decoder), height = plm_get_height(decoder);
	atomic_store(&duration, length > 0 ? (unsigned)(length + .5) : 0);
	atomic_store(&source_width, width);
	atomic_store(&source_height, height);
	atomic_store(&sample_rate, source_rate);
	atomic_store(&fps100, (unsigned)(plm_get_framerate(decoder) * 100 + .5));
	atomic_store(&aspect100, (unsigned)(plm_get_pixel_aspect_ratio(decoder) * width * 100 / height + .5));
	audio_error = audio_eof = 0;
	video_offset = audio_gap = 0;
	decode_ticks = peak_decode_ticks = 0;
	decoded_frames = late_frames = full_queue = resyncs = 0;
	atomic_store(&presented_frames,0);
	atomic_store(&peak_present_late_ms,0);

	if(plm_get_num_audio_streams(decoder))
	{
		/* MPEG-1 Layer III audio is not handled by pl_mpeg: decode those
		 * packets with dr_mp3 instead of pl_mpeg's Layer II decoder. */
		mp3_decoder = VideoMp3Create(encoded,size);
		if (!mp3_decoder)
		{
			/* Separate demux cursors permit video to skip to an intra frame
			 * after a scheduling stall without discarding any queued audio. */
			audio_decoder = plm_create_with_memory(encoded,size,0);
			if (!audio_decoder) return VIDEO_ERROR_FORMAT;
			plm_set_video_enabled(audio_decoder,0);
		}
		else
		{
			unsigned rate = VideoMp3SampleRate(mp3_decoder);
			if (rate) { source_rate = rate; atomic_store(&sample_rate, source_rate); }
		}
		if(OpenDevice(AUDIO_DEVICE_NAME,0,&audio,0))
			return VIDEO_ERROR_AUDIO;

		double offset = VideoAudioStartOffset(encoded,size);
		if (offset > 0) audio_gap = (uint64_t)(offset * 44100.0 + .5);
		else video_offset = (uint64_t)(-offset * 44100.0 + .5);
		opened = 1;
		atomic_store(&has_audio,1);

		/* Movie redraws need a larger jitter reserve than music playback. */

		audio.command = AUDIO_CMD_SET_BUFFERING;
		audio.offset  = VIDEO_AUDIO_BLOCKS;

		if(DoIO(&audio))return VIDEO_ERROR_AUDIO;
	}
	plm_set_audio_enabled(decoder,0);

	return 0;
}

static void ReadAudioClock(void)
{
	if(!opened)return;

	audio.command = AUDIO_CMD_POSITION;

	if(!DoIO(&audio))
	{
		if (audio.actual > atomic_load(&audio_played)) atomic_store(&audio_played,audio.actual);
		audio_submitted = audio.offset;
	}
}

static void RefillAudio(void)
{
	if(!opened || audio_eof || audio_error) return;
	uint64_t played = atomic_load(&audio_played);
	/* Prime the full hardware queue, then refill it independently of video
	 * decode. A slow redraw can no longer leave PCM waiting for video time. */
	/* Retire whole DMA descriptors before replacing them. Filling against
	 * fractional progress can block a writer for the rest of a 70 ms block. */
	const uint64_t target = (played / VIDEO_PCM_FRAMES + VIDEO_AUDIO_BLOCKS) * VIDEO_PCM_FRAMES;
	while(audio_submitted + pcm_used < target &&
		!audio_error && worker_serial == atomic_load(&generation))
	{
		if (audio_gap)
		{
			--audio_gap;
			Emit(0,0,1);
			continue;
		}
		plm_samples_t *samples = mp3_decoder ? VideoMp3Decode(mp3_decoder) : VideoDecodeAudio(audio_decoder);
		if(!samples)
		{
			audio_eof = 1;
			FlushPcm();
			audio.command = AUDIO_CMD_START;
			if (DoIO(&audio)) audio_error = 1;
			break;
		}
		Audio(samples);
	}
}

static void LogNumber(uint64_t value)
{
	char text[21];
	unsigned i = sizeof(text) - 1;
	text[i] = 0;
	do {
		text[--i] = '0' + value % 10;
		value /= 10;
	} while (value);
	Log(text + i);
}

static void LogTiming(uint64_t samples)
{
	if (!decoded_frames) return;
	Log("VideoPlayer: timing frames=");
	LogNumber(decoded_frames);
	Log(" dropped=");
	LogNumber(late_frames + full_queue);
	Log(" late=");
	LogNumber(late_frames);
	Log(" presented=");
	LogNumber(atomic_load(&presented_frames));
	Log(" peak_present_late_ms=");
	LogNumber(atomic_load(&peak_present_late_ms));
	Log(" mean_decode_us=");
	LogNumber(decode_ticks / decoded_frames / 10);
	Log(" resyncs=");
	LogNumber(resyncs);
	Log(" clock_samples=");
	LogNumber(samples);
	Log(" peak_decode_us=");
	LogNumber(peak_decode_ticks / 10);
	Log("\r\n");
}

static void Worker(void)
{
	unsigned active = 0,serial = 0,was_paused = 0;
	uint64_t origin = 0,pause_started = 0,tail = 0, last_played = 0;
	unsigned video_eof = 0;
	double next_frame = 0, retry_seek_at = 0;
	static volatile uint32_t sleep_word;
	for(;;)
	{
		if(active && serial != atomic_load(&generation))
		{
			LogTiming(last_played);
			Close(false);
			active = 0;
			was_paused = 0;
			atomic_store(&frames_played,0);
			atomic_store(&state,VIDEO_STOPPED);
			Log("VideoPlayer: stopped\r\n");
		}

		Message_t *message;
		while((message=GetMsg(commands)))
		{
			if(message == &wake)
			{
				atomic_store(&wake_queued,0);
				continue;
			}

			PlayCommand *command = (PlayCommand *)message;

			if(command->serial == atomic_load(&generation))
			{
				Close(false);
				active = was_paused = 0;
				serial = worker_serial=command->serial;
				atomic_store(&state,VIDEO_LOADING);
				atomic_store(&error_code,0);
				unsigned error = Load(command->path);
				atomic_store(&current_track,command->track);
				atomic_store(&frames_played,0);	
				atomic_store(&status_serial,serial);

				if(serial != atomic_load(&generation))
				{
					Close(false);
					atomic_store(&state,VIDEO_STOPPED);
				}
				else if(error)
				{
					Close(false);
					atomic_store(&error_code,error);
					atomic_store(&state,VIDEO_ERROR);
					Log("VideoPlayer: playback error\r\n");
				}
				else
				{
					origin = Clock();
					tail = video_eof = 0;
					last_played = 0;
					next_frame = retry_seek_at = 0;
					active = 1;
					atomic_store(&paused,0);
					atomic_store(&state,VIDEO_PLAYING);
					Log("VideoPlayer: playing ");
					Log(command->path);Log("\r\n");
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
				if(opened)
				{
					audio.command = AUDIO_CMD_PAUSE;
					DoIO(&audio);
				}
				pause_started = Clock();
				was_paused = 1;
				atomic_store(&state,VIDEO_PAUSED);
				Log("VideoPlayer: paused\r\n");
			}
			WaitWordUntil(&sleep_word,0,Clock() + 100000);
			continue;
		}
		if(was_paused)
		{
			origin += Clock() - pause_started;
			if (tail) tail += Clock() - pause_started;
			was_paused = 0;

			if(opened)
			{
				audio.command = AUDIO_CMD_RESUME;
				DoIO(&audio);
			}
			atomic_store(&state,VIDEO_PLAYING);
			Log("VideoPlayer: resumed\r\n");
		}
		ReadAudioClock();
		RefillAudio();
		ReadAudioClock();

		uint64_t now = Clock();
		uint64_t played = opened ? atomic_load(&audio_played) : (now - origin) * 44100 / 10000000;
		if (opened && audio_eof && played >= audio_submitted)
		{
			if (!tail) tail = now;
			played = audio_submitted + (now - tail) * 44100 / 10000000;
			atomic_store(&audio_played,played);
		}

		double fps = plm_get_framerate(decoder);
		uint64_t next = video_offset + (uint64_t)(next_frame * 44100.0 + .5);
		uint64_t lead = (uint64_t)(44100.0 * (FRAME_SLOTS - 2) / fps);
		if (lead > VIDEO_LEAD_SAMPLES) lead = VIDEO_LEAD_SAMPLES;
		bool decode_due = next <= played + (opened ? lead : 0);
		if (!video_eof && decode_due)
		{
			uint64_t begin = Clock();
			plm_frame_t *frame = NULL;
			if (opened && played > next + 13230)
			{
				double media_time = (played - video_offset) / 44100.0;
				if (media_time >= retry_seek_at && media_time < plm_get_duration(decoder))
				{
					frame = plm_seek_frame(decoder,media_time + .06,1);
					retry_seek_at = media_time + .25;
					if (frame) ++resyncs;
				}
			}
			if (!frame) frame = plm_decode_video(decoder);
			if (frame)
			{
				next_frame = (frame->time > 0 ? frame->time : 0) + 1.0 / fps;
				++decoded_frames;
				ReadAudioClock();
				PublishFrame(frame);
				uint64_t elapsed = Clock() - begin;
				decode_ticks += elapsed;
				if (elapsed > peak_decode_ticks) peak_decode_ticks = elapsed;
			}
			else video_eof = 1;
		}
		last_played = played;
		atomic_store(&frames_played,(unsigned)played);

		if(audio_error)
		{
			Close(false);
			active = 0;
			atomic_store(&error_code,VIDEO_ERROR_WRITE);
			atomic_store(&state,VIDEO_ERROR);
			continue;
		}
		if (video_eof && (!opened || (audio_eof && played >= audio_submitted)))
		{
			LogTiming(last_played);
			Close(serial == atomic_load(&generation));
			active = 0;
			atomic_store(&state,serial == atomic_load(&generation) ? VIDEO_FINISHED : VIDEO_STOPPED);
			Log("VideoPlayer: track finished\r\n");
			continue;
		}

		/* Sample DMA frequently and keep feeding it while waiting for video. */
		if (video_eof || !decode_due)
			WaitWordUntil(&sleep_word,0,Clock() + 30000);
	}
}

int VideoPlayerInit(void (*log)(const char *))
{
	if(commands) return 1;

	logger = log;
	commands = CreateMsgPort();

	if(!commands) return 0;
	/* Keep decode and AC97 feeding off the hart doing software scanout. */
	int started = 0;
	if (GetSysBase()->library.version >= EXEC_TASK_AFFINITY_LIBRARY_VERSION && MAX_HARTS > 1)
		started = SYSBASE->AddTaskOnHart(&video_task,Worker,video_stack,sizeof(video_stack),4,
			(CurrentHart() + 1) % MAX_HARTS);
	if (!started) started = AddTask(&video_task,Worker,video_stack,sizeof(video_stack),3);
	if(!started)
	{
		DeleteMsgPort(commands);
		commands = NULL;
		return 0;
	}

	return 1;
}

int VideoPlayerPlay(const char *path,unsigned track)
{
	if(!commands||!path||strlen(path) >= 64) return 0;

	for(unsigned i = 0;i < COMMANDS;i++)
		if(!atomic_load(&pool[i].busy))
		{
			PlayCommand *c = &pool[i];
			strcpy(c->path,path);
			c->track  = track;
			c->serial = atomic_fetch_add(&generation,1) + 1;
			atomic_store(&paused,0);
			atomic_store_explicit(&c->busy,1,memory_order_release);

			if(PutMsg(commands,&c->message))return 1;

			atomic_store(&c->busy,0);

			return 0;
		}

	return 0;
}

static void Wake(void)
{
	if(commands && !atomic_exchange(&wake_queued,1) && !PutMsg(commands,&wake))atomic_store(&wake_queued,0);
}

void VideoPlayerStop(void)
{
	atomic_store(&state,VIDEO_STOPPED);
	atomic_store(&frames_played,0);
	atomic_store(&error_code,0);
	atomic_store(&paused,0);
	atomic_fetch_add(&generation,1);
	Wake();
}

void VideoPlayerPause(void)
{
	unsigned s = atomic_load(&state);

	if(s == VIDEO_PLAYING||s == VIDEO_PAUSED)
	{
		atomic_fetch_xor(&paused,1);
		Wake();
	}
}

void VideoPlayerVolume(unsigned percent)
{
	atomic_store(&volume,percent > 100 ? 100 : percent);
}

VideoPlayerStatus VideoPlayerGetStatus(void)
{
	return (VideoPlayerStatus)
	{
		atomic_load(&state),
		atomic_load(&error_code),
		atomic_load(&current_track),
		atomic_load(&frames_played),
		atomic_load(&status_serial),
		atomic_load(&duration),
		atomic_load(&source_width),
		atomic_load(&source_height),
		atomic_load(&sample_rate),
		atomic_load(&fps100),
		atomic_load(&aspect100)
	};
}

const uint32_t *VideoPlayerAcquireFrame(unsigned *token)
{
	bool timed = atomic_load(&has_audio);
	uint64_t played = atomic_load(&audio_played);
	unsigned serial = atomic_load(&generation);
	unsigned chosen = FRAME_SLOTS;

	for (unsigned i = 0; i < FRAME_SLOTS; i++)
	{
		unsigned expected = READY;
		FrameSlot *slot = &frame_slots[i];
		if (!atomic_compare_exchange_strong_explicit(&slot->state, &expected, READING,
			memory_order_acquire, memory_order_relaxed)) continue;

		if (slot->generation != serial)
		{
			atomic_store(&slot->state, FREE);
			continue;
		}
		if (timed && slot->pts > played + 441)
		{
			atomic_store_explicit(&slot->state, READY, memory_order_release);
			continue;
		}

		if (chosen == FRAME_SLOTS)
		{
			chosen = i;
			continue;
		}
		bool replace = timed ? slot->pts > frame_slots[chosen].pts :
			slot->pts < frame_slots[chosen].pts;
		unsigned unused = replace ? chosen : i;
		atomic_store_explicit(&frame_slots[unused].state, timed ? FREE : READY,
			memory_order_release);
		if (replace) chosen = i;
	}
	if (chosen == FRAME_SLOTS) return NULL;
	atomic_fetch_add(&presented_frames,1);
	if (timed && played > frame_slots[chosen].pts)
	{
		unsigned late_ms = (played - frame_slots[chosen].pts) * 10 / 441;
		unsigned peak = atomic_load(&peak_present_late_ms);
		if (late_ms > peak) atomic_store(&peak_present_late_ms,late_ms);
	}
	*token = chosen;
	return pictures[chosen];
}

void VideoPlayerReleaseFrame(unsigned token)
{
	if(token < FRAME_SLOTS)
		atomic_store_explicit(&frame_slots[token].state,FREE,memory_order_release);
}
