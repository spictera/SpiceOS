# VirtIO GPU

The VirtIO GPU driver configures a framebuffer and presents it on the QEMU
display. The Exec adapter opens `virtio.gpu` unit 0, also available as
`virtiogpu.device`, and accepts `IO_CMD_PRESENT`.

Workbench normally uses `display.library`, which provides the framebuffer,
presentation, and cursor interfaces used by LVGL. See [`gpu.h`](gpu.h) and
the [library guide](../../libraries/README.md).
