# Narrator speech service

Exec loads `SYS:System/narrator` on normal boot. The program initializes
eSpeak NG and registers `narrator.device`. The current service has no
`narrator.service` registry entry.

Programs can write to the DOS stream `SPEAK:` or submit a
`NARRATOR_CMD_WRITE` request directly to unit 0. The worker synthesizes the
text, plays the audio through `ahi.device`, and replies to the request.
The boot greeting uses the same synthesis path.

See the [speech implementation guide](../../apps/speak/README.md) for
build and deployment steps, input limits, and audio requirements.
