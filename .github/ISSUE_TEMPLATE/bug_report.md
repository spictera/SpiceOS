---
name: Bug report
about: Create a report to help us improve
title: ''
labels: ''
assignees: ''

---

---
name: Bug report
about: Report a crash, capability trap, or unexpected behavior in SpiceOS
title: '[BUG] '
labels: bug
assignees: ''
---

## Describe the Bug
A clear and concise description of what the bug is.

## Affected Subsystem
Which part of SpiceOS is affected? (Check all that apply)
- [ ] **CHARLITA** (Microkernel, scheduler, capabilities, memory)
- [ ] **DESIRÉE** (Graphics compositor, LVGL UI, Workbench)
- [ ] **ANNICA** (Device drivers: `input.device`, `audio.device`, `virtio.block`, `narative.device`)
- [ ] **SpiceFS** (Filesystem, permissions/grants)
- [ ] **System Libraries** (`exec.library`, `dos.library`, etc.)
- [ ] **SpiceShell / Userland Apps**
- [ ] **Build System / Toolchain**

## Steps to Reproduce
1. Boot SpiceOS using '...'
2. Run command or open '...'
3. Perform action '...'
4. See error / trap exception

## Expected Behavior
A clear description of what you expected to happen.

## Trap Logs / Telemetry / Screenshots
If applicable, paste CHERI capability trap output, register dumps, ANNICA telemetry logs, or screenshots of the Workbench/Spark screen here.

```text
Paste logs or trap output here
```

## Environment
* **Commit / Branch:** [e.g. `main` or commit hash]
* **Target / Emulator:** [e.g. QEMU CHERI-RISC-V, version]
* **Host OS & Toolchain:** [e.g. Ubuntu 24.04, CHERI LLVM/Clang version]

## Additional Context
Add any other context about the problem here.
