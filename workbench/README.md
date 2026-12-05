# ExecSG Workbench — LVGL

The active desktop uses native [LVGL](https://github.com/lvgl/lvgl) 9.2.2
objects for layout, drawing, input, widgets and the mouse cursor. It runs as a
separate CHERI RISC-V purecap module loaded from SpiceFS.

```sh
make -j8 kernel.elf workbench.bin
make run DISPLAY_BACKEND=gtk
```

`make run` installs Workbench on `DISK_IMAGE` before booting. `CHERI`, `QEMU`
and `DISK_IMAGE` can be overridden on the make command line. The default display
is still `curses`; choose an available graphical QEMU backend for the desktop.
Make fetches missing pinned Git dependencies on the first build. Use
`make fetch-third-party` to fetch the normal build's source dependencies
ahead of time. Later builds reuse the existing checkouts. Git pins live
in [third-party.mk](../third-party.mk) and the [browser source lock](../apps/browser/sources.lock.json).

The desktop includes an Ambient-style menu bar, dock and artwork, a directory
browser backed by `dos.library`, an editable Notes/file preview window, and
Preferences for appearance, background, desktop icons, window corners and
shadows. Title bars support dragging, minimize/hide, maximize/restore and close;
the lower right handle resizes windows. Dock buttons reopen hidden windows.
Right-click opens the desktop menu; click the background to dismiss it. The
mouse wheel scrolls the container under the pointer. Tab/Enter navigate controls;
the keyboard also edits Notes.

See the [SpiceShell command guide](../libraries/dos_library.md) for the
Workbench terminal.

## Architecture

- `workbench/src/lvgl_desktop.c`: retained native LVGL desktop and events.
- `workbench/src/lvgl_backend.c`: display flush, relative mouse input, wheel,
  keypad input, cursor, monotonic ticks and idle timer servicing.
- `libraries/display_library.c` / `libraries/display_library.h`: kernel framebuffer, rectangle
  presentation and raw input transport. This replaces the active Aura library;
  there is no kernel widget tree or compositor.
- `workbench/src/lvgl_memory.c`: single-task 512 KiB free-list allocator with
  splitting, coalescing and realloc. It keeps capability provenance in the pool.
- `workbench/src/lvgl_libc.c`: capability-preserving memory copies for both LVGL
  and compiler-generated structure copies.
- `workbench/include/lv_conf.h`: freestanding 32-bit software-renderer settings;
  no OS integration, floating point, external font engine or host C library.
- [`lvgl-cheri.patch`](lvgl-cheri.patch) contains the adaptations applied to a fresh LVGL checkout.

The retired Aura/Workbench
implementations are archived under `legacy/aura/`.
They are excluded from both active binaries. Old programs opening `aura.library`
must be ported; the new `display.library` is a different, smaller interface.

## CHERI and size limits

LVGL's upstream bytewise copies erase capability tags in pointer-bearing
objects. The local port copies aligned capability-sized words with capability
loads/stores, including during realloc and overlapping memmove. The linked-list
payloads are aligned to 16 bytes before appending capability links, and draw
buffer alignment uses byte-pointer arithmetic.

The display adapter validates the framebuffer capability and copies partial
XRGB8888 drawing buffers into it. It combines flush damage and presents at the
last flush. The cursor is an LVGL object, so framebuffer writes cannot overwrite
kernel cursor save-under state. No floating-point enablement is needed.

The linker enforces the 1 MiB SpiceFS file limit and 2 MiB module slot.
The current configuration uses a 60 KiB partial drawing buffer and a 512 KiB
allocation pool. Artwork uses 256-color indexed images; the bundled 12-pixel font
contains ASCII and the UI symbols at 2bpp. Generated assets are checked in;
`python3 tools/pack_lvgl_assets.py` regenerates them with Pillow.

## Verification

```sh
make -j8 kernel.elf workbench.bin
make test-lvgl-memory
python3 tools/test_lvgl_qemu.py --output /tmp/lvgl-check
```

The allocator test covers alignment, realloc preservation/failure, exhaustion and
repeated splitting/coalescing. The smoke test uses a copy of the repository disk image, a headless QEMU monitor
through stdio, and real virtio mouse/keyboard input. It captures screenshots and
checks boot, framebuffer output, folder navigation, appearance settings, window
controls and keyboard editing. `--output` must name a new directory; without it,
temporary evidence is removed. The supplied disk fixture must have `docs` as its
second browser entry (as in the repository image). The original disk is never
modified by this test. Override `--qemu` or `--disk` when needed.

Appearance preferences are session-only; keyboard layout is saved per user. Notes is a scratchpad and previews at most 2 KiB;
it does not save files or launch binaries. Runtime `.info`/PNG icon overrides,
the previous preferences mockup's unused panels and its old widget API have not
been ported. The desktop uses the bundled Ambient icons instead. Window close
hides the window so its dock button can restore it.

The Web desktop icon opens the first [browser port milestone](../apps/browser/README.md), hosted on the same LVGL task. It renders local and HTTP/HTTPS HTML with upstream NetSurf Hubbub; full CSS/layout remains pending.

Choose **Preferences → Keyboard** for US/Swedish input. See [keymap details](../libraries/keymap/README.md). Font regeneration also generates a small DejaVu Sans Latin supplement from `assets/fonts/DejaVuSans.ttf` for Swedish and accented characters.
