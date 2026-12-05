# VirtIO block storage

The MMIO block driver exposes the first attached disk as `virtio.block`
unit 0. Older clients can use the `virtioblock.device` alias or the
resident `virtio.device` library. The driver accepts registered physical
names such as `virtio.block7` as aliases for the device family.

Block reads and writes use byte offsets and lengths aligned to 512-byte
sectors. The driver also supports flushing the disk. `virtio.device` exposes
capacity and sector-size queries. See [`block.h`](block.h) and the
[filesystem service](../../services/filesystem/README.md).
