Video Player is a separate native SpiceOS application, installed as `VideoPlayer`.
Run `make run`, then choose Workbench > Video Player. The generated sample
`/Videos/demo.mpg` is already in the playlist. Select a clip and press Play;
Pause toggles pause/resume, Stop flushes playback, and the volume slider controls
audio gain. Open adds `.mpg` and `.mpeg` files to the playlist. Files also opens
these extensions in Video Player. Closing the window stops playback. At EOF,
playback advances to the next clip in the playlist.

Supported files are MPEG-1 program streams with MPEG-1 video and optional
MP2 audio (32, 44.1 or 48 kHz) or MPEG-1 Layer III (MP3) audio. Layer III
audio packets are demuxed by pl_mpeg and decoded with the vendored dr_mp3
decoder (`apps/videoplayer/mp3.c`, shared with MP3Player's vendor copy).
MPEG-2 video is accepted when it only uses the MPEG-1-compatible coding
tools: progressive sequence, 4:2:0 chroma, frame pictures, linear quantiser
scale (`q_scale_type` 0), MPEG-2 Table B-14 (`intra_vlc_format` 0), zigzag
scan (`alternate_scan` 0) and 8-bit intra DC precision. `VideoDecoderCreate`
scans the sequence and picture coding extensions for these fields and
rejects streams that select the MPEG-2-only tables, field pictures,
interlaced sequences or other chroma formats.
Input dimensions are limited to 720x576, at 20–60 fps;
output is a 256x144 preview with aspect-preserving letterboxing. Presentation
follows decoded frames through a 16 ms GUI poll, subject to the available CPU
budget; there is no fixed 10 fps cap. SpiceFS limits
individual files to 8 MiB. AVI, MPEG-2, MP4/H.264, seeking and network streaming
are not implemented. Large/high-rate clips may exceed the machine's decode
budget; the included sample is 160x120 at 25 fps.

Decoding runs entirely on SpiceOS in a dedicated Exec task using the vendored MIT
pl_mpeg decoder. It publishes frames through three ownership-tracked buffers;
the canvas reads the displayed buffer directly and keeps ownership until it
switches to the next picture. RGB conversion runs only when the GUI has consumed
the previous publication, so decoding never builds a queue of obsolete pictures. Audio is converted to
44100 Hz signed 16-bit stereo and submitted in 1024-frame blocks to ahi.device.
Video playback requests a 24-block DMA queue (about 557 ms), with a matching
audio decode lead. Volume changes can take about half a second to reach the
speakers; Stop flushes the queue and Pause halts DMA. Other players keep their
default eight-block queue. DMA starts after the queue has been primed; Drain
starts clips shorter than that threshold.
The PCM queue paces sound-enabled playback; video-only playback uses the monotonic clock.
Pause preserves the AC97 DMA position. AC97 has one PCM queue: stop MODPlayer
or MP3Player before playing a clip with sound. Video-only clips need no audio
device. No host rendering or host decoding service is used.

The bundled 24-second test pattern and 440 Hz tone are generated with host
FFmpeg (FFmpeg is not a runtime dependency):

```sh
ffmpeg -y -nostdin -hide_banner -loglevel error \
  -f lavfi -i testsrc2=size=160x120:rate=25 \
  -f lavfi -i sine=frequency=440:sample_rate=44100 -t 24 \
  -c:v mpeg1video -bf 0 -g 12 -q:v 8 \
  -c:a mp2 -b:a 128k -ar 44100 -ac 2 -f mpeg demo.mpg
```

Checks: `make test-videoplayer-host` exercises decoding, RGB conversion,
changing frames, MP2 samples, disabled audio, EOF and invalid inputs.
Checks run under ASan/UBSan.
`make test-videoplayer` boots a disposable QEMU filesystem and checks the
separate application, moving pictures, pause/resume, Stop, file selection, video-only EOF and recorded audio continuity. The test
installs the player beyond the old 32-entry boundary.

The installer upgrades legacy 32-entry directories to 64 entries, preserving
file contents and metadata. Before replacing an upgraded image it saves the
original as `<image>.before-directory-upgrade`. The kernel can also mount
legacy images directly, retaining their original 32-entry capacity.
`make test-spicefs-capacity` checks migration, metadata retention, backup and
failed-install atomicity; QEMU also supports `--legacy-layout --display-only`
for a native legacy-mount smoke test.

`make test-video-interaction` checks held window movement, mouse-up, resize,
Play/Pause/Stop, and recorded PCM continuity together at the normal 1280x800
display size. It also checks short clips that finish before the startup queue
is full. `make test-gui-damage` checks disjoint redraws, adjacent flush strips
and damage-list overflow under ASan/UBSan.

The desktop keeps separate cursor/movie damage rectangles, clips only the
title bar to rounded corners so opaque children can hide underlying content,
and draws title artwork into an opaque pixel buffer with one invalidation.
Compiler settings no longer force machine outlining in rendering/decoder loops.

## QEMU playback performance

```sh
python3 tools/test_lvgl_qemu.py --video-performance --display-size 1280x800
```

The test reports the host WAV sample rate over eight seconds and the guest's
decoded frames, dropped frames, resyncs and elapsed time spent in decode and
conversion. The guest measurements include time lost to preemption. Use
`--qemu /absolute/path/to/qemu` to compare emulator builds with the same clip
and display size.
