# QEMU camera and host input bridge

Open `camera.device` unit 0 for exclusive capture. Closing the handle stops
capture. `IO_CMD_READ` takes a writable buffer of at least
`CAMERA_FRAME_BYTES` and returns one packed 80 × 60 grayscale frame.
`actual` is zero when no newer frame is available.

Optional commands expose host gesture results, hand status, and preview
mirroring. Unit 1 is available when the configured host feeder provides
speech recognition. That unit polls text independently of camera capture.

See [`camera.h`](camera.h) for the mailbox and commands, and the
[QEMU camera guide](../../apps/whisper/README.md#camera-gestures-in-qemu)
for host setup.
