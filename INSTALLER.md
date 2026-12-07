# SpiceOS packages

## Install from within SpiceOS

Build a native package on the development host and place it on the target
SpiceFS volume. Use `make native-desktop-package` for the desktop bundle or
`python3 tools/pack_native.py stage example.spice` for a custom package.
Both commands use the staging tree described below.

In Workbench, open SpiceShell and run:

```text
SPICEPKG INSTALL SYS:example.spice
SPICEPKG UNINSTALL example
```

The native installer reads and writes through `dos.library` and shows progress
in the shell. Files and directories are owned by the installer account
(SpiceFS owner 1001 and group 100 with Workbench's standard credentials).
The package can specify group permission bits per object. Existing shared
directories retain their policy. File conflicts stop installation. If an
operation fails, the installer tries to remove the entries it created.

The receipt at `SYS:.spice-<id>` records object IDs and file checksums.
Uninstall checks these before removing anything, leaves pre-existing
directories alone, and removes package-created directories only if empty.
Keep other tasks from editing the same paths while install or uninstall is
running. The rollback handles returned errors in the running system.
Recovering from power loss in the middle of a package operation requires
a separate filesystem transaction facility.

The native version is an uncompressed stream with validated paths under
`SYS:`. Use the native builder for the guest and setup kernel. The ZIP
builder and offline image tooling remain available below.

SpiceOS continues to read existing SpiceFS disks and native or ZIP package
archives. Existing packages can still be removed by their original IDs.

## Install applications separately

Build all five native archives with `make app-packages`, or build them
individually.

| Make target | Archive | Contents |
| --- | --- | --- |
| `scummvm-package` | `scummvm.spice` | ScummVM executable |
| `modplayer-package` | `modplayer.spice` | MODPlayer and sample music |
| `mp3player-package` | `mp3player.spice` | MP3Player and sample music |
| `videoplayer-package` | `videoplayer.spice` | VideoPlayer and sample video |
| `narrator-package` | `narrator.spice` | Narrator and eSpeak voice data |

Build the ScummVM executable first using
[the ScummVM build instructions](apps/scummvm/README.md). Provide game data
separately.

The archives are written to `build/packages/`. After copying an archive
to the SpiceFS volume, install it in SpiceShell. For example:

```text
SPICEPKG INSTALL SYS:modplayer.spice
SPICEPKG UNINSTALL modplayer
```

Each application has its own receipt. Older desktop bundles that own
VideoPlayer or Narrator must be uninstalled before installing the split
desktop and application archives. Files placed outside the package manager
also cause a conflict if they occupy a package's destination.

## Initial setup on CHERI QEMU

The initial setup boots from an emulated USB mass-storage device. The
firmware loads the setup kernel from the USB image. SpiceOS then installs
the native desktop package onto the separate VirtIO hard disk, including
the regular kernel at `SYS:Boot/kernel.elf`. On the next boot the same
firmware can load the kernel from SpiceFS with the USB disconnected.

The build uses the upstream U-Boot v2025.10 source tarball, Python 3.12+,
Clang and LLD, the CHERI SDK's LLVM tools, and an objcopy that supports
RISC-V ELF and gap filling (LLVM 21 or GNU RISC-V objcopy). U-Boot host
build tools are also required,
including Bison and Flex. Creating the USB image uses `mkfs.fat` and
`mcopy` from dosfstools and mtools. Set `MTOOLS_MCOPY` if mcopy is outside
your usual PATH.

```sh
test_dir=$(mktemp -d)
truncate -s 64M "$test_dir/target.img"
make installer-firmware installer-usb UBOOT_ARCHIVE=/path/to/u-boot-2025.10.tar.gz
make run-usb-installer DISK_IMAGE="$test_dir/target.img"
```

Setup prints `SpiceOS installer: installation complete` and exits QEMU when
the files are committed. A failed setup exits with an error. After setup
succeeds, boot the installed hard disk in a new VM:

```sh
make run-bootable-disk DISK_IMAGE="$test_dir/target.img"
```

Both firmware boot recipes use two virtual harts. Setup requires an empty
SpiceFS target and will format a blank hard disk. Use a new image path for
the example. The USB is attached read-only and the target disk is writable.

`make installer-usb INSTALLER_PACKAGE=/path/to/example.spice` embeds a
different native package. Include a regular SpiceOS kernel at
`SYS:Boot/kernel.elf` if the resulting disk should boot independently.

## Offline image tooling

A `.spice` is a ZIP containing a `manifest.json` and an `install/SYS:/`
payload tree. `SYS:` maps to the root of the target SpiceFS image. For example,
`install/SYS:/System/narrator` installs as `SYS:System/narrator`. The package
contains files and directories and can be built with Python 3.10+ and its
standard library.

## Build and install the desktop package

```sh
make desktop-package PACKAGE_VERSION=0.1.0
truncate -s 16M new-desktop.img
python3 tools/spice.py install new-desktop.img build/spiceos-desktop.spice
python3 tools/spice.py list new-desktop.img
python3 tools/spice.py uninstall new-desktop.img spiceos-desktop
```

Use a new filename in the `truncate` example. The desktop package contains
Workbench, its preferences directory, default icons, and example documents.
The native desktop archive used by the setup USB also includes
`SYS:Boot/kernel.elf`. Install the application archives separately from
SpiceShell. Set `DESKTOP_PACKAGE` to change the offline desktop archive path.

Run the installer on the host with the guest shut down and the image offline.
Install and uninstall show an entry-based progress bar and commit the image and
its package records together. Existing directories can be shared and keep
their existing ownership and permissions. An existing file or another
package's destination claim stops installation before any changes are
committed. To install a newer version, uninstall the previous version first.

The installer generates an uninstall receipt in `SYS:.spice.json`, so
uninstall needs only the target image and package ID. It removes recorded files
and empty package-created directories once no installed package needs them.
A changed file blocks uninstall and identifies the path. Save that file
elsewhere or restore its original contents before retrying. Unrelated files
and pre-existing directories are preserved.

## Build your own package

Place every file to distribute under the staging tree at its intended
destination. For example:

```text
stage/
  manifest.json
  install/
    SYS:/
      Tools/
        Example
        Example.info
```

```json
{
  "format": 1,
  "id": "example",
  "version": "1.0.0",
  "defaults": {"owner": 1001, "group": 100, "permissions": 15},
  "entries": {
    "SYS:Tools/Example": {"permissions": 1}
  }
}
```

```sh
python3 tools/spice.py pack stage example.spice
python3 tools/spice.py install new-desktop.img example.spice
python3 tools/spice.py uninstall new-desktop.img example
```

The required manifest fields are `format`, `id`, and `version`. IDs use
lowercase letters, digits, dots, underscores, and hyphens, beginning with a
letter or digit. The optional `defaults` apply to new files and directories.
The optional `entries` map overrides those fields for individual
destinations. Empty directories can be included in the staging tree.
The installer also creates missing parent directories.

`owner` and `group` are SpiceFS numeric IDs. `permissions` is the SpiceFS
group permission bitmask. Add read (1), create (2), update (4), and delete (8)
as needed. The built-in defaults are owner 1001, group 100, and all four
group permissions (15). SpiceFS applies the owner's access through its own
filesystem rules.
