# Resident libraries

Active resident library implementations and public headers live here:

- `device_library`: hardware registration, enumeration and driver lookup.
- `display_library`: framebuffer presentation and raw input for LVGL.
- `dos_library`: file, directory and command APIs over filesystem.service.
  Version 2 appends flag-based open/error reporting and file-size queries for
  the newlib descriptor adapter; the version 1 function-table prefix is retained.
- `network_library`: IPC client interface to networking.service.
- `program_library`: trusted resident image loading and capability relocations.
  Application linker scripts retain constructor/destructor arrays for the newlib
  startup adapter; images remain resident while their callbacks can be used.

Exec remains in `exec/`. Its `InitExecLibrary.c` registers the resident libraries
and provides the current library-opening interface. Device-specific libraries
remain with their drivers under `devices/`.

Include public headers using workspace-relative paths, for example
`#include <libraries/dos_library.h>`. Objects are built under `build/libraries/`.

`legacy/library.c` and `legacy/library.h` are the superseded standalone library
registry and its old header representation. They are excluded from the build;
the active library header representation is in `exec/types.h`.

Aura and the old workbench.library have been replaced by the LVGL desktop in
`workbench/`. Their unbuilt source archive is in `legacy/aura/`.

`keymap/` contains the reusable physical-key-to-Unicode translator. It is currently linked into the Workbench input client; [its README](keymap/README.md) documents per-user layout preferences.
