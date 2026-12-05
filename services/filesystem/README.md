# filesystem.service

Exec starts the embedded filesystem module through
[`StartFilesystemService.c`](../StartFilesystemService.c). The service mounts
SpiceFS on the VirtIO block device and formats a blank disk during mount.

`dos.library` sends messages for file and directory operations, range I/O,
moves, and access metadata. The service obtains caller credentials from Exec
and uses them when checking access. The request interface is in
[`filesystem/spice_fs.h`](../../filesystem/spice_fs.h).

See [SpiceFS access permissions](../../filesystem/README.md) for grants,
revocations, and application policy. The [filesystem architecture guide](../../FILESYSTEM.md)
covers catalog growth and metadata, and the [block driver guide](../../devices/virtio.block/README.md)
covers the storage interface.
