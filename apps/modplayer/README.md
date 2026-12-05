MODPlayer is an independently loaded native SpiceOS application. Build with
`make kernel.elf workbench.bin modplayer.bin`, then use `make run` (or `make run-standalone`).
These default to `qemu-spicefs-standalone.img`, a separate persistent disk image
that leaves the legacy `qemu-spicefs-v2.img` untouched. An explicit
`DISK_IMAGE=...` still selects another image. SpiceFS currently allows only 32
entries, including folders, per image; a full legacy image cannot accept the
player and demo tune.
Open Workbench > MOD Player, add `.mod` files with Open, select a playlist entry,
and use Play, Stop, Remove and the volume slider. Files also opens `.mod` files
in MODPlayer. An original demo tune is installed in `/Music/demo.mod`; the supplied sample
is installed in `/Music/open_womad2.mod`.

The program uses jar_mod for four-channel ProTracker modules (M.K., M!K!, 4CHN),
44100 Hz signed 16-bit stereo, two 1024-frame buffers and a dedicated Exec task.
The current device API copies each buffer into the AC97 DMA queue through DoIO;
it does not yet provide Amiga-compatible asynchronous SendIO/WaitIO semantics.
Other tracker formats, playlist persistence and seeking are not implemented.

`program.library` validates and relocates the disk image and keeps it resident
while callbacks/tasks exist. Programs currently run as trusted kernel-mode
code, as Workbench does. This loader does not provide process isolation.
LVGL operations stay on the desktop task; the audio task communicates through
messages and atomic state. Closing the window stops playback.

Checks:

    python3 tools/test_modplayer.py
    python3 tools/test_lvgl_qemu.py --modplayer --accel tcg,thread=single
    python3 tools/test_lvgl_qemu.py --modplayer-browser --accel tcg,thread=single

The latter records real AC97 output to a WAV file and verifies audible stereo
PCM, as well as launching the separate binary, adding a second song through the file
picker, playing it, muting it and stopping it.

The combined check repeatedly stops and restarts the supplied WOMAD sample,
then fetches and renders a local HTTP fixture while playback continues.
