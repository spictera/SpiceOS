```
┌────────────────────────────────────────────────────────┬──────────┐
│ Component / Layer                                      │ Status   │
├────────────────────────────────────────────────────────┼──────────┤
│ 1. Operating System & Runtime Foundation (purecap)     │ 100% Done│
│ 2. WebKit Template Framework (WTF)                     │ 100% Done│
│ 3. LLInt / offlineasm Code Generator & Offsets Replay  │ 100% Done│
│ 4. JSC Purecap Type System & Memory Model              │  90% Done│
│ 5. JavaScriptCore (JSC) Engine Compilation             │ Builds   │
│ 6. JSC Native Target Execution & GC Validation         │ Smoke OK │
│ 7. WebCore Software Rendering & Layout                 │ PAL builds│
│ 8. Browser Window & Input Integration into Workbench   │ Pending  │
└────────────────────────────────────────────────────────┴──────────┘
```

### JavaScriptCore archive linked (2026-12-09)

The isolated purecap JSCOnly build now completes all 323 build steps and links
`lib/libJavaScriptCore.a` (2.2 MiB, riscv64 purecap, interpreter-only). The
blocker was `MarkedVector.h`: purecap is `CPU(ADDRESS64)`, so the base class
does not define `StorageType`/`storageType()`, yet the derived constructor path
required it. `purecap-jsc-markedvector-guard.patch` was already correct; the
stale isolated staged source tree simply predates it. Re-staging the overlay
(`make webkit-runtime` output) into the isolated `source/` tree and rebuilding
produced `javascriptcore-retry.log` with zero `error:` lines and a linked
archive.

### JavaScriptCore runtime smoke test (2026-12-10)

A SpiceOS application loaded in CHERI QEMU evaluated a script, ran a synchronous
full collection, read a property from a protected object, and evaluated a
second script. Both application exit paths completed. A subsequent build using
`make test-javascriptcore-spiceos` linked the smoke application against the
rebuilt JavaScriptCore archive. Its CHERI QEMU serial log records the collection
and second evaluation, followed by application startup and exit checks.

### WebCore PAL archive linked (2026-12-10)

`make build-webcore-pal-spiceos WEBKIT_SOURCE=build/webkit-jsc-pinned`
rebuilt WTF from the staged purecap overlay and linked `lib/libPAL.a`.
The ASCII fast path uses an 8-byte scalar word on purecap, so both PAL text
codec translation units compile with the available ASCII masks and byte fillers.
The result is recorded in `build/runtime/newlib-purecap/webkit-pal/report.json`.
WebCore layout, rendering, and Workbench integration remain pending.

### WebCore configuration (2026-12-10)

`make configure-webcore-spiceos WEBKIT_SOURCE=build/webkit-jsc-pinned` stages
WebCore from the pinned revision and configures it with the SpiceOS cross
toolchain in `build/runtime/newlib-purecap/webkit-webcore`. The configuration
disables XSLT for the initial HTML/CSS milestone. Its dependency checks use host
gperf and link target programs against the libraries found in the sysroot.

SpiceOS threads, ICU, host GNU gperf 3.3, and the zlib 1.3.1 compression
link probe passed. Libxml2 2.15.2 compiled to a static archive, but the XML
parsing probe could not link because `_stat` and `dup` are unavailable.
The SQLite 3.46.1 trial archive also compiled. Its in-memory database link
probe still pulled in the Unix VFS and failed on filesystem APIs including
`fsync`, `ftruncate`, and `getcwd`, as well as long-double conversion helpers.
The dependency source packages and trial builds are in
`build/runtime/webcore-sources`. CMake diagnostics are in
`webkit-webcore/webkit-configure.log` under the purecap runtime directory.

### Libxml2 local-file probe (2026-12-10)

The newlib adapter supplies DOS-backed `stat` for file type and size, plus
`dup` aliases that share the same DOS file handle and offset. A loaded CHERI
QEMU application passed the descriptor checks. A second loaded probe linked
libxml2, parsed a local XML file, and completed both application exit paths.
Its serial output is in `build/webcore-libxml2-qemu/serial.log`.

The compiler runtime now supplies the three long-double conversion helpers
used by SQLite. Its Unix VFS still fails to link against the available
filesystem APIs, including `fsync`, `ftruncate`, and `getcwd`. WebCore
layout and rendering remain pending.

### SpiceFS resize and synchronization (2026-12-10)

Newlib `ftruncate` and `fsync` now dispatch through version 7 of `dos.library`.
SpiceFS commits shrinks through the file catalog, zero-fills growth through
the range writer, and synchronizes through the block device flush operation.
The loaded CHERI QEMU test covered shrink, growth across a sector boundary,
zero-filled reads, a preserved seek position, and synchronization on a
read-only descriptor. Its serial log is in `build/webcore-file-sync-qemu`.

The SQLite link probe now resolves both calls. The remaining unresolved
symbols are `utimes`, `access`, `getcwd`, `fchmod`, `mkdir`, `rmdir`, `fchown`,
and `geteuid`. The probe log is in
`build/runtime/webcore-sources/runtime-link-probes.log`.

### SpiceFS directory operations (2026-12-10)

Newlib now exposes `mkdir`, `rmdir`, `chdir`, and `getcwd` through
`dos.library`. Directory creation uses the native SpiceFS ownership and ACL
policy. The loaded CHERI QEMU test covered relative file creation after
`chdir`, absolute paths from `getcwd`, short buffers, and failures when
removing a nonempty directory or treating a regular file as a directory.
Its serial output is in `build/webcore-directory-qemu/serial.log`.

The SQLite link probe now resolves the directory calls. It still reports
`utimes`, `access`, `fchmod`, `fchown`, and `geteuid` as unresolved.

### SQLite for the WebCore sysroot (2026-12-11)

The SpiceOS SQLite 3.46.1 profile uses rollback journals and directory locks.
It probes access through SpiceFS without requesting consent, retains native
directory ownership and ACLs, and keeps SQLite's capability-bearing objects
16-byte aligned. Build and stage the archive from a pristine SQLite source tree
with `python3 tools/build_webcore_sqlite.py --source <sqlite-source>`.

A loaded CHERI QEMU probe committed a row, rejected a second connection while
the first held an exclusive transaction, and checked the row after reopening
the database. The serial log for the staged archive is in
`build/webcore-sqlite-staged-qemu`.
The WebCore configuration uses software graphics and disables XSLT, Little CMS,
and WOFF2 for the initial local HTML/CSS profile.

WebCore CMake configuration and generation passed. The report records 207
compile commands for the main WebCore target. The CSS property and value
keyword generators also ran successfully. WebCore compilation, linking, and
rendering remain pending.
