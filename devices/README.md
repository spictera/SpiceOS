# Device drivers

Hardware drivers and their Exec I/O adapters live together under `devices/`.

| Driver | VirtIO ID | Purpose |
| --- | --- | --- |
| [virtio.network](virtio.network/README.md) | 1 | Ethernet and the networking service bridge |
| [virtio.block](virtio.block/README.md) | 2 | Block storage |
| [virtio.entropy](virtio.entropy/README.md) | 4 | Random bytes |
| [virtio.gpu](virtio.gpu/README.md) | 16 | Framebuffer presentation |
| [virtio.input](virtio.input/README.md) | 18 | Keyboard, mouse, and tablet events |
| [platform.audio](platform.audio/README.md) | | AC97 playback, mixer, and capture |
| [platform.camera](platform.camera/README.md) | | QEMU camera and optional host input |
| [platform.rtc](platform.rtc/README.md) | | QEMU Goldfish real-time clock |
| [platform.serial](platform.serial/README.md) | | QEMU serial console |
| [ramfb](ramfb/README.md) | | Optional QEMU firmware framebuffer |
| [Narrator](../services/narrator/README.md) | | Software speech device registered by the narrator task |
| [legacy](legacy/README.md) | | Historical PCI/NVMe prototype |

## Discovery and names

`device_drivers.c` is the built-in driver manifest. The MMIO scanner registers
hardware with `device.library`; registration matches the bus and hardware ID to
this manifest and records `driver_name` and `driver_directory`. Unknown hardware
remains enumerated without a driver binding. The directory is source metadata;
drivers are compiled into the kernel, not loaded by scanning disk directories.

Use `device.library` version 2 `FindDeviceByDriver("virtio.block", 0)` to find the
first block device, regardless of its MMIO slot. Physical names such as
`virtio.block7` describe discovery slots, not disk unit numbers. Exec
`OpenDevice("virtio.block", 0, request, 0)` accepts canonical names; registered
physical names and previous names such as `virtioblock.device` also resolve.
The resident block library retains its `virtio.device` name for compatibility.

Block, GPU, network and entropy currently use the first matching hardware unit;
their Exec adapters reject nonzero units. Input aggregates up to four devices.
Adding another driver requires its implementation, manifest entry and Makefile
sources. Hardware initialization stays in the corresponding driver directory.

Run `make test-device-layout` to exercise discovery with reordered QEMU devices,
canonical/legacy/physical block I/O, the desktop, networking and TLS.
