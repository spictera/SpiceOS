# Text to speech

The narrator is a native SpiceOS program that embeds eSpeak NG. It exposes
speech as the Exec device `narrator.device` and the DOS stream `SPEAK:`.

## Build and installation

```sh
make narrator.bin host-espeak-data
```

The desktop installer places the program at `SYS:System/narrator` and the
voice files and dictionaries under `SYS:espeak/espeak-ng-data`. On normal
boot, Exec loads the program with `--greet`. The narrator initializes an
English voice, registers the device, and speaks the boot greeting. Playback
requires the AC97 audio device. The QEMU desktop target configures it.

## From text to audio

1. An application opens `SPEAK:` for writing with `dos.library`. Each
   write submits UTF-8 bytes to unit 0 of `narrator.device` using
   `NARRATOR_CMD_WRITE`. Exec clients can send the same request directly
   using a reply port.
2. The narrator task copies up to 4095 bytes from the request into a
   terminated buffer and calls eSpeak NG synchronously. Clients sending
   longer text should split it at UTF-8 character boundaries and check
   the number of bytes accepted.
3. eSpeak supplies signed 16-bit mono samples at 22.05 kHz. The narrator
   interpolates to 44.1 kHz, duplicates samples into both stereo channels,
   and submits PCM to `ahi.device`.
4. The narrator drains and closes the audio output, then replies. A
   synchronous DOS write therefore waits for playback. If another
   application owns the exclusive playback unit or audio fails, the
   request returns an error.

`NARRATOR_CMD_FLUSH` currently acknowledges the request without cancelling
active speech. See [the device header](../../devices/narrator.h) for command
IDs and [the audio driver guide](../../devices/platform.audio/README.md)
for playback and capture units.
