#ifndef SPICEOS_GESTURE_PREFERENCES_H
#define SPICEOS_GESTURE_PREFERENCES_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Every gesture the camera recognizer can report, in the order the
 * Preferences panel lists them. The order is part of the saved record. */
enum GestureId {
	GS_LEFT_SWIPE = 0,
	GS_RIGHT_SWIPE,
	GS_UP_SWIPE,
	GS_DOWN_SWIPE,
	GS_PALM,
	GS_FIST,
	GS_CLOCKWISE,
	GS_ANTICLOCKWISE,
	GS_COUNT
};

/* Tasks a gesture can be bound to. "Disabled" leaves the gesture inert. */
enum GestureTask {
	GT_NONE = 0,
	GT_PREVIOUS,
	GT_NEXT,
	GT_PLAY_PAUSE,
	GT_VOLUME_UP,
	GT_VOLUME_DOWN,
	GT_MUTE,
	GT_CAST_ON,
	GT_CAST_OFF,
	GT_OPEN_BROWSER,
	GT_OPEN_NOTEPAD,
	GT_STOP_GESTURES,
	GT_COUNT
};

/* Applications that can be selected as the only ones where gestures act. */
enum GestureApp {
	GA_SPICENET = 0,
	GA_NOTEPAD,
	GA_VIDEO_PLAYER,
	GA_MUSIC_PLAYER,
	GA_COUNT
};

#define GESTURE_PREFS_MAGIC 0x47535431u /* "GST1" */
/* Persisted per-user preference record. Stored fixed-size so a truncated or
 * foreign file is rejected wholesale and the defaults remain active. */
typedef struct {
	uint32_t magic;
	uint8_t enabled;       /* 1 when gesture control is enabled in Preferences */
	uint8_t voice_link;    /* 1 when a voice command may start the camera and gestures */
	uint8_t apps_only;     /* 1 when only the apps selected in app_mask act on gestures */
	uint8_t app_mask;      /* bit per GestureApp */
	uint8_t task[GS_COUNT];/* GestureTask for each GestureId in order */
} GesturePrefsRecord;
/* On-disk size of a preference record, independent of struct padding. */
#define GESTURE_PREFS_SIZE (sizeof(uint32_t) + 4 + GS_COUNT)

static inline const char *GestureName(unsigned gesture)
{
	switch (gesture)
	{
		case GS_LEFT_SWIPE:      return "Swipe left";
		case GS_RIGHT_SWIPE:     return "Swipe right";
		case GS_UP_SWIPE:        return "Swipe up";
		case GS_DOWN_SWIPE:      return "Swipe down";
		case GS_PALM:            return "Raised palm";
		case GS_FIST:            return "Closed fist";
		case GS_CLOCKWISE:       return "Clockwise circle";
		case GS_ANTICLOCKWISE:   return "Anticlockwise circle";
		default:                 return "";
	}
}

static inline const char *GestureTaskName(unsigned task)
{
	switch (task)
	{
		case GT_PREVIOUS:        return "Previous item";
		case GT_NEXT:            return "Next item";
		case GT_PLAY_PAUSE:      return "Play / pause";
		case GT_VOLUME_UP:       return "Volume up";
		case GT_VOLUME_DOWN:     return "Volume down";
		case GT_MUTE:            return "Mute audio";
		case GT_CAST_ON:         return "Start casting";
		case GT_CAST_OFF:        return "Stop casting";
		case GT_OPEN_BROWSER:    return "Open SpiceNet";
		case GT_OPEN_NOTEPAD:    return "Open Notepad";
		case GT_STOP_GESTURES:   return "Stop gestures";
		default:                 return "Disabled";
	}
}

static inline const char *GestureAppName(unsigned app)
{
	switch (app)
	{
		case GA_SPICENET:        return "SpiceNet";
		case GA_NOTEPAD:         return "Notepad";
		case GA_VIDEO_PLAYER:    return "Video Player";
		case GA_MUSIC_PLAYER:    return "Music Player";
		default:                 return "";
	}
}

/* Window titles (as shown in the title bar) mapped to the allowlist entry. */
static inline unsigned GestureAppForTitle(const char *title)
{
	if (!title) return GA_COUNT;
	if (!strcmp(title, "SpiceNet")) return GA_SPICENET;
	if (!strcmp(title, "Notes") || !strcmp(title, "Notes / file preview")) return GA_NOTEPAD;
	if (!strcmp(title, "Video Player")) return GA_VIDEO_PLAYER;
	if (!strcmp(title, "MOD Player") || !strcmp(title, "MP3 Player")) return GA_MUSIC_PLAYER;
	return GA_COUNT;
}

/* Built-in gesture -> task mapping; also the reset target in Preferences. */
static inline unsigned GestureDefaultTask(unsigned gesture)
{
	switch (gesture)
	{
		case GS_LEFT_SWIPE:      return GT_PREVIOUS;
		case GS_RIGHT_SWIPE:     return GT_NEXT;
		case GS_UP_SWIPE:        return GT_CAST_ON;
		case GS_DOWN_SWIPE:      return GT_CAST_OFF;
		case GS_PALM:            return GT_PLAY_PAUSE;
		case GS_FIST:            return GT_MUTE;
		case GS_CLOCKWISE:       return GT_VOLUME_UP;
		case GS_ANTICLOCKWISE:   return GT_VOLUME_DOWN;
		default:                 return GT_NONE;
	}
}

/* Gesture control is opt-in too: a fresh record leaves it disabled, linked
 * to voice, and applying to every application. */
static inline void GestureDefaultPrefs(GesturePrefsRecord *prefs)
{
	memset(prefs, 0, sizeof(*prefs));
	prefs->magic = GESTURE_PREFS_MAGIC;
	prefs->enabled = 0;
	prefs->voice_link = 1;
	prefs->apps_only = 0;
	prefs->app_mask = (uint8_t)((1u << GA_COUNT) - 1u);
	for (unsigned gesture = 0; gesture < GS_COUNT; ++gesture)
		prefs->task[gesture] = (uint8_t)GestureDefaultTask(gesture);
}

/* Resolve the task for a gesture, applying the user's record with defaults
 * for anything unknown or invalid. */
static inline unsigned GestureTaskFor(unsigned gesture, const GesturePrefsRecord *prefs)
{
	if (gesture >= GS_COUNT) return GT_NONE;
	if (!prefs || prefs->magic != GESTURE_PREFS_MAGIC) return GestureDefaultTask(gesture);
	unsigned task = prefs->task[gesture];
	return task < GT_COUNT ? task : GT_NONE;
}

/* Whether gesture control may act while the given window title is in front.
 * `app` is a GestureApp value, or GA_COUNT when the front window is not one
 * of the listed applications. */
static inline int GestureAppAllowed(unsigned app, const GesturePrefsRecord *prefs)
{
	if (!prefs || prefs->magic != GESTURE_PREFS_MAGIC) return 1;
	if (!prefs->apps_only) return 1;
	if (app >= GA_COUNT) return 0;
	return (prefs->app_mask & (1u << app)) != 0;
}

#endif
