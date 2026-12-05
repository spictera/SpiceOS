# Goldfish real-time clock

The QEMU Goldfish clock is available as `platform.rtc` on unit 0. Read into a
writable `uint64_t` through Exec I/O. `IO_CMD_READ` returns Unix time in
seconds. `RTC_CMD_READ_NANOSECONDS` returns the native nanosecond counter.

The kernel can also call `PlatformRTCUnixTime` or `PlatformRTCNanoseconds`
directly. See [`rtc.h`](rtc.h).
