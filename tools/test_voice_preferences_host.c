#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "apps/whisper/voice.h"

static void CheckPrefsRejected(const VoicePrefsRecord *prefs, unsigned command)
{
	/* Invalid records fall back to the built-in default for the command. */
	assert(VoiceActionFor(command, prefs) == VoiceDefaultAction(command));
}

int main(void)
{
	/* Phrase table and exact matching, including decoder repetitions. */
	assert(VoiceMatchPhrase("open browser") == VC_OPEN_BROWSER);
	assert(VoiceMatchPhrase("open the browser") == VC_OPEN_BROWSER);
	assert(VoiceMatchPhrase("notepad") == VC_OPEN_NOTEPAD);
	assert(VoiceMatchPhrase("turn up the volume") == VC_VOLUME_UP);
	assert(VoiceMatchPhrase("start casting") == VC_SWIPE_UP);
	assert(VoiceMatchPhrase("something else") == 0);
	assert(VoicePhraseEquals("open browser", "open browser"));
	assert(VoicePhraseEquals("open browser please", "open browser"));
	assert(VoicePhraseEquals("open browser open browser", "open browser"));
	/* Two complete copies followed by a truncated third are accepted. */
	assert(VoicePhraseEquals("open browser open browser open", "open browser"));
	assert(!VoicePhraseEquals("open browser open brow", "open browser"));
	assert(!VoicePhraseEquals("open browsers", "open browser"));
	assert(!VoicePhraseEquals("open", "open browser"));

	/* Built-in mapping covers every command and is its own inverse. */
	VoicePrefsRecord defaults;
	VoiceDefaultPrefs(&defaults);
	assert(defaults.magic == VOICE_PREFS_MAGIC);
	/* Voice control is opt-in: a fresh record must have it disabled. */
	assert(defaults.enabled == 0);
	for (unsigned command = 1; command < VC_COUNT; ++command)
	{
		assert(VoiceActionFor(command, &defaults) == VoiceDefaultAction(command));
		assert(VoiceDefaultAction(command) > VOA_NONE);
		assert(VoiceActionName(VoiceDefaultAction(command)) != NULL);
		assert(VoiceCommandPhrase(command)[0]);
	}
	assert(VoiceActionFor(0, &defaults) == VOA_NONE);
	assert(VoiceActionFor(VC_COUNT, &defaults) == VOA_NONE);

	/* A user record can rebind and disable commands. */
	VoicePrefsRecord custom = defaults;
	custom.action[VC_OPEN_BROWSER - 1] = VOA_OPEN_NOTEPAD;
	custom.action[VC_OPEN_NOTEPAD - 1] = VOA_NONE;
	custom.action[VC_SWIPE_LEFT - 1] = VOA_PLAY_PAUSE;
	assert(VoiceActionFor(VC_OPEN_BROWSER, &custom) == VOA_OPEN_NOTEPAD);
	assert(VoiceActionFor(VC_OPEN_NOTEPAD, &custom) == VOA_NONE);
	assert(VoiceActionFor(VC_SWIPE_LEFT, &custom) == VOA_PLAY_PAUSE);
	assert(VoiceActionFor(VC_VOLUME_UP, &custom) == VOA_VOLUME_UP);

	/* Malformed records are rejected wholesale, not partially applied. */
	VoicePrefsRecord broken = custom;
	broken.magic = 0;
	for (unsigned command = 1; command < VC_COUNT; ++command)
		CheckPrefsRejected(&broken, command);
	broken = custom;
	/* An out-of-range action byte disables just that command. */
	broken.action[VC_VOLUME_UP - 1] = VOA_COUNT;
	assert(VoiceActionFor(VC_VOLUME_UP, &broken) == VOA_NONE);
	broken.action[VC_VOLUME_UP - 1] = 0xff;
	assert(VoiceActionFor(VC_VOLUME_UP, &broken) == VOA_NONE);
	assert(VoiceActionFor(VC_OPEN_BROWSER, &broken) == VOA_OPEN_NOTEPAD);
	assert(VoiceActionFor(VC_OPEN_BROWSER, NULL) == VOA_OPEN_BROWSER);

	/* The serialized record is fixed-size regardless of struct padding. */
	assert(offsetof(VoicePrefsRecord, enabled) == sizeof(uint32_t));
	assert(offsetof(VoicePrefsRecord, action) == sizeof(uint32_t) + 1);
	assert(sizeof(defaults.action) == VC_COUNT - 1);
	assert(VOICE_PREFS_SIZE == sizeof(uint32_t) + 1 + (VC_COUNT - 1));

	/* Every canonical phrase resolves to exactly one command through the
	 * same matcher the whisper worker uses. */
	for (unsigned command = 1; command < VC_COUNT; ++command)
		assert(VoiceMatchPhrase(VoiceCommandPhrase(command)) == command);

	puts("PASS: voice phrase matching, default mapping, preference rebinding and validation");
	return 0;
}
