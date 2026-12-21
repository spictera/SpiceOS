#include <stddef.h>
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "apps/whisper/gesture_prefs.h"

int main(void)
{
	/* Every gesture and task has a name, and the names are unique enough to
	 * use as Preferences labels. */
	for (unsigned gesture = 0; gesture < GS_COUNT; ++gesture)
	{
		assert(GestureName(gesture)[0]);
		assert(GestureDefaultTask(gesture) > GT_NONE);
		assert(GestureDefaultTask(gesture) < GT_COUNT);
		assert(strcmp(GestureTaskName(GestureDefaultTask(gesture)), "Disabled"));
		assert(GestureTaskName(GT_NONE) != NULL);
	}
	for (unsigned task = 0; task < GT_COUNT; ++task)
		assert(GestureTaskName(task) != NULL && GestureTaskName(task)[0]);
	for (unsigned app = 0; app < GA_COUNT; ++app)
		assert(GestureAppName(app)[0]);

	/* Gesture control is opt-in; a fresh record is disabled, linked to
	 * voice, unrestricted by application and uses the defaults. */
	GesturePrefsRecord defaults;
	GestureDefaultPrefs(&defaults);
	assert(defaults.magic == GESTURE_PREFS_MAGIC);
	assert(defaults.enabled == 0);
	assert(defaults.voice_link == 1);
	assert(defaults.apps_only == 0);
	assert(defaults.app_mask == (1u << GA_COUNT) - 1u);
	for (unsigned gesture = 0; gesture < GS_COUNT; ++gesture)
		assert(GestureTaskFor(gesture, &defaults) == GestureDefaultTask(gesture));
	assert(GestureTaskFor(GS_COUNT, &defaults) == GT_NONE);

	/* A user record can rebind and disable gestures. */
	GesturePrefsRecord custom = defaults;
	custom.task[GS_LEFT_SWIPE] = GT_OPEN_NOTEPAD;
	custom.task[GS_PALM] = GT_NONE;
	custom.task[GS_CLOCKWISE] = GT_MUTE;
	assert(GestureTaskFor(GS_LEFT_SWIPE, &custom) == GT_OPEN_NOTEPAD);
	assert(GestureTaskFor(GS_PALM, &custom) == GT_NONE);
	assert(GestureTaskFor(GS_CLOCKWISE, &custom) == GT_MUTE);
	assert(GestureTaskFor(GS_RIGHT_SWIPE, &custom) == GestureDefaultTask(GS_RIGHT_SWIPE));

	/* Malformed records fall back to built-in defaults wholesale. */
	GesturePrefsRecord broken = custom;
	broken.magic = 0;
	for (unsigned gesture = 0; gesture < GS_COUNT; ++gesture)
		assert(GestureTaskFor(gesture, &broken) == GestureDefaultTask(gesture));
	assert(GestureTaskFor(GS_LEFT_SWIPE, NULL) == GestureDefaultTask(GS_LEFT_SWIPE));
	/* An out-of-range task disables just that gesture. */
	broken = custom;
	broken.task[GS_RIGHT_SWIPE] = GT_COUNT;
	assert(GestureTaskFor(GS_RIGHT_SWIPE, &broken) == GT_NONE);
	broken.task[GS_RIGHT_SWIPE] = 0xff;
	assert(GestureTaskFor(GS_RIGHT_SWIPE, &broken) == GT_NONE);
	assert(GestureTaskFor(GS_LEFT_SWIPE, &broken) == GT_OPEN_NOTEPAD);

	/* Application allowlist: off means every application is allowed. */
	assert(GestureAppAllowed(GA_SPICENET, &defaults));
	assert(GestureAppAllowed(GA_COUNT, &defaults));
	GesturePrefsRecord listed = defaults;
	listed.apps_only = 1;
	listed.app_mask = (uint8_t)(1u << GA_SPICENET);
	assert(GestureAppAllowed(GA_SPICENET, &listed));
	assert(!GestureAppAllowed(GA_NOTEPAD, &listed));
	assert(!GestureAppAllowed(GA_COUNT, &listed));
	listed.apps_only = 0;
	assert(GestureAppAllowed(GA_NOTEPAD, &listed));
	assert(GestureAppAllowed(GA_COUNT, &listed));
	/* A malformed record never restricts gestures. */
	assert(GestureAppAllowed(GA_COUNT, &broken));

	/* Window titles resolve to the allowlist entries, unknown titles do not
	 * match any listed application. */
	assert(GestureAppForTitle("SpiceNet") == GA_SPICENET);
	assert(GestureAppForTitle("Notes") == GA_NOTEPAD);
	assert(GestureAppForTitle("Notes / file preview") == GA_NOTEPAD);
	assert(GestureAppForTitle("Video Player") == GA_VIDEO_PLAYER);
	assert(GestureAppForTitle("MOD Player") == GA_MUSIC_PLAYER);
	assert(GestureAppForTitle("MP3 Player") == GA_MUSIC_PLAYER);
	assert(GestureAppForTitle("SpiceOS - Settings") == GA_COUNT);
	assert(GestureAppForTitle(NULL) == GA_COUNT);

	/* The serialized record is fixed-size regardless of struct padding. */
	assert(offsetof(GesturePrefsRecord, enabled) == sizeof(uint32_t));
	assert(offsetof(GesturePrefsRecord, voice_link) == sizeof(uint32_t) + 1);
	assert(offsetof(GesturePrefsRecord, apps_only) == sizeof(uint32_t) + 2);
	assert(offsetof(GesturePrefsRecord, app_mask) == sizeof(uint32_t) + 3);
	assert(offsetof(GesturePrefsRecord, task) == sizeof(uint32_t) + 4);
	assert(sizeof(defaults.task) == GS_COUNT);
	assert(GESTURE_PREFS_SIZE == sizeof(uint32_t) + 4 + GS_COUNT);

	puts("PASS: gesture names, default mapping, preference rebinding, application allowlist and validation");
	return 0;
}
