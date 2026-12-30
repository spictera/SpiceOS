# SpiceOS services

Registered services run in Exec tasks and communicate through message ports.
`ServiceStart` creates the port, registers the service name, and starts the
task. Clients use `FindService` to locate the port.

After `AddTask` succeeds, the registry publishes the service pointer by
advancing a release-ordered count. Readers acquire that count and scan
the published entries without locking. Published services, names and
ports must remain valid for the kernel lifetime. A lookup that misses
also checks the registration list under the Exec lock because a task
can run before `AddTask` returns. Registration and failed-start rollback
use that same lock with local preemption masked. Only unpublished
registrations may be rolled back.

| Service or component | Role |
| --- | --- |
| [filesystem.service](filesystem/README.md) | Mounts SpiceFS and handles filesystem requests. |
| [networking.service](networking/README.md) | Runs DHCP, IPv4, DNS, TCP, and TLS. |
| [Narrator](narrator/README.md) | Runs a speech worker and exposes `narrator.device`. |
| [Gesture recognition](gesture/README.md) | Runs inside Workbench and converts camera input to actions. |

The filesystem, networking and notification services register names
through `ServiceStart`. Narrator registers an Exec device. Gesture recognition
is compiled into Workbench and runs when Workbench polls it.
