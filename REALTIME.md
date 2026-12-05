# Interactive and media scheduling

SpiceOS currently runs in M mode on QEMU virt with two pinned task queues.
Input uses the hart 0 M-mode PLIC context (context 0), priority 4. Its IRQ
handler acknowledges Virtio, increments a notification sequence, completes
through the same claim register, and wakes the resident `input.collect` task.
Packet parsing and queue recycling happen in that priority-20 task. The GUI
consumes queued input asynchronously. A watchdog covers missing notifications.
Audio remains an AC97 DMA descriptor queue with sleeping producer backpressure;
it is not yet a separate interrupt-driven audio driver task.

`DisableTimerInterrupts` returns an opaque paired token. It masks MTIE/MSIE and
raises the local PLIC threshold to 3, preserving global MIE and high-priority
external input. Restore the token on the same hart. Trap save/restore preserves
these masks per task. IRQ entry itself still runs with global MIE clear; nested
interrupts are not enabled. External IRQs that interrupt a critical section do
not switch tasks or acquire scheduler locks. Priority selection is strict with
round-robin ties; there is no general IPC priority inheritance yet. Network
polling runs below the GUI instead of retaining its old priority 7 (which had
previously been ignored). Polling tests must block while lower-priority workers
run, rather than assume an explicit yield lowers their priority.

The allocator reserves large page runs before clearing them outside its lock;
reclaiming runs cannot be reused until their out-of-lock clearing finishes.
Detached task reclamation runs in a low-priority reaper. Wait-word queues are
separate per hart. Shared locks use FIFO packed ticket words, initialized to
zero, with fewer than 65536 simultaneous waiters.

## Presentation and audio clock

Virtio GPU 2D has two independent host resources backed by the same persistent,
bounded guest staging image. LVGL draws directly into that guest image, then
transfers current and previous damage to the inactive host resource. Only after
all transfers complete does scanout switch resources. The front host resource
is untouched during drawing. This avoids full CPU-buffer synchronization while
retaining completed-frame presentation. Virtio 2D does not provide a vblank
callback, so this is not a hardware vblank-synchronized flip.

Video slots publish pixels/PTS with release/acquire ordering and stay owned
while the GUI canvas reads them. AC97 CIV/PICB provide the actual consumed-frame
clock, rather than submitted bytes. Future frames wait and obsolete frames are
dropped. The DMA underrun counter is `ac97_underruns`. QEMU virt DMA is coherent;
a physical noncoherent platform still needs platform-specific cache maintenance.
No repeated framebuffer/audio mapping or TLB shootdown is required by this path.

## Measurements and emulator

`tools/test_lvgl_qemu.py --latency-profile` captures shared `rdtime` (10 MHz)
per-hart maxima for trap/global-IRQ-off time, preemption-off time, and per-lock
wait/hold time. It also captures per-hart PLIC claim/complete counters. These are
wall-clock maxima under emulation, including host scheduling delays; they are
not physical-machine execution bounds.

This CHERI QEMU build does not support safe multi-threaded TCG. Its default
single-threaded SMP round-robin quantum is 100 ms. Build a private 1 ms version:

```
make qemu-low-latency
make run DISPLAY_BACKEND=gtk QEMU_SYSTEM=$PWD/build/qemu-low-latency/qemu-system-riscv64xcheri
```

The helper reads the existing QEMU Ninja build and writes only under
`build/qemu-low-latency`; it does not modify the installed SDK or upstream
sources. `make run` and test targets accept `QEMU_SYSTEM=/absolute/path/to/qemu`
to compare; the installed SDK remains the default. Keep
`-accel tcg,thread=single` for CHERI tagged-memory correctness.

## Validation status

The host allocator stress (48,000 operations), FIFO lock contention/wraparound,
priority selection, and exhaustive shifted string-copy checks passed. Native
CHERI memory/capability checks, both hart workers, floating-point register
preservation, cooperative park/resume, retirement, and isolated deadline wakes
passed. PLIC telemetry verified matched claims/completions exclusively on hart
0, including delivery while timer/software preemption was masked.

The complete media responsiveness/continuity check is still an acceptance gate,
not a claimed success. Earlier 1280x800 runs passed visible move/release/resize
checks but exceeded the 750 ms presentation limit and contained audio gaps.
An earlier broader newlib loaded-application run timed out during GUI startup
after passing its kernel lock/allocation/retirement checks; the DOS mutex fix
described below now allows the complete acceptance run to pass. Host load exceeded 13 on
four CPUs during this session; wall-clock maxima include that contention.
Audio still shares a worker with MPEG decoding. Separating high-priority audio
refill from lower-priority video decode, and validating CPU/rendering budgets,
remains necessary if the media check continues to fail.

Latest retained 1280x800 media evidence is in
`build/realtime-media-final/result.json` and `latency.json`. Visible movement,
release and resizing passed. Median presentation was 875.0 ms, maximum 1283.1 ms
(limit 750 ms). The first recorded tone second had the expected 440 crossings,
but the first three seconds contained a 10801-frame audio gap (limit 128).
All 176 input PLIC claims completed on hart 0, including 16 claims during masked
preemption. The measured worst trap interval was 286369.4 us; this is not an
acceptable hard real-time bound and needs further attribution under controlled
host load. These results are improvements, not a completed responsiveness fix.

## Workbench-button input freeze investigation

Input IRQs now suppress further used-ring notifications while the resident
worker drains a device ring. After draining, the worker rearms notifications,
issues an I/O fence and checks for newly queued events before sleeping. This
coalesces bursts without relying on a future IRQ to cover the rearm race.
`Schedule()` was not changed for this investigation.

F12 prints an `Input debug:` line to serial from the input worker, outside the
hardware IRQ and outside the event-queue gate. It contains hexadecimal counts
of IRQ claims/completions, GUI polls/delivered events, and collected events per
input device (discovery order). Capture a line while input works and another
after moving the mouse during a freeze. If no diagnostic appears, note that too;
the keyboard notification path may also be stalled. Printing is user-triggered.

Repeated Workbench menu open/close, pointer bursts and button edges passed using
both the installed and private emulators, a copy of the standalone disk, and
native MPEG playback. Swedish keyboard input, saved layout and reboot checks
also passed after notification coalescing. The reported freeze has not been
reproduced; this change and diagnostic are not proof its cause is resolved.

## Confirmed DOS priority deadlock and graphical input coverage

The extended SDL/audio run hung during startup with hart 0 spinning at
`DOSRegisterCommand`'s `LockDOS` acquisition (PC 0x800120c0 in that pre-fix
kernel). DOS retains this lock across filesystem IPC. A higher-priority caller
spinning on the same hart can prevent its lower-priority owner from resuming
and releasing it. This is a software priority inversion, independent of host
emulation speed. It was not a reproduced Workbench-button trap.

`LockDOS` now sleeps on a contended word through Exec's wait-word API; unlock
publishes zero before waking a waiter. No interrupts are masked across the DOS
operation. This resolves active spinning on a lower-priority owner, rather than
implementing general priority inheritance. The DOS API and scheduler are
unchanged.

`make test-dos-lock` runs two different-priority tasks pinned to the same hart.
The owner yields while holding the real DOS lock, and the higher-priority task
calls command registration. The original spinlock reproducibly timed out at
the first handoff (`build/dos-lock-spin-baseline`). The fix passes 32 handoffs
with both QEMU builds (`build/dos-lock-fixed` and `build/dos-lock-fixed-sdk`).
The full native newlib acceptance run now passes (`build/dos-lock-newlib`),
including GUI startup, loaded application file I/O, task-local cleanup and stream
cleanup.

`tools/test_lvgl_qemu.py --workbench-menu --frontend-input gtk|sdl` also supports
real graphical input under a private X display. XTest events go to the window
belonging to the launched QEMU PID; screenshot/diagnostic requests still use the
monitor. Tests cover quick/held clicks, drag-away releases, sustained motion,
burst clicks, and the F12 diagnostic. GTK and SDL passed, including native MPEG
playback. The post-fix SDL run also uses SDL audio with a silent dummy device
and checks that decoded pictures continue advancing after menu/input stress
(`build/workbench-menu-sdl-media-fixed`). This checks graphical input and
playback liveness, not PCM continuity or frame-rate limits. Native Wayland and
multi-monitor host pointer-grab behavior were not covered.

## Cursor movement while a view is loading

The Workbench pointer no longer depends on LVGL repainting its system layer.
`display.library` version 3 appends cursor initialization and nonblocking movement
operations without changing its version-2 prefix. The virtio GPU driver creates
an arrow and eight hourglass images once, then uses the separate cursor virtqueue
(queue 1) for movement and animation. This path never takes the framebuffer's
control-queue lock, copies screen pixels, or disables interrupts. Cursor command
storage remains unchanged until the device consumes it; a busy queue is retried
with the latest position on the next poll. Cursor queue completion IRQs are
suppressed because completion is polled.

`workbench.input` (priority 8) collects input and drives this cursor. It sleeps
between bounded, four-millisecond polls, and never calls LVGL. A single-producer,
single-consumer ring passes ordered button/key edges and absolute position
snapshots to the UI task with acquire/release publication. On overflow, the UI
cancels held input before accepting fresh events, preventing a lost release from
leaving a window grabbed. Motion is coalesced by the UI between button edges.
The existing priority-20 device collector and scheduler are unchanged.

Explicit view transitions mark work as pending before widget construction.
The cursor shows the animated hourglass after 250 ms of pending work and
restores the arrow after the UI completes rendering and presentation.
Ordinary frame and scheduler delays leave the arrow visible. All widgets still run
on the one LVGL task. Older display libraries or unsupported cursor queues fall
back to the software LVGL cursor, with its usual rendering dependency.

`tools/test_lvgl_qemu.py --cursor-busy` checks continuing UI progress and cursor
command completion during Preferences and asynchronous directory loading.
`--frontend-input sdl` additionally samples the real X cursor sprite; run it under
a private X display. Ordinary screenshots omit hardware cursors. Menu-burst and
media-player tests check click/release delivery and playback compatibility.

## Asynchronous views and geometry

`workbench.files` runs at priority 2 and owns filesystem/program-loading work. It
never calls LVGL. The UI first paints the empty/loading window; only the flush
completion releases its request to the file task. Generation-tagged messages
cross bounded SPSC queues with acquire/release publication. Queues provide
backpressure, not a file-count limit. The UI keeps the latest unpublished request
when navigation overtakes the worker, and discards results for cancelled
requests. In-flight DOS requests retain their buffers until replies arrive.

Directory and icon results are applied in batches of at most four per UI cycle.
Only visible icon widgets plus one row of overscan exist, with at most four cells
created per cycle. Old directory models are freed eight items per cycle. All
widget creation, image-cache updates, geometry and program entry calls stay on
the LVGL task. File previews and module I/O run on the file task; modules build
their widgets on the UI task after the application shell has been presented.

Move/resize handlers only record the newest requested rectangle. The UI applies
it once per cycle before rendering; mouse release, press loss and input reset end
the grab. These handlers do no filesystem I/O. They remain on the UI task because
moving LVGL calls to another task would introduce races. Virtualized drawers
bound the layout work during resize to the visible icons rather than all files.
The input/cursor task continues independently during rendering.

The double-click clock is captured by the input collector, not inferred from the
time a queued event eventually runs. The asynchronous drawer test checks actual
shell/first-result timestamps and window geometry while enumeration is active.

Marquee and group-drag overlays are UI-only and perform no disk I/O. Immutable
selection snapshots go to the file worker for atomic moves and merged layout
saves. Accepted mutations finish even if navigation changes the current view;
directory enumeration services queued mutations between entries and while
waiting for result-queue space. Completion messages refresh affected views on
the UI task. The independent input task remains responsible for cursor motion.
