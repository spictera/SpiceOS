#ifndef SPICEOS_VOICE_CONTROL_H
#define SPICEOS_VOICE_CONTROL_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum VoiceMode { VOICE_OFF, VOICE_SPEECH, VOICE_CLAPS };

enum VoiceEvent {
	VOICE_READY = 1,
	VOICE_WAKE,
	VOICE_OPEN_BROWSER,
	VOICE_IDLE,
	VOICE_UNAVAILABLE,
	VOICE_DOUBLE_CLAP,
	VOICE_MODEL_UNAVAILABLE,
	VOICE_MIC_QUIET,
	VOICE_MIC_SOUND,
	VOICE_MIC_SILENT,
	VOICE_FIRST_CLAP,
	VOICE_VOLUME_UP,
	VOICE_VOLUME_DOWN,
	VOICE_MUTE,
	VOICE_UNMUTE,
	VOICE_PLAY_PAUSE,
	VOICE_COMMAND_MISSED,
	VOICE_DECODING,
	VOICE_WAKE_MISSED,
	VOICE_START_GESTURES,
	VOICE_STOP_GESTURES,
	VOICE_SWIPE_LEFT,
	VOICE_SWIPE_RIGHT,
	VOICE_SWIPE_UP,
	VOICE_SWIPE_DOWN,
	VOICE_HOST_UNAVAILABLE,
	VOICE_RETRY_COMMAND,
	VOICE_OPEN_NOTEPAD,
	/* A recognized command, identified by VoiceHost.command(); the Workbench
	 * resolves the user's action from Preferences. */
	VOICE_COMMAND
};

/* Speech is decoded into an abstract command first; the Workbench maps that
 * command to a desktop action through the user's Preferences. */
enum VoiceCommand {
	VC_OPEN_BROWSER = 1,
	VC_OPEN_NOTEPAD,
	VC_VOLUME_UP,
	VC_VOLUME_DOWN,
	VC_MUTE,
	VC_UNMUTE,
	VC_PLAY_PAUSE,
	VC_START_GESTURES,
	VC_STOP_GESTURES,
	VC_SWIPE_LEFT,
	VC_SWIPE_RIGHT,
	VC_SWIPE_UP,
	VC_SWIPE_DOWN,
	VC_COUNT
};

/* Desktop actions offered in Preferences. Actions may additionally be
 * reachable through gesture shortcuts; they are distinct from commands so a
 * phrase can be rebound to a different action. */
enum VoiceAction {
	VOA_NONE = 0,
	VOA_OPEN_BROWSER,
	VOA_OPEN_NOTEPAD,
	VOA_VOLUME_UP,
	VOA_VOLUME_DOWN,
	VOA_MUTE,
	VOA_UNMUTE,
	VOA_PLAY_PAUSE,
	VOA_START_GESTURES,
	VOA_STOP_GESTURES,
	VOA_SWIPE_LEFT,
	VOA_SWIPE_RIGHT,
	VOA_SWIPE_UP,
	VOA_SWIPE_DOWN,
	VOA_COUNT
};

/* Persisted per-user preference record. Stored fixed-size so a truncated or
 * foreign file is rejected wholesale and the defaults remain active. */
#define VOICE_PREFS_MAGIC 0x564f4332u /* "VOC2": magic bumped with the flag */
typedef struct {
	uint32_t magic;
	uint8_t enabled;              /* 1 when the user opted in via Preferences */
	uint8_t action[VC_COUNT - 1]; /* VOA_* for each VoiceCommand in order */
} VoicePrefsRecord;
/* On-disk size of a preference record, independent of struct padding. */
#define VOICE_PREFS_SIZE (sizeof(uint32_t) + 1 + (VC_COUNT - 1))

typedef struct {
	const char *phrase;
	unsigned char command;
} VoicePhrase;

static const VoicePhrase voice_phrases[] = {
	{"open browser", VC_OPEN_BROWSER},
	{"open the browser", VC_OPEN_BROWSER},
	{"open spice net", VC_OPEN_BROWSER},
	{"open spicenet", VC_OPEN_BROWSER},
	{"notepad", VC_OPEN_NOTEPAD},
	{"note pad", VC_OPEN_NOTEPAD},
	{"open notepad", VC_OPEN_NOTEPAD},
	{"open note pad", VC_OPEN_NOTEPAD},
	{"open the notepad", VC_OPEN_NOTEPAD},
	{"open the note pad", VC_OPEN_NOTEPAD},
	{"volume up", VC_VOLUME_UP},
	{"turn up the volume", VC_VOLUME_UP},
	{"raise the volume", VC_VOLUME_UP},
	{"increase volume", VC_VOLUME_UP},
	{"volume down", VC_VOLUME_DOWN},
	{"turn down the volume", VC_VOLUME_DOWN},
	{"lower the volume", VC_VOLUME_DOWN},
	{"decrease volume", VC_VOLUME_DOWN},
	{"mute", VC_MUTE},
	{"mute audio", VC_MUTE},
	{"unmute", VC_UNMUTE},
	{"unmute audio", VC_UNMUTE},
	{"turn sound back on", VC_UNMUTE},
	{"play pause", VC_PLAY_PAUSE},
	{"toggle playback", VC_PLAY_PAUSE},
	{"todel playback", VC_PLAY_PAUSE},
	{"start gestures", VC_START_GESTURES},
	{"star gestures", VC_START_GESTURES},
	{"activate gestures", VC_START_GESTURES},
	{"stop gestures", VC_STOP_GESTURES},
	{"disable gestures", VC_STOP_GESTURES},
	{"swipe left", VC_SWIPE_LEFT},
	{"previous track", VC_SWIPE_LEFT},
	{"swipe right", VC_SWIPE_RIGHT},
	{"next track", VC_SWIPE_RIGHT},
	{"swipe up", VC_SWIPE_UP},
	{"start casting", VC_SWIPE_UP},
	{"swipe down", VC_SWIPE_DOWN},
	{"stop casting", VC_SWIPE_DOWN},
	{"clockwise", VC_VOLUME_UP},
	{"rotate clockwise", VC_VOLUME_UP},
	{"rotating clockwise", VC_VOLUME_UP},
	{"anticlockwise", VC_VOLUME_DOWN},
	{"anti clockwise", VC_VOLUME_DOWN},
	{"counterclockwise", VC_VOLUME_DOWN},
	{"counter clockwise", VC_VOLUME_DOWN},
	{"rotate anticlockwise", VC_VOLUME_DOWN},
	{"rotate anti clockwise", VC_VOLUME_DOWN},
	{"rotate counterclockwise", VC_VOLUME_DOWN},
	{"rotate counter clockwise", VC_VOLUME_DOWN},
	{"rotating anticlockwise", VC_VOLUME_DOWN},
	{"rotating anti clockwise", VC_VOLUME_DOWN}
};

static inline const char *VoiceActionName(unsigned action)
{
	switch (action)
	{
	case VOA_OPEN_BROWSER:    return "Open SpiceNet";
	case VOA_OPEN_NOTEPAD:    return "Open Notepad";
	case VOA_VOLUME_UP:       return "Volume up";
	case VOA_VOLUME_DOWN:     return "Volume down";
	case VOA_MUTE:            return "Mute audio";
	case VOA_UNMUTE:          return "Unmute audio";
	case VOA_PLAY_PAUSE:      return "Play / pause";
	case VOA_START_GESTURES:  return "Start gestures";
	case VOA_STOP_GESTURES:   return "Stop gestures";
	case VOA_SWIPE_LEFT:      return "Previous track";
	case VOA_SWIPE_RIGHT:     return "Next track";
	case VOA_SWIPE_UP:        return "Start casting";
	case VOA_SWIPE_DOWN:      return "Stop casting";
	default:                  return "Disabled";
	}
}

/* The canonical phrase for each command, shown as the row label in
 * Preferences. Alternate phrases live in voice_phrases. */
static inline const char *VoiceCommandPhrase(unsigned command)
{
	switch (command)
	{
	case VC_OPEN_BROWSER:   return "open browser";
	case VC_OPEN_NOTEPAD:   return "open notepad";
	case VC_VOLUME_UP:      return "volume up";
	case VC_VOLUME_DOWN:    return "volume down";
	case VC_MUTE:           return "mute";
	case VC_UNMUTE:         return "unmute";
	case VC_PLAY_PAUSE:     return "play pause";
	case VC_START_GESTURES: return "start gestures";
	case VC_STOP_GESTURES:  return "stop gestures";
	case VC_SWIPE_LEFT:     return "swipe left";
	case VC_SWIPE_RIGHT:    return "swipe right";
	case VC_SWIPE_UP:       return "swipe up";
	case VC_SWIPE_DOWN:     return "swipe down";
	default:                return "";
	}
}

/* Built-in command -> action mapping; also the reset target in Preferences. */
static inline unsigned VoiceDefaultAction(unsigned command)
{
	switch (command)
	{
	case VC_OPEN_BROWSER:   return VOA_OPEN_BROWSER;
	case VC_OPEN_NOTEPAD:   return VOA_OPEN_NOTEPAD;
	case VC_VOLUME_UP:      return VOA_VOLUME_UP;
	case VC_VOLUME_DOWN:    return VOA_VOLUME_DOWN;
	case VC_MUTE:           return VOA_MUTE;
	case VC_UNMUTE:         return VOA_UNMUTE;
	case VC_PLAY_PAUSE:     return VOA_PLAY_PAUSE;
	case VC_START_GESTURES: return VOA_START_GESTURES;
	case VC_STOP_GESTURES:  return VOA_STOP_GESTURES;
	case VC_SWIPE_LEFT:     return VOA_SWIPE_LEFT;
	case VC_SWIPE_RIGHT:    return VOA_SWIPE_RIGHT;
	case VC_SWIPE_UP:       return VOA_SWIPE_UP;
	case VC_SWIPE_DOWN:     return VOA_SWIPE_DOWN;
	default:                return VOA_NONE;
	}
}

static inline void VoiceDefaultPrefs(VoicePrefsRecord *prefs)
{
	memset(prefs, 0, sizeof(*prefs));
	prefs->magic = VOICE_PREFS_MAGIC;
	/* Voice control stays off until the user ticks Enable in Preferences. */
	prefs->enabled = 0;
	for (unsigned i = 1; i < VC_COUNT; ++i) prefs->action[i - 1] = (uint8_t)VoiceDefaultAction(i);
}

/* Resolve the action for a command, applying the user's record with defaults
 * for anything unknown or invalid. */
static inline unsigned VoiceActionFor(unsigned command, const VoicePrefsRecord *prefs)
{
	if (command < 1 || command >= VC_COUNT) return VOA_NONE;
	if (!prefs || prefs->magic != VOICE_PREFS_MAGIC) return VoiceDefaultAction(command);
	unsigned action = prefs->action[command - 1];
	return action > VOA_NONE && action < VOA_COUNT ? action : VOA_NONE;
}

/* Return the command named by a normalized phrase, or 0. */
static inline unsigned VoiceMatchPhrase(const char *phrase)
{
	for (unsigned i = 0; i < sizeof(voice_phrases) / sizeof(voice_phrases[0]); ++i)
		if (!strcmp(phrase, voice_phrases[i].phrase)) return voice_phrases[i].command;
	return 0;
}

/* Whisper can repeat a short command until the token or text limit. Allow one
 * trailing "please" and exact repetitions, as the decoder produces them. */
static inline int VoicePhraseEquals(const char *text, const char *phrase)
{
	size_t length = strlen(phrase);
	unsigned copies = 0;
	while (!strncmp(text, phrase, length))
	{
		text += length;
		if (!*text || !strcmp(text, " please")) return 1;
		if (*text++ != ' ') return 0;
		++copies;
	}
	size_t tail = strlen(text);
	return copies >= 2 && tail < length && !strncmp(text, phrase, tail);
}

/* In-process Workbench launch ABI. The program entry receives argc == 0 and
 * argv pointing to this static host descriptor. Callbacks run on the worker. */
typedef struct {
	int (*enabled)(void); /* Returns a VoiceMode. */
	void (*notify)(enum VoiceEvent);
	/* Command that produced a VOICE_COMMAND notification, or 0. */
	unsigned (*command)(void);
} VoiceHost;

#endif
