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
