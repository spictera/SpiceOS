# VirtIO entropy

Open `virtio.entropy` unit 0, also available as `virtiorng.device`.
`IO_CMD_READ` fills a writable buffer with random bytes supplied by QEMU's
VirtIO RNG backend. The request size must be between 1 and
`VIRTIO_RNG_MAX_READ` bytes. Check `actual` for the returned byte count.

The kernel also exposes the lower-level `VirtioRNGRead` API used by system
components. See [`entropy.h`](entropy.h).
