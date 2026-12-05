# SpiceFS access permissions

SpiceFS stores access policy on each file and directory. The metadata
contains the owner ID, group ID, group permission mask, explicit user
grants, application grants and denials, and pending application requests.
The filesystem service takes the caller's user, group, and application IDs
from Exec message credentials. An application cannot select those IDs by
filling in the request payload.

New objects are owned by the creating user and use that caller's group ID.
Their group permission mask starts at zero. The owner can change access
policy on an existing object. The group mask applies to the object's
existing group, so changing the mask does not change the group ID.

## Permission masks

| Shell letter | Bit | Operations |
| --- | ---: | --- |
| `r` | 1 | Read a file, inspect object metadata, or list a directory. Listings also check each child's read permission and omit inaccessible entries. |
| `c` | 2 | Create a file or directory. Checked on the parent directory. |
| `w` | 4 | Update the contents of an existing file. |
| `d` | 8 | Delete a file or remove an empty directory. Checked on the object being removed. |

The permissions combine as a bitmask. For example, `rw` is 5. A move
requires `d` on the source parent and every object being moved, and `c`
on the destination parent. The volume root has no directory entry, so
parent permission checks at the root succeed without consulting an ACL.
Permission checks on named targets still apply.

## How SpiceFS decides

For each requested permission, SpiceFS checks in this order:

1. The object's owner is allowed.
2. A matching application denial refuses access.
3. A matching user grant allows access.
4. A matching nonzero group ID and group permission bit allow access.
5. A matching application grant allows access.

An operation is denied when none of these rules allows it. An application
denial therefore takes precedence over user and group grants for nonowners.
An application running as the object's owner receives the owner's access.

## Grant and revoke from SpiceShell

Run these commands as the object's owner to change its policy:

```text
GRANT SYS:Projects/Notes 1002 rw
REVOKE SYS:Projects/Notes 1002
PROTECT SYS:Projects rc
PROTECT SYS:Projects -
```

- `GRANT` adds or replaces the explicit mask for the given user ID.
- `REVOKE` removes that user's entire explicit entry. A group or application
  grant can still allow access.
- `PROTECT` replaces the object's group mask. In the example, `rc` allows
  members of the directory's group to list it and create children. A mask
  of `-` clears group access.

Use `GRANT <path>` or `SNOOPCAP <path>` to inspect the owner, group, and
existing grants and denials. Inspection requires read access.

## Application grants and denials

The low-level interface uses the authenticated application ID. An application
with a nonzero ID can submit `SPICE_FS_REQUEST_PERMISSIONS` on an existing
object. The service records the requested bits and merges repeated requests
from that application. A pending request gives no access.

SpiceShell exposes user grants and the group mask. To change application
policy, an owner-authorized client can follow this sequence through the
filesystem service:

1. Read the object's policy with `SPICE_FS_GET_METADATA`.
2. Edit the application's permission bits. For a grant, add the selected bits
   to `allowed_applications` and clear those bits from any matching denial.
   For a revocation, remove the bits from the grant. To explicitly deny the
   operation, add them to `deny_applications`. Removing a grant alone can
   leave access available through the user's or group's permissions.
3. Save the updated policy with `SPICE_FS_SET_METADATA`. This replaces the
   policy lists as a whole, including pending requests. Preserve entries
   for other users and applications, and clear the resolved request bits
   when recording a decision.

Each of the four lists holds up to four entries. An application grant or
denial marked `inherit_to_children` is copied into newly created children.
Changing a parent's policy leaves previously created children with their
stored copies. User grants and group masks are local to the object.

Application requests are recorded today. Automatic consent prompts, a
persistent application registry, and a distinct execute permission are
described in the [application consent design](../FILESYSTEM.md#application-consent-design).
An uncached native program load currently reads the executable through DOS.
A program already resident in `program.library` can reuse its cached entry
point.

See [`spice_fs.h`](spice_fs.h) for the request structures and
[the filesystem service guide](../services/filesystem/README.md) for the
service entry point.
