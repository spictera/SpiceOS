# ScummVM on SpiceOS

The first target is a native CHERI command-line probe with the Lure engine
linked statically. It uses ScummVM's null backend and a SpiceFS directory
adapter. The build reuses SpiceOS's newlib and libc++ runtime and emits an
Exec-loadable program. The null backend provides command-line detection.
Configuration writes commit the temporary stream through DOS `ReplaceFile`.

Build from the pinned [ScummVM 2.9.1 source archive](https://codeload.github.com/scummvm/scummvm/tar.gz/refs/tags/v2.9.1).
Run the commands from the kernel directory after building the SpiceOS libc++
runtime with `make newlib-cxx`.

```sh
python3 tools/build_scummvm.py build/scummvm/scummvm-2.9.1.tar.gz
```

The output is `build/scummvm/ScummVM`. Run `make scummvm-package` to build
`build/packages/scummvm.spice`. Copy the archive to the SpiceOS volume and
install it from SpiceShell to make `/ScummVM` available:

```text
SPICEPKG INSTALL SYS:scummvm.spice
```

```text
RUN /ScummVM --version
RUN /ScummVM --list-engines
RUN /ScummVM --detect --path=/Lure
```

The QEMU test installs the official English VGA Lure data and its license
on a temporary disk. Supply the official [Lure 1.1 freeware download](https://www.scummvm.org/games/).

```sh
python3 tools/test_scummvm_qemu.py build/scummvm/lure-1.1.zip \
    --qemu build/qemu-low-latency/qemu-system-riscv64xcheri
```

## Launch the game in Workbench

The `--detect` command lists recognized game data. For gameplay, build the
`LureGame` application and create a separate test image.

```sh
make workbench.bin
python3 tools/build_scummvm.py build/scummvm/scummvm-2.9.1.tar.gz --game
python3 tools/test_scummvm_qemu.py build/scummvm/lure-1.1.zip --game \
    --qemu build/qemu-low-latency/qemu-system-riscv64xcheri \
    --output build/scummvm/qemu-lure-playable
```

Double-click `LureGame` in the root drawer. The game expects the official
VGA data and ScummVM's `lure.dat` in `/Lure`, which the test image supplies.
Workbench scales the 320×200 game surface to the window and forwards the
mouse and keyboard. Click the canvas to focus it, then use Escape to skip
the intro. Press **Fullscreen** to fill the display and **Esc** to return
to the window. ScummVM supplies the in-game cursor and sends stereo PCM to
the SpiceOS audio device.

Game saves are unverified. Restart SpiceOS after closing the game to begin
a new session.
