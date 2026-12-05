#ifndef SPICEOS_SCUMMVM_GAME_AUDIO_H
#define SPICEOS_SCUMMVM_GAME_AUDIO_H
#include "backends/mixer/mixer.h"

extern "C" int lure_audio_start(void);
extern "C" void lure_audio_stop(void);
extern "C" int lure_audio_available(void);
extern "C" void lure_audio_submit(const int16_t *);

class LureMixer final : public MixerManager {
	enum { Frames = 512 };
	uint64_t _next = 0;
public:
	~LureMixer() override { lure_audio_stop(); }
	void init() override {
		_mixer = new Audio::MixerImpl(44100,true,Frames);
		_mixer->setReady(true);
		lure_audio_start();
	}
	void suspendAudio() override { _audioSuspended = true; }
	int resumeAudio() override {
		if (!_audioSuspended) return -2;
		_audioSuspended = false;
		_next = 0;
		return 0;
	}
	bool isNullDevice() const override { return !lure_audio_available(); }
	void pump() {
		if (_audioSuspended) return;
		uint64_t now;
		__asm__ volatile("rdtime %0" : "=r"(now));
		if (now < _next) return;
		_next = now + (10000000ULL * Frames) / 44100;
		int16_t samples[Frames * 2];
		_mixer->mixCallback(reinterpret_cast<byte *>(samples),sizeof(samples));
		lure_audio_submit(samples);
	}
};
#endif
