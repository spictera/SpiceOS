# VirtIO Ethernet

The VirtIO network driver exposes raw Ethernet through `ethernet.library`
and an Exec adapter named `virtio.network`, with `virtionet.device` as an
alias. The adapter operates on unit 0 and accepts frame reads and writes.

The [networking service](../../services/networking/README.md) owns the raw
NIC on normal boot. Applications use `network.library` for DNS, TCP, and
TLS. See [`network.h`](network.h) and [`ethernet.h`](ethernet.h)
for the kernel interface.
