# SpiceOS services

Registered services run in Exec tasks and communicate through message ports.
`ServiceStart` creates the port, registers the service name, and starts the
task. Clients use `FindService` to locate the port.

| Service or component | Role |
| --- | --- |
| [filesystem.service](filesystem/README.md) | Mounts SpiceFS and handles filesystem requests. |
| [networking.service](networking/README.md) | Runs DHCP, IPv4, DNS, TCP, and TLS. |
| [Narrator](narrator/README.md) | Runs a speech worker and exposes `narrator.device`. |
| [Gesture recognition](gesture/README.md) | Runs inside Workbench and converts camera input to actions. |

Only the filesystem and networking services in this table register names
through `ServiceStart`. Narrator registers an Exec device. Gesture recognition
is compiled into Workbench and runs when Workbench polls it.
