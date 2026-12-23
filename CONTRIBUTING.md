# Contributing to SpiceOS

Thank you for your interest in contributing to **SpiceOS**! We are building a fast, lightweight, and capability-secure microkernel operating system inspired by classic AmigaOS and MorphOS, powered by RISC-V and CHERI.

Whether you are fixing a bug in the microkernel, building a new `.library`, improving the LVGL-based desktop, or writing documentation, your help is welcome.

---

## Our Core Philosophy

Before diving into the code, please keep the three pillars of SpiceOS in mind:

1. **Pure Capability Security (CHARLITA):** Everything is a capability. Programs start with zero ambient authority. Any new code, service, or filesystem interaction must respect strict CHERI memory bounds and explicit user consent/revocation models rather than relying on traditional POSIX-style inherited permissions.
2. **Lightweight & Modular (Amiga Spirit):** Keep things small, fast, and responsive. Shared functionality belongs in dynamically loaded libraries (e.g., `exec.library`, `dos.library`) with reference counting so they can be cleanly unloaded when no longer in use.
3. **Clean Separation of Concerns:**
   * **CHARLITA:** Microkernel scheduling, capabilities, memory, and arbitration.
   * **DESIRÉE:** Graphics compositor, LVGL UI, and Workbench experience.
   * **ANNICA:** Device drivers (`input.device`, `audio.device`, etc.), I/O, and telemetry.

---

## How Can I Contribute?

* **Reporting Bugs:** Open an issue describing the bug, steps to reproduce it, your QEMU/hardware environment, and any trap exceptions or telemetry logs from ANNICA.
* **Suggesting Features:** Open an issue tagged as an enhancement to discuss new libraries, Workbench features, or CLI tools for SpiceShell before writing large amounts of code.
* **Writing Code & Documentation:** Pick an open issue or submit a Pull Request for bug fixes, device drivers, tests, or documentation (`FILESYSTEM.md`, `WASM.md`, `REALTIME.md`, etc.).

---

## Development Setup

1. **Fork & Clone:** Fork the repository and clone it locally:
   ```bash
   git clone https://github.com/spictera/SpiceOS.git
   cd SpiceOS
   ```
2. **Toolchain:** Ensure you have the CHERI-RISC-V LLVM/Clang toolchain and QEMU with CHERI support installed (refer to the build instructions in `Makefile` and `INSTALLER.md`).
3. **Build & Run:** Test that you can compile the kernel, libraries, and userland tools cleanly using `make` before making changes.

---

## Coding Guidelines

* **Capability Safety First:** Avoid raw pointer arithmetic that violates CHERI provenance. Always narrow capability bounds to the minimum required size before passing pointers across trust boundaries or into libraries.
* **C & Assembly Style:** Follow the existing formatting, naming conventions, and structure found in `kernel.c`, `exec.c`, and `trap_c.c`. Keep assembly (`boot.S`, `trap.S`) well-commented.
* **Library & Device Conventions:**
  * New system libraries should expose clean function entry points via the kernel name server and properly maintain open-count references.
  * New drivers should follow the `.device` model under `devices/`.
* **Keep Commits Focused:** Write clear, descriptive commit messages explaining *why* a change was made, not just *what* changed.

---

## Pull Request Process

1. **Create a Branch:** Always work on a new branch created from `main` (e.g., `fix/spicefs-permissions` or `feat/audio-device-mixer`).
2. **Test Your Changes:** Verify that the system boots cleanly to the Spark kickstart screen and Workbench desktop without unexpected capability traps.
3. **Update Documentation:** If you add a new subsystem, library call, or SpiceShell command, update the relevant `.md` file (`README.md`, `FILESYSTEM.md`, `DESKTOP_SETTINGS.md`, etc.).
4. **Submit the PR:** Open a Pull Request against `main` with a clear summary of your changes and link any related issues.

---
## License & Contributor Agreement
SpiceOS is licensed under the **Apache-2.0 License**. 

By submitting a Pull Request or contribution to this repository, you certify that you have the right to submit the work and you grant **Spictera** (and the project maintainers) a perpetual, worldwide, non-exclusive, irrevocable license to use, modify, distribute, and relicense your contribution under both the Apache-2.0 License and any commercial or alternative licenses used for SpiceOS.

