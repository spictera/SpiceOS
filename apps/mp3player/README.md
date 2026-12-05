MP3 Player is a separate native SpiceOS application, installed as `MP3Player`.
Run `make run`, then choose Workbench > MP3 Player. Open adds `.mp3` files to a
playlist; select a song and use Play, Stop, Remove and the volume slider. Files
also opens `.mp3` files in this player. Closing the window stops playback.

The original sample `/Music/demo.mp3` is a 30-second 440 Hz tone, generated with:

    ffmpeg -f lavfi -i sine=frequency=440:duration=30:sample_rate=44100 -ac 2 -c:a libmp3lame -b:a 64k -metadata title="SpiceOS MP3 Demo" demo.mp3

Playback uses the pinned dr_mp3 decoder, software gain, mono-to-stereo conversion
and linear resampling to 44100 Hz signed 16-bit stereo. Encoded files up to 8 MiB
are loaded into memory; PCM is decoded incrementally into double buffers by a
dedicated Exec task. The decoder and allocator preserve CHERI capabilities.

AC97 has a single PCM queue and no mixer. One player task owns audio until it
stops or finishes; a second player reports audio busy. Stop the first and press
Play in the second. Both requests of a player's double buffer share ownership.

There is no seeking, pause, streaming URL playback or saved playlist yet.
SpiceFS supports 64 directory entries and 8 MiB per file; legacy 32-entry
images are upgraded by the host installer with a backup.

Checks:

    make test-mp3player-host
    make test-mp3player

Host tests cover stereo/mono, CBR/VBR, 44.1/48/22.05 kHz input, pitch, gain,
mute, EOF, repeated load/unload and invalid inputs under ASan/UBSan. QEMU tests
exercise the separate binary, picker, playlist, Play/Stop, mute and audio
ownership transfer between MP3 and MOD players; the recorded WAV verifies PCM
output and the MP3 sample's pitch.

Window-drag regression: `make test-audio-drag` (host ffmpeg and nm required).
It checks visible window movement while the mouse is held, mouse-up delivery,
and that a released window stops following the pointer, while measuring silent
gaps in captured PCM during redraws. The visual check includes the window edge
and moves right, down, left and up. Window position and cursor rendering use
LVGL directly; widget timers keep running during a grab. The shared AC97 driver maintains up to eight DMA buffers (~186 ms) to absorb
rendering jitter; Stop flushes queued audio. Queue backpressure and drain waits
sleep through `WaitWordUntil` in 10 ms steps, releasing the device lock between
checks. Flush and final close cancel outstanding waits using a generation
check. Buffered playback therefore does not continuously poll PCI registers.
The scheduler uses a 5 ms quantum.
Input collection runs independently of rendering, with motion coalescing and
explicit grab cancellation on software queue overflow. Workbench and the
networking service block their tasks between polls instead of occupying a
scheduler slot in `wfi` or programming the hart timer from application code.
The drag test compares completed-frame latency with playback running and stopped.

The MP3 decoder and LVGL (including widgets, fonts and text) use `-O2`
to sustain audio playback while drawing the desktop. Native 44.1 kHz tracks
skip unnecessary resampling arithmetic.

MP3 and MOD status timers poll at 100 ms, but redraw only on a state, track,
error, or whole-second clock change. Identical status text does not trigger
continuous layout and painting while music plays.
