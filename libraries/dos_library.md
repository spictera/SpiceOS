# SpiceShell and dos.library

Open **SpiceShell** from the Workbench desktop, dock, or menu. Type `HELP`
to see the available commands. SpiceShell runs inside Workbench and uses
`dos.library` for files, directories, and access policy. Native programs
are loaded through `program.library`.

## Paths and commands

`SYS:` is the system volume root. A path beginning with `/` is also
absolute. Relative paths start in the current shell's directory. Command
names are case-insensitive. Use single or double quotes around paths
with spaces when a command takes multiple arguments.

```text
CD SYS:docs
PWD
DIR
COPY Notes "Notes Backup"
LIST "Notes Backup"
```

| Command | What it does |
| --- | --- |
| `CD [path]`, `PWD` | Change or print the current directory. |
| `DIR [path]` | List a directory. With no path, list the current directory. |
| `LIST [path]`, `SNOOPCAP path` | Inspect sizes, ownership, and permissions. `LIST` with no path reports entries in the current directory. |
| `TYPE file`, `CAT file` | Display a text preview. |
| `COPY source destination` | Copy one file to a new path. |
| `MOVE source destination`, `RENAME source destination` | Move or rename a file or directory to a new path on SpiceFS. |
| `MKDIR path`, `MD path` | Create a directory. |
| `RMDIR path`, `RD path` | Remove an empty directory. |
| `DELETE file`, `DEL file`, `RM file` | Delete a file. |
| `INFO` | Show the system volume's capacity and free space. |

See the [SpiceFS permissions guide](../filesystem/README.md) for
`GRANT`, `REVOKE`, `PROTECT`, and the rules that govern these operations.

## Running software and scripts

| Command | What it does |
| --- | --- |
| `RUN program [arguments]` | Start a native program as a background job. Bare names are looked up in the current directory, then `/System`, then additional search directories. |
| `WASMRUN file.wasm [arguments]` | Launch a WebAssembly program through Workbench. |
| `EXECUTE script` | Run a text file containing one SpiceShell command per line. Blank lines and lines beginning with `#` or `;` are ignored. |
| `STATUS` | List active shell sessions and native jobs. |
| `BREAK number [C]` | Request interruption of a busy shell session by its `STATUS` number. Scripts check for interruptions between commands. |
| `SPICEPKG INSTALL archive.spice` | Install a native package from the SpiceOS volume. |
| `SPICEPKG UNINSTALL id` | Remove an installed package using its receipt. |

Native jobs currently have no break signal. For packages, see the
[installer guide](../INSTALLER.md).

## Shell sessions and shortcuts

Use `NEWSHELL` to open another session, `ENDCLI` or `EXIT` to close the
current one, and `CLEAR` or `CLS` to clear its display. `ECHO` prints
text, `DATE` shows the clock in UTC, `VERSION` reports the Exec and
Workbench module versions, and `AVAIL` shows free Fast and Chip RAM.

`ASSIGN`, `ALIAS`, and `PATH` list the current session's settings when
used without arguments. To set them:

```text
ASSIGN Docs: SYS:docs
ALIAS here PWD
PATH SYS:docs ADD
DIR Docs:
here
```

Assignments refer to accessible directories. Search directories added
with `PATH` are used for bare names passed to `RUN`. Each shell session
has its own assignments, aliases, and search path.

## Calling DOS from a program

Programs can open `dos.library` through Exec and call the public
interface in [`dos_library.h`](dos_library.h). The library's
`RegisterCommand` and `RunCommand` functions dispatch registered DOS
commands. The interactive built-ins documented above are dispatched by
[Workbench's SpiceShell implementation](../workbench/src/spice_commands.inc).
