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
│ 7. WebCore Software Rendering & Layout                 │ Pending  │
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

The WebCore port starts with its Platform Abstraction Layer. The
`build-webcore-pal-spiceos` target stages PAL from the same pinned revision in
an isolated output tree. WebCore layout, rendering, and Workbench integration
remain pending.
