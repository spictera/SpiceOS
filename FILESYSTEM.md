# SpiceFS growth and file associations

SpiceFS now grows its catalog instead of imposing a 64-entry ceiling. Format 3
stores two relocatable catalog copies. When the catalog fills, the filesystem
reserves a larger pair, writes and flushes them, then publishes their locations
in the superblock. Existing format 2 images remain readable and upgrade when
catalog growth is needed. The host installer follows the same layout and saves
a `.before-v3-upgrade` backup before converting an existing image.

Path lookup uses an in-memory hash index rebuilt at mount and catalog commit.
Metadata is loaded on demand. Directory enumeration is paged. DOS file and
directory handles, Workbench directory models, and media playlists/file requesters
allocate storage as needed rather than truncating at their previous fixed counts.

The filesystem service offers STAT, READ_RANGE, WRITE_RANGE and LIST_PAGE in
addition to the existing request prefix. DOS reads and writes ranges through a
64 KiB service bounce buffer; this buffer no longer limits file size to 8 MiB.
Sparse extension reads as zero. Whole-file replacement writes a new extent before
publishing its directory entry. The append-only DOS version 3 ReplaceFile entry
allows preferences to replace a saved configuration without an intermediate
empty file. This is not a general journal or a guarantee against every possible
power-loss/device failure during superblock publication.

## File types

Open Preferences → MIME Types. Filter the database by type, extension, or
application. Choose **Add**, or select a row and choose **Edit** to open the MIME
Editor. Enter the MIME type and extension, choose the application to launch on
double-click, and choose **OK** to stage the change. **Remove** and **Restore
defaults** also stage changes. **Save** applies and stores them per user, **Use**
applies them for the current session, and **Cancel** discards pending changes.

The supplied associations are:

| Extension | MIME type | Program |
| --- | --- | --- |
| mod | audio/x-mod | MODPlayer |
| mp3 | audio/mpeg | MP3Player |
| mpg, mpeg, mpe | video/mpeg | VideoPlayer |

Notes is also available as a handler. Extensions are case insensitive. Settings
are saved per authenticated user in `/ENVARC/sys/filetypes-<uid>.prefs` and
reloaded on desktop startup. Invalid mappings and failed saves leave the active
configuration intact. A handler choice associates a filename with a program; the
decoder still validates the contents. The application host exposes MIME and
handler lookup callbacks so player file requesters can recognize custom suffixes.

## Asynchronous drawers

Workbench displays filenames beneath icons instead of creating one list row per
file. Double-clicking opens the selected item; single-clicking selects it. A
priority-2 file task performs directory enumeration, classic `.info`/`.icon`
reads, file previews and program loading. The window/loading shell is presented
before a request is sent to that task. Results carry request generations, so a
cancelled listing cannot repopulate a different drawer. The UI applies up to four
results per cycle and creates only visible icon cells, with one row of overscan.
Discarded directory models are reclaimed incrementally.

Use `tools/test_lvgl_qemu.py --async-drawers` for a disposable 1,024-file fixture:
first-frame ordering, selection/double-click, cancellation, classic `.info`, file
preview, and dragging/resizing during enumeration. `--cursor-busy` now checks
both independent cursor movement and continuing UI progress during an
asynchronous 384-file listing.

## Remaining bounds

This removes the fixed catalog, file-size, handle, directory-list and playlist
ceilings described above; it does not make the format literally unlimited.
Available disk space and RAM still bound growth. The current disk/API format
retains 63-byte paths and four entries per ACL category, 32-bit metadata sector
addresses, and contiguous file extents. Fragmentation can therefore prevent a
large allocation even with enough total free space. Allocation and mount
validation still scan catalog entries; the hash accelerates normal pathname
lookup, not every filesystem operation. Media decoders still load encoded input
into RAM; MOD input also retains its decoder's 32-bit length bound.

Long paths, expandable ACLs and fragmented-file extent chains require a further
on-disk/API revision rather than simply increasing constants.

## Atomic path moves

Version 4 of `dos.library` appends `MovePaths`, backed by
`SPICE_FS_MOVE_BATCH`. A batch renames selected roots and their descendants on
the mounted filesystem without copying file payloads. Preflight checks all
paths, collisions and permissions before committing; moving a directory into
itself or another moving root is rejected. Existing destination objects are
never overwritten. Object IDs, payload extents, ownership and ACLs are retained.
Open DOS handles have their stored paths rebased after a successful move.

Changed metadata is written to fresh sectors and flushed before the catalog
commit. Allocation uses free-extent searches that skip occupied payload ranges,
including large sparse-file extents. Workbench includes native icon sidecars in
the same batch and saves per-directory placement separately in `.wb-icons`.
Cross-volume moves and longer paths require further filesystem work.

The native scale suite also checks grouped file/tree/sidecar moves, open handles,
collision atomicity, descendant permissions, cyclic and overlong destinations,
and persistence on its second boot.

## Test commands

`tools/test_spicefs_capacity.py` exercises installer catalog growth and corruption
handling. `make test-filesystem-scale` exercises native growth, 220 directory
entries, 48 concurrent file handles, 12 concurrent directory handles, sparse I/O
beyond 9 MiB, replacement, and persistence across two boots on disposable images.
`make test-file-associations-host` checks parsing, defaults, custom extensions
and 1000 mappings. `tools/test_lvgl_qemu.py --file-associations` exercises the
Preferences controls, add/update/remove, reboot persistence and associated launch.

## Application consent design

SpiceFS already stores application grants, denials, and pending requests in
each object's metadata. Exec authenticates application IDs on messages. The
registry, managed launch path, and Workbench prompt described here are
proposed interfaces.

### Stable application identity

The runtime application ID is only a task credential: `ExecSetTaskCredentials`
is now callable only by the kernel task, and `ExecAddTaskOnHart` makes children
inherit the creator's `(user, group, application)` triple, so a program loaded
inside the Workbench currently runs as `WORKBENCH_APPLICATION_ID` (1003) and
nothing else. SpiceFS never trusts an application ID from a message payload; it
reads it back from Exec's kernel-captured message credentials.

For an ID to survive a reboot and a reinstall, it must come from storage that
already outlives the executable, not from a per-boot counter:

- SpiceFS assigns every object a 64-bit `object_id` on creation and keeps it
  across a metadata refresh (`install_workbench.py` preserves `object_id` when
  the same path is updated), renames, and reboots. The executable's own
  `object_id` is therefore a natural, verifiable app identity that needs no
  new on-disk format.
- Alternatively keep an explicit registry file (for example
  `/ENVARC/sys/apps.prefs`) with `{ app_id, path, object_id, digest }` rows,
  written once at install and looked up by the launcher on every start. The
  registry is the only writer of those IDs; the launcher verifies the digest
  and sets `NOTIFICATION_MANAGED_BIT | app_id` on the new task with
  `ExecSetTaskCredentials` before starting it.
- Reserve the ID range: 0 is the kernel/idle identity, 1001/100 is the
  Workbench user/group, 1003 the Workbench application. Allocate application
  IDs outside those reserved values and mark a retired ID in the registry
  rather than reusing it, since metadata ACLs persist per `app_id`.
- Run each application in its own task so the ID is per app rather than per
  Workbench; that is the prerequisite that lets SpiceFS's persistent
  `allowed_applications` / `deny_applications` entries match by app.

### Register and launch applications

- Give each registered application a permanent, nonzero 64-bit ID allocated
  by a protected on-disk system registry. Reserve the existing built-in ID
  range and keep retired IDs as tombstones. An ID must never be reassigned to
  another application, since old ACLs may still refer to it.
- Record the package and application keys, verified publisher or local
  approving administrator, display name, entry point, executable digest,
  version, and registration state. One package can register several
  independently launched applications. Paths and digests can change across
  versions while the registered ID stays stable.
- Extend the package manifest with declared entry points and digests. A
  manifest proposes registrations. A trusted installer establishes who is
  authorized to register or update them and binds the entry point to the
  actual executable. Preserve the ID for a verified update under the same
  identity. Require administrator review for unsigned updates or publisher
  changes before carrying old grants forward. Commit the registry change
  with the executable update. Uninstall disables the registration and retires
  the ID. A trusted restore can reactivate the same identity with an explicit
  choice about its previous grants.
- The trusted launcher verifies the installed image and assigns its registered
  application principal through Exec before it runs. Allocate a separate,
  persistent principal ID per registered application and authenticated user
  from the same ID namespace. The filesystem ACL stores this principal in
  its existing application ID field. This prevents a different user's
  instance of the same installed application from inheriting a grant.
  The verified bytes must be the same bytes the loader executes. Keep any
  loader cache scoped to the registration and verified revision. Child
  workers inherit their application's principal. When an application
  launches another, authorize access to the target executable using the
  initiating principal, then start the target with its own principal for
  that user. Registration alone grants no file access.
- Workbench should let an administrator inspect, disable, and retire
  registrations, and review their grants. Runtime task credentials are
  released on task exit. Registry IDs and object ACLs survive a reboot.

### Ask the owner at the filesystem boundary

1. For a managed application, SpiceFS evaluates application policy before
   ordinary owner, user, or group shortcuts. A matching denial refuses the
   requested operation and a matching grant allows it. A missing decision
   queues a prompt for the authorized object owner. Trusted system services
   use a separate execution path. A managed application receives a limited
   identity even when launched by the owner.
2. The prompt describes the application, the object, and the precise access
   requested. Use the existing object for read, update, and delete, the
   parent directory for creation, and the target executable for application
   launch. Represent launch as a distinct operation on the executable so
   reading it as data cannot silently authorize execution. Default to the
   named object. Directory inheritance should require an explicit choice.
3. Queue a consent event to the Workbench service port. SpiceFS returns a
   pending result so its request loop can keep processing messages while the
   prompt is open. DOS or the launcher waits and retries outside the
   filesystem service. Bind prompts to a volume and object ID, authenticated
   application and user IDs, requested operations, and a request ID. Merge
   identical prompts, bound the queue, and refuse a durable denial without
   prompting again. Cancel, logout, timeout, or loss of the UI leaves the
   access denied.
4. Workbench can offer **Allow once**, **Always allow**, and **Always deny**,
   with **Cancel** for dismissal. A one-use grant belongs to the blocked
   operation. Persistent decisions use a dedicated SpiceFS operation that
   authenticates the responder and the owner's authority, revalidates the
   object, updates only the selected app's permission bits, and clears the
   corresponding pending request. A permissions view can revoke a grant or
   clear a denial later. Recheck access on subsequent reads and writes
   through existing handles so revocation applies there too.

### Prerequisites for enforcing consent

The resident program.library loader currently returns kernel-authority code
capabilities, and Workbench can execute those entry points directly. Managed
applications need an isolated execution path with a distinct Exec identity.
Every public launch route must pass through it. Start with one managed
application and exercise file read, directory creation, and application
launch through the same policy. Give existing trusted system components an
explicit migration policy before enabling the new rules.

Older objects with missing or duplicate IDs need an identity migration before
they can receive durable prompts. A rename retains identity. A delete followed
by creation at the same path allocates a new identity. Pair object IDs with
volume identity. SpiceFS currently has four entries per ACL category. Keep
pending prompts in memory, report full ACLs explicitly, and extend the format
before offering more persistent grants per object. Adding a launch permission
also needs an on-disk compatibility plan because older readers validate the
permission mask.
