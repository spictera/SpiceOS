# networking.service

Networking is a separately linked, relocated and scheduled boot module, following
the existing `filesystem.service` model. It owns lwIP, DHCP, IPv4, ARP/ICMP,
UDP-backed DNS, TCP connection state, and Mbed TLS. These libraries are no longer
linked into the kernel's executable code. The service is embedded in the kernel
boot image, so it is available before downloading packages or mounting any
network filesystem.

The kernel retains the virtio Ethernet/entropy drivers and a small
`ethernet.library` bridge for raw frames, entropy, and QEMU Goldfish RTC reads.
Only the registered networking task may initialize/use that bridge. No lwIP,
DNS, socket or TLS objects cross its interface. This is module separation within
the OS's existing CHERI machine-mode trust model, not new MMU/process isolation.

## Message interface

Version 4 of `network.library` adds `Submit(request, replyPort)`. A caller
may submit several distinct requests to one private reply port before
collecting replies with `GetMsg`. Use the returned message address to match
the original request. Replies may arrive out of order. `NET_OK` from
`Submit` acknowledges submission. Read the operation result from
`request->result` after dequeuing that request's reply.

Keep each request, its buffers and the reply port alive until the reply
arrives, even after the consumer cancels. Discard the result at that
point and close any successfully opened handle that is no longer needed.
Use a separate port for blocking calls. Each connection supports one
pending operation at a time.

The version 2 interface still supports `Request()`. It discovers
`networking.service` and submits the request with `PutMsg`. The caller blocks on
`WaitPort`, consumes its reply with `GetMsg`, and deletes the temporary reply
port. The service receives with `GetMsg` and completes with `ReplyMsg`. Direct
port clients may link `networking/client.c` and use `NetworkingCall()` instead.

`networking/service.h` defines the versioned protocol, result codes and limits:

| Operation | Result |
| --- | --- |
| `NET_OP_STATUS` | Current DHCP IPv4 address, netmask, gateway and DNS address; `NET_ENOTREADY` until DHCP completes. |
| `NET_OP_RESOLVE` | Resolve an IPv4 literal or DNS hostname into `resolved[4]`. |
| `NET_OP_CONNECT` | Connect `hostname`/`port`; return an opaque connection ID. `NET_FLAG_TLS` requires a trusted CA PEM. |
| `NET_OP_READ` | Read up to `length` bytes into a writable capability; return `transferred`. Zero means EOF. |
| `NET_OP_WRITE` | Send bytes from a readable capability; return the possibly short `transferred` count. |
| `NET_OP_CLOSE` | Send TLS close-notify when applicable, then close TCP and release the slot. |
| `NET_OP_SET_DNS` | Set resolver address from `config.dns` and DNS port from `port`. Only an authenticated UID-0 sender may do this; outstanding DNS lookups cause `NET_EBUSY`. DHCP defaults to port 53. |

`message` must be the first member of a complete, tagged, readable/writable
request capability. The helper fills `version`, `payload`, and `reply_port`.
Requests, buffers, and trust PEM input must remain valid and unchanged until the
reply. The service validates bounds, permissions, protocol version, hostnames,
operation sizes and flags before using them. Async state snapshots the buffer,
hostname, timeout, reply port and connection reference.

Connection IDs carry a generation and are bound to the sender's kernel-supplied
user, group and application IDs from `GetMessageCredentials`. Another application
cannot use or close the connection by guessing its ID; reused slots get new IDs.
One operation may be pending per connection (`NET_EBUSY` otherwise).

There are eight connection slots and twelve pending requests. I/O is limited to
16 KiB per request; CA PEM input is limited to 256 KiB minus one byte. Default timeout is 10 seconds; explicit nonzero
`timeout_ms` may be at most 120 seconds. Timeouts are executed by the service, not
by abandoning an in-flight client stack request. A timed-out DNS lookup retains
its callback slot until lwIP completes, preventing a late DNS callback from
corrupting a reused request. Timeout or transport/TLS failure closes an affected
connection. Callers must handle errors and short reads/writes.

The old `network.library` method offsets remain, but version 2 is required for
`Request()` and the extended configuration struct. `Initialize()`/`IsReady()`
query service readiness; legacy `Poll()` is a no-op. Do not call blocking proxy
methods before the scheduler has started. Boot now starts the service task rather
than calling lwIP through a kernel library.

## TLS

The service uses Mbed TLS **3.6.6 LTS**, pinned separately in
`third_party/mbedtls-networking`; the pre-existing `third_party/mbedtls` source is
untouched. The configuration enables TLS 1.2 clients with ECDHE-RSA/ECDHE-ECDSA,
AES-GCM and SHA-2. TLS 1.0/1.1 and unauthenticated fallback are absent. TLS 1.3,
TLS server sockets, mutual TLS and session persistence are not implemented.

Each TLS connect must provide `ca_pem` and `ca_length`. The service takes a
private snapshot and reuses a parsed CA chain only for a byte-for-byte match.
One bundle stays cached. Connections pin it through SSL configuration cleanup.
A different bundle uses a private chain while the cache is pinned, or replaces
the idle entry after successful parsing. The service task owns these references.
Every connection still requires peer verification, sets SNI/hostname verification, and rejects
signature/chain/hostname errors. A verification callback additionally checks the
validity dates of the chain against UTC from the platform RTC; invalid RTC values
fail closed. Host libc `time()` and POSIX socket functions are not used. The RTC
backend is currently specific to the fixed QEMU `virt` platform and must be
provided by the platform clock service when porting to another machine.

The random generator is seeded from virtio entropy and initialization fails if
that source is unavailable. TLS allocations use Exec `AllocVec`/`FreeVec` with
zeroed memory. The kernel and service freestanding memcpy/memmove preserve CHERI capability
tags when copying pointer-bearing objects; the kernel's old bytewise copies
were corrected during regression testing. lwIP alignment uses
capability-preserving pointer arithmetic instead of integer pointer round trips.

There is no built-in universal CA bundle or enrollment trust policy. Boot packages
must provide their intended roots. TLS server authentication does not replace
device enrollment, package authorization, or RabbitMQ credentials/protocol logic;
those remain higher-level clients of this transport.

```c
#include <exec/execbase.h>
#include <proto/exec.h>
#include "network_library.h"
#include <string.h>

/* Run from a scheduled task after networking reports ready. */
int ConnectAuth(const void *ca, size_t ca_bytes, uint64_t *connection)
{
    NetworkLibrary_t *network = OpenLibrary(NETWORK_LIBRARY_NAME, 2);
    if (!network) return NET_ENOTREADY;
    NetworkingRequest_t request = {
        .operation = NET_OP_CONNECT,
        .flags = NET_FLAG_TLS,
        .port = 443,
        .timeout_ms = 30000,
        .ca_pem = ca,
        .ca_length = ca_bytes,
    };
    memcpy(request.hostname, "auth.apricote.net", sizeof("auth.apricote.net"));
    int result = network->Request(&request);
    if (result == NET_OK) *connection = request.connection;
    CloseLibrary(&network->library);
    return result;
}
```

## Event loop and boot layout

lwIP runs with `NO_SYS=1` on this service's single task. Raw callbacks, socket
progress and TLS handshakes run only there. Connect/resolve/read/write do not block
the loop; TLS WANT_READ/WANT_WRITE resumes on later passes. Receive credit follows
consumption, and bounded rings apply backpressure rather than dropping data.

The loop services packets, `sys_check_timeouts`, messages and pending operations,
then schedules a 5 ms CLINT wakeup and executes WFI. It cannot simply use an
indefinite `WaitPort`: DHCP/TCP/DNS and incoming packets must progress without a
client message. Clients still use ordinary blocking `WaitPort` for replies.
A future Exec timer/alarm service can replace this timed polling wait.

The image occupies the previously unused boot interval
`0x81110000`–`0x81200000`, between filesystem and Workbench. Linker assertions
check that its file, relocations and BSS fit. It uses a separate 64 KiB stack;
heap allocations come from Exec. `services/StartNetworkingService.c` relocates it
and registers its message port through `ServiceStart`.

The virtio Ethernet driver now uses the required 12-byte modern virtio-net header.
The prior legacy-sized header removed the first two bytes of outgoing Ethernet
frames and prevented DHCP. This was verified with a local packet capture and the
[virtio specification](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html).

## Build and verification

```sh
make -j8 kernel.elf workbench.bin
make test-networking
```

The QEMU integration test requires Python `cryptography` and permission to create
loopback sockets. It generates ephemeral CAs/server certificates, starts local
TCP/TLS/DNS servers on unprivileged ephemeral ports, builds a separate test kernel,
and boots on a temporary disk copy. Nothing is sent to public DNS or an external
TLS endpoint. The production kernel contains neither the test task nor test roots.

It checks DHCP/status, DNS, DNS timeout, plain and TLS echo, CHERI buffer rejection,
stale handle rejection, cross-application connection protection, UID-0 DNS control,
and rejection of untrusted, wrong-host and expired certificates. Normal DOS and
LVGL startup continue alongside the service. Keep logs and packet capture with:

```sh
python3 tools/test_networking_qemu.py --output /tmp/networking-check
```

A symbol check distinguishes embedded module bytes from linked kernel routines:

```sh
llvm-nm kernel.elf | rg ' (T|t|B|b|D|d) (lwip_|dns_|dhcp_|tcp_|ip4_|mbedtls_)'
```

This should print nothing. The corresponding symbols occur in
`networking_service.elf`. IPv6, static-IP administration, public UDP sockets,
TCP listeners and service restart recovery are outside this implementation.

The raw bridge lives in `devices/virtio.network/ethernet.c`; UART and RTC hardware access live in `devices/platform.serial` and `devices/platform.rtc`. See [driver discovery](../devices/README.md).

The browser client uses TLS 1.2 with SNI and extended master secret support.
P-256 and P-384 certificate keys are enabled. Browser HTTP framing and its
reviewed Mozilla CA bundle live under `apps/browser/`; the networking service continues
to require caller-supplied trust anchors and full certificate verification.

CA input is now bounded at 256 KiB minus one byte (`NET_MAX_CA`). P-521 is enabled
for a trust anchor in the bundle. SHA-1 parsing supports legacy root certificates;
the default verification profile still rejects SHA-1 certificate chains.
