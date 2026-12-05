# VirtIO input

The driver combines events from up to four QEMU VirtIO input devices,
including keyboards, mice, and tablets. The Exec interface is
`virtio.input` unit 0, with `input.device` as an alias.

`IO_CMD_READ` polls into a writable `VirtioInputEvent_t`. The request's
`actual` field reports the event size, or zero when no event is queued.
Workbench consumes input through `display.library` and applies the
[keymap library](../../libraries/keymap/README.md) to keyboard events.
See [`input.h`](input.h) and [`event_queue.h`](event_queue.h).
