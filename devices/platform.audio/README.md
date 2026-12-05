# AC97 audio

The `platform.audio` driver exposes QEMU's PCI AC97 controller as
`ahi.device`. Unit 0 is exclusive playback. It accepts signed 16-bit stereo
PCM at 44.1 kHz and supports buffering, pause, resume, flush, and drain.

Unit 1 is a shared mixer control handle for master volume and mute.
Unit 2 provides independent microphone capture in signed 16-bit stereo PCM
at 48 kHz. Each capture returns one 20 ms block.

The commands and buffer formats are in [`audio.h`](audio.h). The
[narrator](../../apps/speak/README.md) and media players use the playback unit.
