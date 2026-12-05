# Device drivers

Hardware drivers and their Exec I/O adapters live together under `devices/`.

| Directory        | Virtio hardware ID | Purpose                                    |
| ---              | ---                | ---                                        |
| `virtio.network` | 1                  | Ethernet and the networking service bridge |
| `virtio.block`   | 2                  | Block storage                              |
| `virtio.entropy` | 4                  | Random bytes                               |
| `virtio.gpu`     | 16                 | Framebuffer presentation                   |
| `virtio.input`   | 18                 | Keyboard and mouse events                  |

`platform.serial` contains the QEMU UART driver, `platform.rtc` the Goldfish clock,
and `ramfb` the optional firmware framebuffer. `legacy` holds an unbuilt earlier
PCI/NVMe prototype.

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

`camera.device` exposes the QEMU grayscale camera independently of gesture
recognition. Open unit 0 to request capture and close the handle to stop it.
Use `IO_CMD_READ` with a writable buffer of at least `CAMERA_FRAME_BYTES`
bytes. A successful read reports either one packed 80 × 60 GRAY8 frame or
zero bytes if there is no newer frame. The handle is exclusive.
See [QEMU camera setup](../apps/whisper/README.md#camera-gestures-in-qemu).
