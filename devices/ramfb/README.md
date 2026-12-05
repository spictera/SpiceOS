# Firmware framebuffer

RAMFB is an optional QEMU firmware framebuffer configured through
`fw_cfg`. The implementation requests a 640 × 480 buffer and exposes its
pixels through `RamFBPixels` after `RamFBInit` succeeds.

This is a low-level framebuffer interface without an Exec device entry.
The regular Workbench QEMU target uses [VirtIO GPU](../virtio.gpu/README.md).
See [`ramfb.h`](ramfb.h).
