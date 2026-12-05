# networking.service

Exec loads the networking module at boot through
[`StartNetworkingService.c`](../StartNetworkingService.c). The module owns
DHCP, IPv4, DNS, TCP, and TLS. Applications use the synchronous
`network.library` client API to send requests over Exec message ports.

The module uses the kernel's Ethernet, entropy, and clock interfaces.
See the [networking implementation guide](../../networking/README.md) for
the request protocol, settings, and tests.
