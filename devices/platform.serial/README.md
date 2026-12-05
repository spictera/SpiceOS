# QEMU serial UART

The serial driver serves QEMU's platform UART, discovered as `uart0`.
Open `platform.serial` unit 0 and use `IO_CMD_WRITE` with a readable byte
buffer. The adapter exposes writes to the serial console.

Kernel code can use `SerialPutChar` and `SerialWriteText` directly.
See [`uart.h`](uart.h).
