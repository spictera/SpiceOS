# Resident libraries

| Registered library | Purpose |
| --- | --- |
| `exec.library` | Task scheduling, memory, messaging, and library and device interfaces. Implemented in `exec/`. |
| `device.library` | Hardware registration, enumeration, and driver lookup. |
| `display.library` | Framebuffer presentation, input, and cursor interfaces for Workbench. |
| [`dos.library`](dos_library.md) | File, directory, and command APIs over `filesystem.service`. Version 2 adds flag-based open and file-size queries. Later versions add file replacement, batch moves, and metadata and access operations. |
| `network.library` | Application IPC client for `networking.service`. |
| `location.library` | Location preferences and user-supplied manual coordinates. |
| `program.library` | Trusted resident image loading and capability relocations. Loaded images remain resident while callbacks can use them. |
| [`legacy.library`](legacy_library.md) | Hybrid compartment that runs legacy 32-bit RISC-V ELF32 programs inside a bounded capability arena, under an Amiga/AROS/MorphOS personality (`ecall` exec/dos/utility wrappers) or an RV32 Linux personality (`a7` syscall numbers). |
| `virtio.device` | Compatibility library for VirtIO block I/O. Implemented in `devices/virtio.block/`. |
| `ethernet.library` | Raw NIC interface used by the networking service. Implemented in `devices/virtio.network/`. |

[`InitExecLibrary.c`](../exec/InitExecLibrary.c) registers these libraries at
startup. Application linker scripts retain constructor and destructor arrays
for the newlib startup adapter.

Include public headers using workspace-relative paths, for example
`#include <libraries/dos_library.h>`. Objects are built under `build/libraries/`.

`legacy/library.c` and `legacy/library.h` (under `libraries/legacy/`) are the
superseded standalone library registry and its old header representation. They
are excluded from the build; the active library header representation is in
`exec/types.h`.

The hybrid legacy-RISC-V compartment (`legacy.library`) keeps only its public
definition, [`legacy_library.h`](legacy_library.h), in this directory, like the
other library headers; its implementation lives at the workspace root in
[`legacy/`](../legacy/) (`library.c`, `dispatch.c`, `linux_syscall.c`,
`legacy_isa.c`, `stub.h`/`stub.S`).

Aura and the old workbench.library have been replaced by the LVGL desktop in
`workbench/`. Their unbuilt source archive is in `legacy/aura/`.

`keymap/` contains the reusable physical-key-to-Unicode translator. It is currently linked into the Workbench input client; [its README](keymap/README.md) documents per-user layout preferences.
