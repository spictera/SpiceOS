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
│ 7. WebCore Software Rendering & Layout                 │ Smoke OK │
│ 8. Browser Window & Input Integration into Workbench   │ Preview  │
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
The initial local HTML/CSS profile targets software graphics and disables
XSLT, Little CMS, and WOFF2.

WebCore CMake configuration and generation passed. The report records 207
compile commands for the main WebCore target. The CSS property and value
keyword generators also ran successfully. WebCore compilation, linking, and
rendering remain pending.

### WebCore cross-build entry point (2026-12-11)

`make build-webcore-spiceos WEBKIT_SOURCE=build/webkit-jsc-pinned` now
configures WebCore and runs JavaScriptCore's C-loop generation in the same
build tree before compiling the WebCore target. The first run regenerated
`LLIntAssembly.h` from 1,147 purecap offset entries and entered the WebCore
target's dependency build.

The staged WebCore patch keeps the out-of-line `Color` pointer in its own
capability slot and uses WTF's pointer hash for `QualifiedName`. Both headers
passed a CHERI C++ syntax check, including a check for capability alignment
in `Color`. The WebCore prefix compile advanced to `WebCore/ResourceError.h`.
The JSCOnly configuration has no WebCore networking platform to supply that
header. The first local rendering build needs a WebCore platform configuration
that supplies the resource types.

### Local resource types (2026-12-11)

The staged SpiceOS WebCore platform now exports request, response, error,
authentication challenge, and certificate metadata types for local and
synthetic responses. The request and response adapters cross-compiled to
RISC-V objects. WebCore loaded the platform CMake file and exported the
headers through its normal build targets. The four upstream resource and
authentication base implementations and the persistent coders passed
standalone CHERI syntax checks.

The purecap WebCore prefix check advanced to graphics. It requires a backend
that defines `FontPlatformSerializedData`, `PlatformPathPtr`, and
`PlatformImagePtr`. No graphics backend is selected in this profile yet.
Network transport and the Workbench rendering test remain pending.

### FreeType for software text rendering (2026-12-11)

`make build-webcore-freetype` cross-builds bundled FreeType 2.14.3 after
newlib and zlib are staged. It installs the static archive, headers, and
dependency metadata in the purecap sysroot. The build uses target zlib and
FreeType's standard C runtime backend.

A loaded CHERI QEMU application linked the staged archive, opened the bundled
DejaVu Sans font from memory, and rasterized a 24-pixel glyph with nonzero
grayscale coverage. A second probe wrote the same font to SpiceFS, reopened
it with `FT_New_Face`, rasterized the glyph, and removed the fixture. The
probes completed both application exit paths. Evidence is in
`build/webcore-freetype-bounded-qemu/serial.log` and
`build/webcore-freetype-file-qemu/serial.log`.

Bundled HarfBuzz 15.1.0 also built with FreeType enabled and the standalone
subset, raster, vector, and GPU libraries disabled. A loaded CHERI QEMU
application shaped `office` with the FreeType-backed font, verified a
ligature and positive glyph advances, and completed both application exit
paths. The tested archive and headers are staged in the same sysroot.
Static pkg-config resolution found HarfBuzz, FreeType, and zlib there.
Evidence is in `build/webcore-harfbuzz-qemu/serial.log`. The CMake build
and logs are under `build/runtime/newlib-purecap/webcore-harfbuzz-probe`
and `build/runtime/newlib-purecap/webcore-harfbuzz-*.log`, respectively.

The font rasterizer and text shaper are available for the port. WebCore still
needs a graphics backend for paths, images, and painting before it can
render a local page in Workbench.

### Cairo and Pixman for software graphics (2026-12-11)

Cairo 1.18.4 and Pixman 0.46.4 build as static purecap archives and are
staged alongside FreeType in the SpiceOS sysroot. Pixman uses the Exec
pthread adapter for its per-thread cache. Cairo uses its C11 typed pointer
atomics and the Exec pthread adapter. The Cairo patch limits the legacy
integer-width assertion to atomic backends that still require it.

`tools/build_webcore_cairo.py` reproduces the build from the pinned
`cairo_1.18.4.orig.tar.xz` and `pixman_0.46.4.orig.tar.gz` source archives
and verifies their hashes before extraction.

A loaded CHERI QEMU program linked Cairo, Pixman, and FreeType. It filled
a path on an ARGB image surface, painted text from the bundled font, and
checked the resulting pixels. Both application exit paths completed.
The probe passed again with the archives installed by the staging script.
Static pkg-config resolution also found the staged dependencies. Evidence
is in `build/webcore-cairo-staged-qemu/serial.log`.

The CPU drawing libraries are staged. WebCore's Cairo/FreeType source
selection still needs the Fontconfig and HarfBuzz ICU dependencies declared
by its upstream FreeType platform file. A Workbench page has yet to render
through WebCore.

### Font discovery and HarfBuzz ICU (2026-12-11)

Newlib now exposes task-owned directory streams backed by `dos.library`.
The CHERI QEMU application test opened a SpiceFS directory, checked the
entry type and name, reached end of stream, and closed the handle. It also
checked errors for a missing path and a regular file. Evidence is in
`build/webcore-dirent-qemu/serial.log`.

Fontconfig 2.17.1 built with FreeType and the staged libxml2 parser. Its
SpiceOS profile scans fonts into memory and skips persistent cache writes.
The loaded probe installed DejaVu Sans into a SpiceFS directory, discovered
it through that directory, and matched it by family name. Evidence is in
`build/webcore-fontconfig-qemu/serial.log`.

The staged HarfBuzz ICU bridge links against ICU 78.3. A loaded probe verified
Arabic script classification and shaped a FreeType-backed ligature. Evidence
is in `build/webcore-hb-icu-qemu/serial.log`.

Cairo staging now enables its Fontconfig API when the target Fontconfig
package is installed. A loaded CHERI QEMU probe matched a SpiceFS font,
created the Cairo face from that pattern, and checked the painted pixels.
Evidence is in `build/webcore-cairo-fontconfig-qemu/serial.log`.

WebCore CMake selects Cairo, FreeType, and HarfBuzz when their target
libraries are staged and Cairo's Fontconfig API links. The WebCore prefix
and `FontPlatformDataFreeType.cpp` passed CHERI C++ syntax checks with
those backends enabled.
`HTMLDocumentParser.cpp` reached a WTF `CompactVariant` assertion when a
CSS style value contained a capability-bearing `UniqueRef` in 64-bit
storage. The full archive and Workbench rendering test remain pending.

### Purecap variant storage and style layout (2026-12-12)

WTF's purecap `CompactVariant` uses typed variant storage with a separate
discriminator. A targeted cross-compile produced a CHERI RISC-V object for
`HTMLDocumentParser.cpp` with that representation.

The WebCore size-budget patch applies cleanly to the pinned source.
Purecap `RuleAndSelector` and `RuleFeature` use natural capability alignment.
The media-query and selector size guards account for the expanded layout.
`RuleFeature.cpp` passed a focused CHERI C++ syntax check.

The WebKit runtime test now expects the loaded test task's 256 KiB stack.
The loaded QEMU application passed capability copy, move, swap, and
owned-value destruction checks for `CompactVariant` and completed both
exit paths. Evidence is in `build/webcore-compact-variant-loaded-qemu/serial.log`.
The broader runner still waits for kernel-stress markers absent from the
test kernel's serial output. Linking the full WebCore archive and rendering
a Workbench page remain pending.

### DOM platform headers (2026-12-12)

The full WebCore target configured with Cairo, FreeType, and HarfBuzz and
regenerated JavaScriptCore's C-loop assembly. Focused CHERI syntax checks
passed for `StyleComputedStyle.cpp` and `GraphicsContextCairo.cpp`.

The SpiceOS header patch selects the ref-counted accessibility wrapper
storage and limits the mesh-gradient control-value view to its Cocoa
consumer. Cairo's CPU renderer continues to use the mesh patches directly.

The purecap document policy check requires a JavaScript callee before
consulting its wrapper world. Service worker client groups now use
`UniqueRef` storage, so rehashing moves a reference instead of the full
client group. This brings each entry within WTF's existing size limit.

Focused CHERI syntax checks passed for `Document.cpp` and `SWServer.cpp`.
The original full build was interrupted to stage the fixes. The updated
full build was started with logs in `build/webcore-full-dom-platform.log`
and `build/runtime/newlib-purecap/webkit-webcore/webcore-build.log`.

### DOM setter return values (2026-12-12)

The full cross-build reached `JSDOMWindow.cpp` and stopped in its generated
DOM setter instantiations. Both shared setter paths now raise the existing
TypeError when requested and return `false` for an invalid receiver.
The setter result uses the C++ `bool` contract with purecap's typed
`EncodedJSValue` representation.

The normal CMake object target rebuilt `JSDOMWindow.cpp`, and the produced
ELF object reports the RISC-V CHERI ABI and capability mode. The full
WebCore target resumed in the same build tree, linked
`libJavaScriptCore.a`, and compiled multiple WebCore Modules translation
units. It stopped at `Modules/fetch/IPAddressSpace.cpp` because the shared
`DNS.h` requires `netinet/in.h`, which the SpiceOS newlib sysroot lacks.
The SpiceOS `arpa/inet.h` compatibility header also provides no address
types or `inet_pton`. The port needs IPv4 and IPv6 address handling that
preserves WebCore's address-space classification and URL address checks.
The WebCore archive and browser runtime remain unverified. Build log:
`build/webcore-full-dom-setters.log`.

### IP address literals (2026-12-12)

WebCore now uses fixed-size network-order address buffers on SpiceOS to
parse IPv4 and IPv6 literals without the POSIX socket headers. A host
comparison against `inet_pton` matched on 150,000 generated inputs and
additional edge cases, including compressed and IPv4-mapped IPv6.
`DNS.cpp` also compiled separately to a RISC-V CHERI capability-mode
object using the WebCore target's compiler flags.

The focused unified build reached `DNSResolveQueue.cpp`, which still
needs a SpiceOS platform implementation. The existing networking service
exposes `NET_OP_RESOLVE` for IPv4 hostname lookups. The focused build log
is `build/webcore-ip-address-objects.log`.

### DNS resolver queue (2026-12-12)

WebCore's SpiceOS DNS queue now sends IPv4 hostname requests through
`network.library` on a worker queue and delivers results on the main
thread. IPv4 and IPv6 literals are handled locally. Cancellation completes
the callback immediately and discards any later reply. The service protocol
currently returns only IPv4 addresses for hostname lookups.

CMake built the C bridge, the C++ backend, and the unified object containing
`DNSResolveQueue.cpp`. A relocatable RISC-V CHERI link resolved the backend's
C bridge symbol. The full WebCore build resumed with output in
`build/webcore-full-dns-queue.log`. Live DNS behavior and the final WebCore
archive remain unverified.

### IndexedDB hash tables (2026-12-13)

The full build passed the DNS queue and stopped at IndexedDB's transaction
result map. Its 208-byte entries exceeded WTF's 150-byte limit on purecap.
The transaction patch stores each result behind a `UniqueRef` and preserves
completion order.

The server database map also exceeded the limit at 176 bytes because the
database identifier was stored inline. The revised patch owns the identifier
through a `UniqueRef` and hashes and compares its contents. A lookup reuses
the existing database, and a new database is allocated only on insertion.

Both IndexedDB unified objects passed the focused CHERI build. The full
WebCore build resumed in `build/webcore-full-idb.log`. The WebCore archive
and IndexedDB runtime behavior remain unverified.

### Network byte order (2026-12-13)

The full build passed IndexedDB and stopped at `PushMessageCrypto.cpp`
because the SpiceOS SDK lacks `ntohs`. The Push API now reads the two-byte
padding length directly in network order. WOFF conversion also depended on
the socket byte-order functions and now uses the C++ endian utilities for
16-bit and 32-bit font fields.

Both unified objects compiled for CHERI. Host checks covered padding
boundaries and compared the WOFF conversions with the socket functions.
The full build resumed in `build/webcore-full-byte-order.log`. The WebCore
archive and browser runtime remain unverified.

### Web Locks registry (2026-12-13)

The build tree had picked up an older IndexedDB server header. The active
source and generated header now match the corrected map, and its CHERI
object is current.

The Web Locks registry now owns its session and origin keys indirectly
to fit the purecap hash entry budget. The map retains its weak registry
references and compares both parts of each key. Client cleanup still
copies the keys before invoking callbacks that may modify the map.

The unified object containing `WebLockRegistry.cpp` passed the CHERI build.
The full build resumed in `build/webcore-full-web-locks.log`. Web Locks
runtime behavior and the final WebCore archive remain unverified.

### Web Crypto and platform compile checks (2026-12-13)

The full build passed the Web Locks registry and reached Web Crypto. The
SpiceOS sysroot has no WebCore backend for the EC and RSA key types. The
OpenSSL 3.5.10 source archive matched the published SHA-256 checksum and
configured for the target. The first compile stopped at the missing
`syslog.h`. A retry uses OpenSSL's existing `NO_SYSLOG` path, with logs
under `build/runtime/newlib-purecap/openssl`. The library still needs
target link and entropy checks before WebCore can use it.

A keep-going build also exposed missing SpiceOS shared-memory support and
two independent compile failures. The timer layout checks now account for
the purecap capability tuple. Audio noise generation seeds its existing
PRNG with WTF's random-number API. Both files compiled as RISC-V CHERI
objects using WebCore's compiler flags.

The keep-going log is `build/webcore-full-keep-going.log`. The WebCore
archive and browser runtime remain unverified.

### In-process shared memory (2026-12-13)

WebCore's SpiceOS shared-memory handles now retain their backing allocation
in process. Read-only views strip CHERI write permissions. A copy-on-write
request makes a private copy immediately. The backend has no cross-process
handle transport. Blob data stays in memory on SpiceOS, where WTF cannot
create writable file mappings.

The shared-memory implementation and the Blob registry unified object
compiled in CHERI capability mode. The focused SharedBuffer, SharedTimebase, and ShareableBitmap consumer
objects also compiled, and the keep-going build resumed. Their logs are `build/webcore-shared-memory-consumers.log`
and `build/webcore-full-shared-memory.log`.

The OpenSSL build progressed past the console UI and stopped at `lstat`.
It is retrying with `no-posix-io`. Web Crypto and image decoding still
block the complete WebCore build. Runtime behavior remains unverified.

### Image codecs and OpenSSL staging (2026-12-13)

The keep-going build passed shared-memory consumers and stopped in the
image and Web Crypto objects. The target sysroot now contains libpng 1.6.59,
libjpeg-turbo 3.2.1, and libwebp 1.6.0. Their sources matched the pinned
checksums, and a CHERI executable linked against all three libraries.
Cairo was rebuilt with PNG output. WebCore now includes its upstream image
decoders, with AVIF and JPEG XL selected only when their libraries are found.

OpenSSL 3.5.10 built after disabling the Linux AF_ALG engine. The SpiceOS
patch uses the Exec entropy adapter, newlib's aligned allocator, and
disables OpenSSL environment overrides where POSIX credential queries are
unavailable. The target link probe resolved RNG and EC key generation.
WebCore and PAL now select the upstream OpenSSL implementations.

The staging tools are `tools/build_webcore_image_codecs.py` and
`tools/build_webcore_openssl.py`. Configuration passed and the focused
build is in `build/webcore-codecs-crypto-objects.log`. The crypto and image
runtime checks and final WebCore archive remain unverified.

### HEVC parameter storage (2026-12-13)

The image build reached the HEVC utilities in the same unified source as
the image decoder. The HEVC sequence parameter map stored 192-byte entries,
exceeding WTF's 150-byte limit on purecap. It now stores each parsed sequence
parameter set behind an owning pointer and retains the existing numeric
lookup key and replacement behavior.

The patch applied cleanly to the pinned source. Focused CHERI syntax checks
passed for the unified graphics source, the scalable image decoder, PNG,
JPEG, WebP, OpenSSL RSA keys, and PAL's OpenSSL digest. Earlier focused
objects also compiled for Cairo image output
and the first Web Crypto unified source. The CMake build continues through
the configuration-triggered dependency rebuild in
`build/webcore-codecs-crypto-objects.log`. The WebCore archive and runtime
remain unverified.

### Codec and crypto runtime probe (2026-12-13)

CMake built the three focused WebCore objects for image decoding, Cairo
image output, and Web Crypto. The full WebCore build resumed in
`build/webcore-full-codecs-crypto.log`.

A loaded SpiceOS application in CHERI QEMU decoded PNG, JPEG, and WebP
fixtures and checked their dimensions or pixel output. In the same run,
OpenSSL generated random bytes, created a P-256 key, signed a message with
SHA-256, and verified the signature. The loaded-application harness passed,
including startup and cleanup. The probe exercised the target libraries
directly. The final WebCore archive and browser-level integration remain
unverified.

Evidence is in
`build/runtime/newlib-purecap/webcore-dependency-runtime/qemu/result.json`
and its companion `serial.log`.

### Shared memory runtime probe (2026-12-13)

A loaded application in CHERI QEMU exercised WebCore's SpiceOS shared-memory
backend. The probe checked zero-filled allocation, a read-only view with
write permission removed, rejection of a writable mapping from a read-only
handle, and isolation of a private copy. The read-only view remained usable
after the original writer was released. The loaded-application harness passed.

Evidence is in
`build/runtime/newlib-purecap/webcore-shared-memory-runtime/qemu/result.json`.
The full WebCore target is still rebuilding dependencies after the codec and
OpenSSL configuration changes. Its log is `build/webcore-full-codecs-crypto.log`.

### DNS bridge runtime probe (2026-12-13)

A loaded application in CHERI QEMU checked WebCore's IPv4 and IPv6 literal
parsing, loopback and unspecified addresses, and IPv4 prefix comparison.
A WTF worker then resolved a numeric IPv4 address through the SpiceOS
networking service and verified the reply bytes. The loaded-application
harness passed. Hostname resolution and the asynchronous WebCore queue
remain unverified.

Evidence is in
`build/runtime/newlib-purecap/webcore-dns-runtime/qemu/result.json`.
The running full build has compiled the new crypto and image codec objects
and reached WebCore's generated sources.

### Source restaging and precompiled headers (2026-12-13)

A restage briefly exposed pristine `QualifiedName.h` and `Color.h` to the
running build. Seven objects failed because Clang's precompiled header had
been built from the patched versions. The keep-going build continued after
the patched files were restored.

The staging tool now applies WebCore patches in a separate directory and
publishes the finished files. It keeps identical files in place and updates
the timestamps of changed files so Ninja can rebuild their dependents.
Two isolated staging passes verified that an unchanged header retained its
inode and timestamp and a deliberately changed header was restored.
The check is in `build/webcore-repeat-stage-check.log`. The current build
continues in `build/webcore-full-codecs-crypto.log`. The affected objects
still need a clean retry before the archive can link.

### Restored source and Cairo link check (2026-12-13)

The keep-going build linked JavaScriptCore and PAL. An incomplete restage
had left WebCore without its Web Locks, timer, audio, and shared-memory
fixes. The missing Web Locks patch was restored, the complete patched
tree was staged in isolation, and the active sources were repaired.

A fresh CMake configure exposed an incomplete static Cairo link interface.
Cairo built with PNG support now links through `PNG::PNG` in the
Cairo/Fontconfig probe. The repeated target link check passed, and the
codec-enabled WebCore retry uses `build/webcore-full-cairo-png.log`.
The final archive and browser integration remain unverified.

### WebCore archive and HTML parser smoke (2026-12-13)

The codec-enabled CHERI build completed and produced `lib/libWebCore.a`
with 259 members. The required IndexedDB server patch was restored to
keep isolated staging reproducible.

A loaded SpiceOS application in CHERI QEMU parsed a signed HTML integer,
rejected invalid input, and decoded the named entity `amp`. The app linked
the generated entity table from the WebCore archive and three separately
compiled parser objects. The loaded-application harness passed.

The upstream static CMake target provides the DOM and rendering objects
separately. Ninja 1.13.2 segfaulted while planning the selected companion
objects, so the smoke probe compiled the three parser sources directly with
WebCore's target flags. The DOM and rendering companion build and full-page
rendering remain unverified.

Evidence is in
`build/runtime/newlib-purecap/webcore-archive-smoke/qemu/result.json`
and `probe.map`. The archive build log is `build/webcore-full-cairo-png.log`.

### WebCore companion build (2026-12-13)

Ninja dry runs succeeded for `WebCoreDOMAndRendering`, `WebCoreStyle`,
`WebCoreJSBindings`, and `WebCoreInspector`. The previous planning crash
did not recur. The normal `--build-webcore` command now includes these
companion targets alongside the static archive.

The DOM and rendering target started compiling its precompiled header.
Its active log is `build/webcore-dom-rendering.log`. Completion of the
companion targets and full-page rendering are still pending.

### Cairo PNG output smoke (2026-12-13)

A loaded CHERI QEMU application painted a red Cairo surface, wrapped it in
a WebCore `NativeImage`, and encoded it through WebCore's PNG output path.
The probe decoded the PNG and verified its dimensions and RGBA pixel. The
loaded-application harness passed. Evidence is in
`build/runtime/newlib-purecap/webcore-cairo-image-smoke/qemu/result.json`.

The DOM and rendering companion build passed its precompiled header and
reached the unified DOM sources. Its log is `build/webcore-dom-rendering.log`.
Page layout and rendering through the browser remain unverified.

### WebCore image decoder runtime probe (2026-12-13)

A loaded CHERI QEMU application linked the WebCore and JavaScriptCore
archives and decoded PNG, JPEG, and WebP files through
`WebCore::NativeImage`. It verified the dimensions and sampled a pixel
from each resulting Cairo surface. The loaded-application harness passed.

Evidence is in
`build/runtime/newlib-purecap/webcore-image-decoder-smoke/qemu/result.json`.
The DOM companion build is still compiling unified DOM sources in
`build/webcore-dom-rendering.log`. Full-page rendering remains unverified.
### Full WebCore archive built (2026-12-13)

The full WebCore target finished all 591 objects. The IndexedDB result map
fix held, and a stale `.ninja_deps` file that crashed ninja was removed.

The build then stopped at the crypto key sources: `PlatformRSAKeyContainer`
and `PlatformECKeyContainer` were undefined because no crypto backend was
selected for SPICEOS. The OpenSSL 3 sysroot library was already linked and
checked, but WebCore never received the backend's source list. The platform
adapter now includes `platform/OpenSSL.cmake` whenever `USE_OPENSSL` is on,
which adds the OpenSSL crypto key implementations and registers the
`PlatformRSAKeyContainer` and `PlatformECKeyContainer` types. The staged
toolchain was refreshed and `USE_OPENSSL` remained on.

After the refresh the whole target built clean: `libWebCore.a`,
`libJavaScriptCore.a`, `libWTF.a`, `libPAL.a`, and `libbmalloc.a` now exist
in the build's `lib` directory. The evidence report
`build/runtime/newlib-purecap/webkit-webcore/report.json` passes.

Linking a browser application against these archives and running it under
CHERI QEMU remain unverified.

### DOM companion compile fixes (2026-12-13)

The first complete DOM and rendering compile pass reached all 180 build
steps and reported six failed objects. The SpiceOS patches now use
JavaScriptCore's managed stack walker for source URL lookup and the canvas
quirk. The Node layout check models the capability-sized rare-data tuple.

The text manipulation and keyboard timing tables store large values
indirectly. The CORS preflight cache stores its session, origin, and URL
key indirectly and still hashes and compares all three fields by value.
The patches applied to the pinned source. The CORS preflight cache passed
a focused CHERI syntax check, and the DOM and rendering precompiled header
rebuilt successfully. Heavy host swapping prompted a retry of the six
affected objects at one compiler job in `build/webcore-six-dom-objects.log`.
Earlier compiler jobs survived interruption and were stopped to free
memory for the serial retry. `ScriptExecutionContext.cpp` also passed a
focused CHERI syntax check. The object retry and full companion build
remain pending.

### PAL digest runtime and DOM retry (2026-12-13)

A loaded CHERI QEMU application linked the PAL and OpenSSL archives,
hashed `abc` in two chunks through `PAL::Crypto::CryptoDigest`, and matched
the expected SHA-256 digest. The loaded-application harness passed. Evidence
is in `build/runtime/newlib-purecap/webcore-pal-digest-smoke/qemu/result.json`.

`Quirks.cpp` passed a focused CHERI syntax check. The serial DOM retry
compiled its precompiled header and is building the six affected unified
objects. The full companion build and page rendering remain unverified.

### Companion parser smoke and document link (2026-12-13)

The CHERI QEMU HTML parser smoke passed again using the normal
`WebCoreDOMAndRendering` objects and the generated entity table in the
WebCore archive. Evidence is in
`build/runtime/newlib-purecap/webcore-companion-html-smoke/qemu/result.json`.

A separate probe that creates an `HTMLDocument` and checks its parsed
element compiled. Linking it with the currently available objects exposed
unbuilt WebCore companion symbols and JavaScriptCore bytecode and LLInt
symbols. The normal `--build-webcore` command now also builds the upstream
`JavaScriptCoreJIT` object target, which supplies those interpreter
companion objects even with JIT execution disabled.

The serial DOM retry compiled the Node, ScriptExecutionContext, and text
manipulation objects. The remaining retry, document link, and full-page
rendering are pending.

### DOM retry passed (2026-12-13)

All six corrected DOM and rendering objects compiled in the normal CHERI
build. The remaining companion targets are building with two jobs in
`build/webcore-all-companions.log`.

The document probe is now reproducible through
`tools/link_webcore_document_smoke.py`. Its compile-only check passed, and
its link check correctly reported the missing JavaScriptCore companion
objects. The complete executable link and QEMU document check are pending.

### Companion bindings and style retry (2026-12-14)

The 414-step companion build reported 12 failed objects across JavaScript
bindings, style, and the inspector. The SpiceOS runtime overlay now
registers the managed JavaScriptCore call-frame macro patch. The WebCore
overlay uses managed stack traversal for caller-global lookup and
inspector callbacks, and structured cloning takes its encoded-value type
from JavaScriptCore.

The WebCore configure command disables WebGL for both C++ and IDL.
The binding generator now tracks the configured feature list so that
changing it also invalidates existing bindings. After regeneration, both
canvas `getContext()` bindings used the configured GPU, bitmap, and
2D canvas types. Configure and generation logs are in
`build/webcore-feature-dependency-configure.log` and
`build/webcore-feature-dependency-bindings.log`.

The style patches model the purecap calculation and table-border sizes
and use capability-aware storage in the rule data layout check. The
segmented font cache and CSS anchor positioning map now own large values
indirectly while keeping their existing keys. Exact patch checks passed.
All 12 previously failing object targets compiled in the two-job retry.
Evidence is in `build/webcore-companion-retry.log`.

### Canvas binding compile and standalone document probe (2026-12-14)

The targeted retry rebuilt the precompiled headers for WebCore's bindings,
style, and inspector targets. The unified objects containing the regenerated
HTML and offscreen canvas bindings compiled successfully, along with the
object containing the generated Element bindings.

The document smoke driver now compiles the configured WebCore prefix
header from source. It can compile the probe while the main WebCore
precompiled header still reflects earlier JavaScriptCore headers. The
updated probe compiled and reached a diagnostic link with the available
companion objects. The link reported unresolved platform symbols,
including TLS, filesystem operations, the render theme, and pasteboard.
Evidence is in
`build/runtime/newlib-purecap/webcore-document-partial-link/link.log`.

The CHERI PAL archive rebuilt with WebKit's generic sound implementation
and exports `PAL::systemBeep()`. This implementation is silent on SpiceOS.
The document relink resolved that symbol. Build evidence is in
`build/webcore-pal-sound-build.log`.

The standalone driver attempted a link with the complete companion object
set and reached unresolved SpiceOS platform symbols. The link still needs
TLS, filesystem, network resource handling, system font lookup, audio,
render theme, and pasteboard support. Evidence is in
`build/runtime/newlib-purecap/webcore-document-driver/link.log`. The
loaded-document QEMU smoke is blocked on this link.

### SpiceOS filesystem paths and render theme (2026-12-14)

The WTF overlay now supplies the filesystem operations needed by the
document link. It uses SpiceOS libc for existence checks and directory
creation and handles absolute and relative POSIX paths when joining paths
or finding a parent. The loaded application uses POSIX paths through
newlib. Shell volume names such as `SYS:` are outside that API. A loaded
CHERI QEMU probe linked the rebuilt WTF archive and passed path joining,
parent lookup, nested directory creation, file existence, and deletion.
Evidence is in
`build/runtime/newlib-purecap/webcore-document-platform-objects/qemu-final/result.json`.

The WebCore overlay now provides the render-theme singleton through
WebCore's default theme behavior. A focused CHERI compile verified the
theme symbol, and the normal WebCore style object and WTF archive rebuilt.
The document relink resolved the four added filesystem symbols and the
render-theme singleton. LLD reported 91 distinct unresolved symbols,
including directory enumeration and metadata, alongside the other
platform dependencies. The document image and its QEMU smoke are still
blocked. Evidence is in `build/webcore-document-platform-objects.log` and
`build/runtime/newlib-purecap/webcore-document-platform-relink/link.log`.

### Directory enumeration and metadata (2026-12-14)

The SpiceOS WTF overlay now supplies the eight remaining filesystem
symbols reported by the document link. It joins multiple path components,
extracts basenames, recognizes dot-prefixed names, and uses the SpiceOS
directory stream and stat APIs to enumerate and classify entries.
SpiceFS exposes neither symbolic links nor modification timestamps.
The two type queries therefore use the same lookup, and the timestamp
query returns an unavailable result.

The rebuilt CHERI WTF archive passed a loaded QEMU probe covering path
operations, file and directory classification, directory enumeration,
missing entries, and unavailable modification timestamps. Evidence is in
`build/runtime/newlib-purecap/webcore-document-directory-smoke/qemu/result.json`.

The document relink resolved all eight filesystem symbols. LLD reported
82 distinct undefined symbols, including pasteboard, accessibility,
audio, and TLS, plus the loader size assertion. The document image and its QEMU smoke
remain blocked. Link evidence is in
`build/runtime/newlib-purecap/webcore-document-directory-relink/link.log`.

### Generic platform defaults and document image size (2026-12-14)

The SpiceOS source lists now include WebKit's monotonic PAL clock,
non-Mac kill ring fallback, and hyphenation fallback. The focused CHERI
QEMU probe exercised clock start and stop, the empty kill ring fallback,
and disabled automatic hyphenation. Results are in
`build/runtime/newlib-purecap/webcore-document-defaults-smoke/qemu/result.json`.
A diagnostic relink with the rebuilt PAL archive and the compiled
hyphenation object resolved all eight associated symbols and left 74
distinct undefined symbols.

The link map also measures a 129.47 MiB application memory span against
the 64 MiB image limit enforced by the linker script and loader. LLD's
safe identical-code folding reduced the diagnostic span to 125.47 MiB.
The original map attributes about 31.57 MiB of read-only data to ICU's
embedded data package. Text accounts for 68.42 MiB and capability
relocations for 13.12 MiB. The loader limit and release flags are
unchanged. Evidence is in
`build/runtime/newlib-purecap/webcore-document-size-analysis/`.
The full document QEMU smoke remains blocked on symbols and image size.

### External ICU data size experiment (2026-12-14)

A standalone CHERI application linked ICU's upstream stub data object,
read the pinned ICU 78 data package from SpiceFS, and registered it with
`udata_setCommonData()`. The loaded QEMU probe verified Swedish collation
with the separately installed package using the descriptor read API.
Evidence is in
`build/runtime/newlib-purecap/webcore-icu-external-smoke/qemu-direct-read/result.json`.

A diagnostic document relink substituting the stub for the embedded ICU
archive reduced the mapped application span from 129.47 MiB to 97.60 MiB.
Adding safe identical-code folding reduced it to 93.85 MiB. Both
configurations still exceed the 64 MiB loader limit and report 74
undefined symbols. The external package is still read into memory at
runtime. The browser build still uses embedded ICU data.
Diagnostics are in
`build/runtime/newlib-purecap/webcore-document-size-analysis/`.

A size-optimized compile of the generated `UnifiedSource-JSBindings-11.cpp`
sample reduced the object text reported by `llvm-size` from 1,010,211 to
728,644 bytes, a 28% decrease compared with the existing release object.
Substituting that object in the external-ICU link with safe code folding
reduced the mapped span by 0.25 MiB, to 93.60 MiB. This measures a single
translation unit. The production compiler flags are unchanged.

### ICU locale and system appearance (2026-12-14)

The SpiceOS WebCore source list now builds WebKit's ICU locale
implementation. The appearance overlay adds the generic theme singleton
and a fallback for CSS system fonts using WebKit's standard family,
16 CSS pixels, and normal weight. The fallback uses a single set of
defaults until SpiceOS exposes system font preferences to WebCore.

The ICU locale object compiled for CHERI and exports `Locale::create()`.
The targeted build logs are
`build/webcore-document-appearance-build.log` and
`build/webcore-document-theme-font-build.log`.

The generic theme and font objects also compiled, and the diagnostic
document relink resolved all four locale and appearance symbols. LLD
still reports 70 distinct undefined symbols and the loader size assertion.
The document QEMU smoke remains blocked. Link evidence is in
`build/runtime/newlib-purecap/webcore-document-size-analysis/system-appearance.log`.

Two loaded CHERI QEMU probes passed. They verified French decimal
formatting and the generic theme singleton and its preference defaults.
The CSS system font fallback was compile- and link-checked. QEMU evidence
is in `build/runtime/newlib-purecap/webcore-document-locale-smoke/qemu/result.json`
and `build/runtime/newlib-purecap/webcore-document-appearance-smoke/qemu/result.json`.

### Local file MIME types (2026-12-14)

The SpiceOS WebCore overlay maps common local file extensions to MIME
types and provides reverse lookup from type to preferred extension or
all known extensions. The lookup is ASCII case-insensitive, and WebCore
uses its standard binary MIME type for unknown paths. SpiceOS has no
application plug-in MIME handlers.

The CHERI WebCore object exports all four registry methods. The
diagnostic document relink resolved both previously missing MIME symbols.
LLD still reports 68 distinct undefined symbols and the loader size
assertion. Evidence is in `build/webcore-document-mime-build.log` and
`build/runtime/newlib-purecap/webcore-document-size-analysis/local-mime.log`.

A loaded CHERI QEMU probe passed for case-insensitive extension and
type lookup, JPEG aliases, unknown path handling, and plug-in rejection.
Evidence is in
`build/runtime/newlib-purecap/webcore-document-mime-smoke/qemu/result.json`.

### Keyboard modifier state (2026-12-14)

The SpiceOS WebCore overlay enables the shared keyboard modifier getter.
It reads the state supplied through WebCore's existing modifier setter.
Before the input client supplies state, the getter returns an empty set.
This change supplies the WebCore endpoint for modifier state.

A loaded CHERI QEMU probe passed for the empty initial state, modifier
replacement and clearing, and Caps Lock tracking. The diagnostic relink
resolved the getter, leaving 67 distinct undefined symbols and the
loader size assertion. Evidence is in
`build/runtime/newlib-purecap/webcore-document-keyboard-smoke/qemu/result.json`
and `build/runtime/newlib-purecap/webcore-document-size-analysis/keyboard-state.log`.

### Scrollbar theme (2026-12-14)

The SpiceOS WebCore overlay provides a non-overlay scrollbar theme using
WebCore's composite scrollbar layout, hit testing, and painting hooks.
The theme reserves 12 CSS pixels for normal scrollbars and eight for thin
scrollbars. Hidden scrollbars reserve no space. It uses CSS track and
thumb colors where supplied, with light and dark defaults.

The CHERI build compiled the theme, and the diagnostic document relink
resolved `ScrollbarTheme::nativeTheme()`. LLD still reports 66 distinct
undefined symbols and the loader size assertion. Evidence is in
`build/webcore-document-scrollbar-build.log` and
`build/runtime/newlib-purecap/webcore-document-size-analysis/scrollbar-theme.log`.

A loaded CHERI QEMU probe passed for theme selection, normal and thin
widths, hidden scrollbars, and non-overlay behavior. It did not exercise
pixel output or pointer interaction. Evidence is in
`build/runtime/newlib-purecap/webcore-document-scrollbar-smoke/qemu/result.json`.

### Display geometry and color (2026-12-14)

The SpiceOS WebCore screen adapter queries the active framebuffer dimensions
through `display.library`. It returns empty bounds when the display service
has no framebuffer. The service exposes scanout dimensions, so WebCore uses
the same bounds for the screen and available screen area.

The adapter reports sRGB and 24 color bits at eight bits per component,
matching SpiceOS's XRGB8888 display format.

Both CHERI display adapter objects compiled. The diagnostic document
relink resolved all eight screen symbols and reports 58 distinct
undefined symbols plus the loader size assertion. Evidence is in
`build/webcore-document-screen-build.log` and
`build/runtime/newlib-purecap/webcore-document-size-analysis/screen-properties.log`.

A loaded CHERI QEMU probe verified the active 1280 × 800 display bounds,
available bounds, color depth, and sRGB properties. Evidence is in
`build/runtime/newlib-purecap/webcore-document-screen-smoke/qemu/result.json`.

### Embedded WebCore compatibility rules (2026-12-14)

The SpiceOS WebCore build now embeds the pinned `QuirkTable.json` in a
generated C++ source. CMake tracks the JSON as a configure input. The
generated payload matched all 67,919 source bytes, and the CHERI object
compiled. A loaded QEMU probe parsed the embedded file with WebCore's
quirk parser and verified a nonempty rule set without parse errors.
Evidence is in
`build/runtime/newlib-purecap/webcore-document-quirks-smoke/qemu/result.json`.

The targeted rebuild restored the missing JavaScriptCore archive member
`UnifiedSource-runtime-31.cpp.obj`. A full diagnostic document relink
then confirmed that `loadQuirkTableJSON()` resolved and reported 57
distinct undefined symbols plus the 64 MiB image limit. Evidence is in
`build/webcore-document-quirks-jsc-recovery.log` and
`build/runtime/newlib-purecap/webcore-document-size-analysis/embedded-quirks.log`.

### Animation timing destructors (2026-12-14)

The purecap WebCore overlay defines the step and spring timing function
destructors out of line. The CHERI platform object exports the complete,
deleting, and base destructor variants required by the style code. The
existing easing calculations are shared with the other ports.

The diagnostic link against the existing style consumer resolved both
timing destructor names. It now reports 55 distinct undefined symbols
and the 64 MiB image limit. Evidence is in
`build/runtime/newlib-purecap/webcore-document-size-analysis/timing-destructors-link-check.log`.

A loaded CHERI QEMU probe passed for step boundaries, spring progression,
cloning, and destruction through the base timing-function type. Evidence
is in `build/runtime/newlib-purecap/webcore-document-timing-smoke/qemu/result.json`.
The style consumer rebuild completed. Evidence is in
`build/webcore-document-timing-build.log`.

### Corner geometry and ELF thread-local storage (2026-12-14)

The CHERI compiler asserted while generating code for a reduced
`-femulated-tls` probe. The SpiceOS WebCore overlay bypasses the two
thread-local superellipse caches and computes their values directly.
The affected graphics object rebuilt without a reference to
`__tls_get_addr`. The conversion trades cache reuse for repeated
calculation on SpiceOS. Evidence is in
`build/webcore-document-corner-tls-build.log`.

The diagnostic relink reports eleven fewer references to
`__tls_get_addr`. The remaining references include Inspector and
JavaScript bindings. The link still reports 55 distinct undefined symbols
and the 64 MiB image limit. Evidence is in
`build/runtime/newlib-purecap/webcore-document-size-analysis/corner-shape-tls.log`.

A loaded CHERI QEMU probe passed for convex and concave contours,
including their bounds and interior containment. Evidence is in
`build/runtime/newlib-purecap/webcore-document-corners-smoke/qemu/result.json`.

### Script scope thread storage (2026-12-14)

WebCore's script-disallowed scope counter now uses WTF's thread-specific
storage on SpiceOS. The storage key is initialized once, and each
thread retains its own counter for nested scopes. Inspector, JavaScript
bindings, style, and DOM objects use this counter. The existing build
has 31 consumer objects that still reference its old ELF TLS symbol and
need recompilation before the document link can verify the migration.

A focused loaded CHERI QEMU probe compiled the staged counter definition
with the WebCore header and passed main-thread and worker isolation,
nested scopes, and restoration when scopes ended. The normal DOM
producer rebuild is in `build/webcore-document-script-scope-build.log`.
Focused QEMU evidence is in
`build/runtime/newlib-purecap/webcore-document-script-scope-focused/qemu/result.json`.

The normal DOM object compiled and exports `ScriptDisallowedScope::count()`.
A second loaded CHERI QEMU probe linked that object and passed the same
nested-scope and thread-isolation checks. Evidence is in
`build/runtime/newlib-purecap/webcore-document-script-scope-smoke/qemu/result.json`.

A scan of the available compiler objects found 24 references at object
granularity to `__tls_get_addr`. The corresponding TLS relocations all
named the old script-scope counter. The linked dependency archives had
no undefined `__tls_get_addr` reference. This gives a concrete relink
check once the 31 consumers finish rebuilding. The inventory and build
logs are `build/webcore-elf-tls-objects.txt` and
`build/webcore-document-script-scope-consumers.log`.

During the consumer rebuild, symbol inspection confirmed 14 of the 31
targeted objects call the new `ScriptDisallowedScope::count()` API.
The other 17 still carry the old TLS symbol. The full relink remains
queued after the rebuild.

### Web Audio configuration (2026-12-14)

The SpiceOS WebCore configure command now disables Web Audio while the
port lacks its audio destination and FFT backend. A separate CHERI
configure confirmed that both the C++ macro and the IDL feature list
disable it. Focused compiles of `AudioBus.cpp` and `FFTFrame.cpp` emitted
no Web Audio symbols under that configuration. Evidence is in
`build/runtime/newlib-purecap/webcore-no-webaudio-configure/`.

The running script-scope consumer rebuild uses its original feature
configuration. Its queued diagnostic relink will verify the TLS migration.
The Web Audio setting still needs a complete build and link verification.

### Script-scope TLS relink (2026-12-14)

All 31 rebuilt consumers call `ScriptDisallowedScope::count()`. The
diagnostic document relink resolved `__tls_get_addr` and reports 54
distinct undefined symbols. The mapped image still exceeds 64 MiB.
Evidence is in
`build/runtime/newlib-purecap/webcore-document-size-analysis/script-scope-tls.log`.

The isolated Web Audio-disabled build also completed WebCore binding
generation. A full compile and relink in that configuration are pending.

### Web Audio-disabled build preparation (2026-12-14)

All 15 generated DOM window declarations and uses for the audio-context
constructors were checked for `ENABLE(WEB_AUDIO)` guards. The isolated
configuration sets that macro to zero.

The regular build rejected a stale overlay report. Refreshing it against
the existing WebKit checkout found local changes in `StackVisitor.h`.
The previous generated overlay was backed up and restored after that
attempt. A clean sparse checkout of the pinned WebKit revision is in
progress, followed by the overlay refresh and isolated build. Logs are
`build/webcore-no-webaudio-sparse-checkout.log`,
`build/webcore-no-webaudio-runtime-refresh.log`, and
`build/webcore-no-webaudio-full.log`.

### WebCore document link and text clipboard (2026-12-15)

The isolated Web Audio-disabled build passed, including WebCore compilation.
The document link reported 44 distinct undefined symbols, down from 54.
The report is in
`build/runtime/newlib-purecap/webkit-webcore-no-webaudio/report.json`.

Added SpiceOS accessibility hooks that retain WebCore's default inclusion
rules without native wrappers or platform notifications. The editor uses a
process-local plain-text clipboard shared by successive pasteboard handles.
Workbench clipboard integration, rich formats and font transfer remain open.
The document smoke test checks cross-handle text reads, HTML filtering and
clearing before parsing markup.

Both port sources and the updated smoke test compiled with the isolated
purecap WebCore flags. The focused link uses the port objects directly.
A fresh staged archive build and QEMU execution are still pending.

The focused link leaves four undefined symbols across ResourceHandle load
deferral, PublicSuffixStore suffix and domain lookup, and GraphicsLayer
creation. The mapped image is about 128 MiB against a 64 MiB loader limit.
See `build/document-no-audio/test-link.log` and
`build/document-no-audio/focused.map`.

### WebCore document diagnostic ELF (2026-12-15)

The focused document link now resolves all four remaining symbols. The
SpiceOS graphics layer forwards invalidation to its client and honors a
supplied factory. It does not implement a compositor. ResourceHandle uses
the shared failure timer deferral code with no native transport to pause.

PublicSuffixStore uses ICANN and private rules from Debian publicsuffix
20260129.1928-1. To refresh, run `python3 tools/generate_webcore_suffixes.py
/path/to/public_suffix_list.dat` with Python idna installed and save stdout
as `apps/browser/webkit/port/resources/SpiceOSSuffixRules.h`. The C++20
host test in `tools/test_webcore_suffixes.cpp` passed, including wildcard,
exception, private, unknown and punycode cases.

The production script still rejects the image. A separate diagnostic
script omitted only the image-size assertion and linked the five platform
objects directly with the Web Audio-disabled archives and updated smoke
test. See `build/document-no-audio/diagnostic.elf`, `diagnostic.map` and
`platform-link.log`. The span is about 128.1 MiB, including 67.5 MiB of
text and 12.9 MiB of capability relocations. The ELF places the header
at 0x20000, so verify alignment against the loader before execution.
The 64 MiB limit is unchanged. A staged archive rebuild and a loaded
document test remain pending.

### Loaded WebCore DOM smoke passed (2026-12-15)

Both NewlibTest and NewlibReturn passed in CHERI QEMU with 1 GiB RAM.
Each launch initialized WebCore's main thread and DOM names, verified
plain-text clipboard sharing and clearing, created a detached HTMLDocument,
parsed markup, found the probe element by ID and verified decoded text.
Startup and exit checks passed. Evidence is in
`build/document-no-audio/qemu2/{serial.log,result.json}`.

The focused link used five separately compiled port objects with the
Web Audio-disabled archives. Safe identical-code folding brought the
mapped span to 130,318,816 bytes (124.3 MiB). The test kernel accepts a
128 MiB image at link address 0x20000. The header now takes its address
from the linker, which checks its placement. Host validation passed for
all 331,252 relocations. The ordinary loader still uses 0x10000 and
64 MiB, accepts the normal newlib test and rejects this oversized probe.

For a fresh staged archive run, use `make test-webcore-document-spiceos`
with WEBKIT_SOURCE set to the pinned checkout and WEBKIT_WEBCORE_OUTPUT
set to the desired build directory. This combined target has only been
dry-run. The detached document test does not exercise layout, painting,
network loading or Workbench browser integration.

### WebCore frame layout and offscreen Cairo paint passed (2026-12-15)

Both CHERI QEMU launches created a Page and LocalFrameView, loaded inline
HTML through DocumentWriter, decoded the DOM text and laid out a 50%-wide
box at x=12 in a 160×100 viewport. The test checked the 80×32 geometry
and five ARGB32 pixels across its blue interior and white surroundings.
Both exit paths passed. Evidence is in
`build/document-no-audio/qemu5/{serial.log,result.json}`.

Page initialization uses the pinned TestWebKitAPI platform strategies
for this offline test only. The first CSS run trapped in
RuleFeatureSet::collectFeatures on a capability store at 0x80b55848.
The port now retains natural alignment for RuleAndSelector and RuleFeature
on purecap. The existing four-byte packing is preserved on other targets.

The focused link used the previous port objects plus rebuilt style units
3 and 7 with the new header. The standalone script's compile-only path
passed and the patch applied with zero fuzz in a dry run. The updated
`make test-webcore-document-spiceos` target requires layout and paint
markers. A fresh full archive rebuild remains unverified. This test
does not display pixels in Workbench or exercise visible text, live
network loading or input.

### SpiceNet WebCore preview in Workbench (2026-12-15)

The focused CHERI QEMU test passed both application launches and the
browser display checks in one boot. WebCore used the repository's DejaVu
Sans font, laid out a text label and a five-bar chart, and painted a
320×180 opaque Cairo frame. Explicit thread-global cleanup after page
destruction resolved an assertion during newlib thread teardown.

The probe writes the verified 230,400-byte frame to /WebCore.argb on
SpiceFS. In SpiceNet, enter `about:webkit` to read it. Reload reads the
file again. The preview is a snapshot and cannot receive DOM input.
Ordinary URLs continue to use the existing browser engine. The file is
created on the test disk only when the probe runs.

The `--webcore-preview` QEMU option installs the font, opens SpiceNet
through the dock, navigates via keyboard, checks text and colors in the
guest screenshot, and exercises Reload, Back and Forward. Evidence is
in `build/document-no-audio/qemu10/{result.json,serial.log,webcore.ppm}`.
The run used a rebuilt Workbench and the focused WebCore link from the
previous milestone. A clean archive rebuild is still unverified.

### Live HTML, scripts, stylesheets and navigation (2026-12-16)

The live session now accepts ordinary fetched HTML in a bounded 32 KiB buffer,
sets the resolved document URL as the WebCore base URL, and enables scripts.
External classic `<script src>` resources and `<link>` stylesheets are resolved
against the page URL and prefetched through the existing browser worker. The
first stylesheet and script are inlined before WebCore performs layout and paint.
Relative and absolute anchor targets resolve through the existing HTTP/HTTPS
fetch path. Workbench and the WebCore document probe rebuild successfully.

The live preview automation verifies DOM, CSS layout, Cairo paint, scrolling,
reload, back, forward and details navigation. The standalone Newlib application
still reaches a cleanup timeout in the kernel context watchdog after the preview
checks; this is recorded as a teardown residual, not as a successful full
preview close marker.

External image resources are not yet part of the live WebCore transport.
The current implementation leaves native `ResourceHandle` subresource loading
pending rather than duplicating decoded pixels into a second frame buffer.

### Live frame allocation (2026-12-16)

The live WebCore preview no longer copies the 480×320 session pixel buffer into
a second heap allocation. `pending_preview` is now metadata-only, and LVGL's
image descriptor points directly to `session->pixels` while WebCore owns the
published frame. Offline `/WebCore.argb` previews retain their existing embedded
pixel allocation. This removes the 614 KB live-frame duplicate and avoids one
full-frame `memcpy` per paint.

Ordinary HTML remains capped at 32 KiB, scripts and stylesheets use bounded
prefetch buffers, and the native `ResourceHandle` subresource transport remains
the next integration step. The in-process resource prefetch is intentionally
bounded and does not claim to implement WebCore's full network strategy.

### Native subresource strategy probe (2026-12-16)

The offline WebCore platform strategy now creates `SubresourceLoader` instances
through `SubresourceLoader::create()` and starts them immediately, replacing the
previous test-only empty `loadResource()` stub. This is the first in-process
native scheduling bridge for CSS, scripts and images. The archive rebuild passes
and the production SpiceOS port now defines the ResourceHandle destructor,
start/cancel, deferral, synchronous-load and credential-storage methods. A
probe relink initially exposed the missing vtable and `start()` symbols and
confirmed this boundary; the same relink now needs to verify that no other
ResourceHandle members remain unresolved. The probe application source also
contained one stray unmatched `#endif`, which was removed.

No ResourceHandle callback transport or runtime subresource result is claimed
until the clean probe relinks and loads successfully.

The document relink now passes and produces `webcore-document.bin`. The SpiceOS
ResourceHandle port resolves the destructor/vtable, start/cancel, synchronous
load and authentication callback symbols. `start()` now delivers an in-memory
HTTP 200 `ResourceResponse` through `didReceiveResponseAsync()`, then calls
`didFinishLoading()` with empty network metrics. This verifies the response and
completion callback ABI without delivering a payload.

The test `LoaderStrategy` creates and starts `SubresourceLoader` instances. The
probe now covers callback scheduling and termination. Live payload bytes,
networking.service integration, buffer delivery and live CSS/image loading remain
the next implementation step.

### Network payload transport (2026-12-16)

The production SpiceOS ResourceHandle port now calls `spiceOSFetchURL()` for
subresources. This path reuses `network.library` and the existing HTTP/TLS,
redirect, gzip and MIME code already used by SpiceNet. The fetched heap block is
copied into WebCore's `SharedBuffer` before `spiceOSFetchFree()` releases the
network block, avoiding an ownership lifetime bug.

The callback delivery sequence is response, shared payload data, finish metrics,
or ResourceHandle error. Synchronous loads append the fetched bytes to the
caller-owned Vector. This closes the network-byte bridge but still requires a
runtime fixture to prove response, payload and completion callbacks together.

### Live HTTP subresource payload bridge (2026-12-16)

`ResourceHandle::start()` now calls `spiceOSFetchURL()` synchronously through
`network.library`, copies the returned HTTP payload into a WebCore
`SharedBuffer`, and delivers response plus payload plus finish callbacks. Fetch
failure returns `ResourceError` to the subresource loader. Synchronous XHR-style
loads copy fetched bytes into the caller-owned `Vector<uint8_t>`. The MIME type,
status and 45-second fetch deadline come from the existing SpiceOS HTTP transport.

The WebCore archive, document probe and final `webcore-document.bin` relink pass
with this bridge. It is not yet confirmed at runtime over loopback HTTP, and the
standalone app should be given a disposable subresource fixture before this is
claimed as live CSS/image loading.

### HTTP payload verification in CHERI QEMU (2026-12-17)

The loopback fixture passed with the no-Web-Audio WebCore build and the
test kernel. Run `make test-webcore-http-spiceos` to serve a gzip-compressed
stylesheet (140,028 bytes decoded) and a 49,363-byte PNG through QEMU's host
gateway. Both responses force buffer growth. The stylesheet also exercises
growth of the compressed input buffer.

The probe delays the response completion handler until the native fetch
buffer has been freed. It verifies callback order, HTTP status, MIME type,
decoded length and checksum for each resource. This first stage tests ResourceHandle
directly.

### Document subresource painting in CHERI QEMU (2026-12-17)

The second stage of `make test-webcore-http-spiceos` runs the session's page
renderer with an HTTP document URL and inline HTML. WebCore resolves relative
`<link rel="stylesheet">` and `<img>` URLs and fetches both resources again.
The Cairo frame must contain the stylesheet background at (160, 160) and the
first decoded PNG pixel at (0, 0). The loopback run produced the expected
ARGB values `ff2468ac` and `ffda651b`.

The build stages a patched copy of the test loader strategy under WebCore
so the upstream Tools symlink stays untouched. The strategy hands the loader
to CachedResource before starting the synchronous SpiceOS request. This
fixture supplies the HTML locally and does not exercise top-level navigation,
JavaScript execution or asynchronous network scheduling.

### Direct HTTP document loading (2026-12-17)

With a live WebCore session, SpiceNet submits HTTP(S) addresses as
`WC_NAVIGATE`. The renderer fetches the main document synchronously through
`ResourceHandle` and passes UTF-8 HTML to the document writer. The final
response URL after redirects becomes the document base and the address
committed to history after painting. The existing `WC_LOAD` command still
supports inline pages. Without a live session the browser uses its existing
fetch worker.

The updated `test-webcore-http-spiceos` fixture passed in CHERI QEMU. The
server redirected `/start` to `/page/index.html`. The document places both
relative resource references beyond 32 KiB. Requests for `/page/style.css`
and `/page/image.png` and the two expected Cairo pixels verified the base
URL and document length. The test covers HTTP on loopback. HTTPS, streaming
parsing and external JavaScript remain unverified on this path.

The live Workbench preview test also passed with the rebuilt SpiceNet binary.
It enters the HTTP URL through the address bar, checks the redirected URL
reported by SpiceNet, verifies the CSS background and PNG in a QEMU screen
capture, and ends the session through `about:webkit/stop`.

### External JavaScript and button interaction (2026-12-17)

Iteration 1. The native HTTP path accepted CSS and images but omitted
JavaScript MIME types. The live hit tester also handled only anchors. The
next check uses an external classic script to change a button's background
and register a click handler, then checks the Cairo pixels before and after
activation.

Iteration 2. WebCore rebuilt with classic JavaScript MIME handling. The
session now dispatches a DOM click on a hit-tested button and repaints the
existing frame without committing navigation. The HTTP probe checks the
script's initial green background and the click handler's orange background.
The Workbench test also checks these colors in screen captures. Guest
verification is pending.

Iteration 3. The first QEMU probe rendered the fallback gray button
(`ff555555`) and made no script request. WebCore's empty client configuration
sets every frame sandbox flag, so the script setting alone had no effect.
For directly fetched documents the renderer now removes only the Scripts
restriction. The opaque origin and other sandbox restrictions remain in
effect. Inline preview pages continue to run without scripts.

Iteration 4. Both tests now request `/page/toggle.js` and the server returns
HTTP 200. The button still paints gray. Added document-title checkpoints to
distinguish script execution from resource delivery, plus parser and pending
stylesheet diagnostics.

Iteration 5. The inline script set the title, the document finished parsing,
and stylesheets were ready. The external script still produced no visible
change. The next probe isolates DOM lookup, style assignment and listener
registration with separate checkpoints and reports JavaScript exceptions.

Iteration 6. The title still read `inline`, so none of the external script's
checkpoints or its exception handler ran. Built a temporary instrumented
ScriptController in the build directory to trace the source passed to
JavaScriptCore without changing the shipped WebCore objects.

Iteration 7. The trace confirmed that WebCore passed the full script to
JavaScriptCore. The purecap interpreter returned UnsupportedOpcode (status 3)
at bytecode offset 4. General event listener registration remains unverified
and this script fails. The revised test separates two capabilities. A simple
external assignment sets the body class using JSC's literal path. A native
checkbox click then changes CSS through the checked state. This does not
exercise a JavaScript event handler.

Iteration 8. The uninstrumented CHERI QEMU HTTP test passed. The inline
script changed the document title, and the downloaded script assigned
`document.body.className`. The resulting CSS painted the checkbox green
(`ff17b890`). Native activation changed its checked state and repainted the
same pixel orange (`ffef6a35`). The guest also passed the existing redirect,
CSS, PNG and application cleanup checks. Evidence is in
`build/webcore-network/qemu14/serial.log`.

Iteration 9. The live SpiceNet test passed in CHERI QEMU. Workbench displayed
the script-styled checkbox, accepted a mouse click and repainted the same
control in place. History, link hit testing, scrolling, HTTP navigation and
session shutdown also passed. See `build/webcore-network/qemu15/network.ppm`
and `clicked.ppm`. The outstanding JavaScript task is identifying and
implementing the unsupported purecap opcode from iteration 7 before claiming
support for the original listener script.

### Purecap interpreter dispatch (2026-12-17)

Iteration 10. The current error reports an offset and numeric status without
the opcode. The next probe records the generated instruction sequence for
the listener and a minimal DOM expression, using an isolated compiler overlay
so the working checkbox fixture and installed runtime stay unchanged.

Iteration 11. Added named unsupported-opcode diagnostics to the JSC entry
patch, including wide instruction prefixes and stream bounds checks. The
first trace launch hit the guest task cleanup watchdog before the second
application reached the test. Retrying with the same watchdog and fixture.

Iteration 12. The retry completed. The listener and DOM expression traces
both stop at `op_resolve_scope` at offset 4 after `op_enter` and `op_mov`.
The next instructions read the binding and named properties. The listener
also requires calls and function creation. The opcode-name patch compiled.
See `build/webcore-network/qemu17/serial.log`.

Iteration 13. The diagnostic build now reports the name and offset directly
in the JavaScript exception. Added managed dispatch for scope resolution,
binding reads and named property reads and writes. The first compile exposed
a difference between the pinned upstream frame and the purecap overlay.
Using the overlay's calleeValueForEntry accessor and generated bytecode
definitions for the next build. The new DOM test copies the document title
to the body class, requiring a runtime property read.

Iteration 14. Both instrumented and uninstrumented interpreter builds
compiled and linked. The property-access patch applied without fuzz and
reproduced the compiled header byte for byte. Both host C-loop tests
passed. The HTTP fixture now copies the title set by the inline script to
the body class in the external script, forcing JSC to read a live property.
Guest verification is pending.

Iteration 15. The instrumented CHERI QEMU test passed. The external
assignment executed op_resolve_scope, op_get_from_scope, op_get_by_id and
op_put_by_id before returning normally. The listener with a local variable
advanced from offset 4 to op_call at offset 36. The smaller chained call
stopped at op_call at offset 29. String concatenation stopped at op_add
with UnsupportedValueType. These extra trace cases are diagnostic failures,
separate from the passing DOM assignment and native checkbox repaint.
Evidence is in `build/webcore-network/qemu19/serial.log`.

Iteration 16. The uninstrumented HTTP regression passed in QEMU (qemu20),
including the title-to-class assignment and checkbox repaint. The next
diagnostic build passes a managed callee frame to same-realm native functions
for op_call. It rejects bound functions, Wasm targets and JavaScript-defined
functions. The fixture now probes getElementById before assigning the class.

Iteration 17. The native call trace in qemu21 passed getElementById and
the title-to-class assignment. The chained listener reached op_new_func_exp
at offset 45. The version declaring a variable reached op_put_to_scope at
offset 43. The next test uses the chained form to isolate creation of the
callback and invocation through the DOM event system.

Iteration 18. The live Workbench test passed with getElementById in the
external script (qemu22). Added function-expression creation using the
linked CodeBlock and lexical scope, and conversion of the callback's this
value. The next fixture requires both the native checked state and a CSS
class set by an external click handler. A checked control alone cannot
satisfy that pixel check.

Iteration 19. The chained external listener passed in qemu23. The trace
shows op_new_func_exp, registration through op_call, then a separate
callback frame executing op_to_this and op_put_by_id before the orange
repaint. The next variant stores the control in a global var, which
requires op_put_to_scope.

Iteration 20. The uninstrumented Workbench test passed with the chained
click listener. The screenshots in `build/webcore-network/qemu24` show the
script-dependent repaint. Added a narrow op_put_to_scope path for global
bindings. Lexical initialization and closure writes remain outside this
path. The next guest run exercises a global var followed by registration
through the stored element.

Iteration 21. The global var test stopped at op_put_to_scope (offset 103).
JSC marks the first assignment to the global var as initialization. The
first implementation rejected that flag even for a resolved global object.
The corrected path passes the initialization flag to JSC's PutPropertySlot
while continuing to reject stores to lexical and closure environments.

Iteration 22. The corrected global var test passed in qemu27. The trace
shows op_put_to_scope, a later binding read, listener registration and
execution of the callback on click. The earlier qemu26 UI test with the
rejected initialization correctly failed its orange-pixel assertion.
The corrected uninstrumented Workbench test is running.

Iteration 23. The final uninstrumented Workbench test passed in CHERI
QEMU. SpiceNet loaded the redirected page and its external script, stored
the checkbox in a global var, registered a click listener and repainted
the control from green to orange after mouse input. The orange rule
requires both the native checked state and the class assigned by the
callback. History, scrolling, hit testing and shutdown passed too. See
`build/webcore-network/qemu28/{network.ppm,clicked.ppm,result.json}`.

Validation used a targeted interpreter rebuild against the existing
no-Web-Audio WebCore build. A full rebuild from a clean source tree was
not run. The tested path covers same-realm native DOM calls and a simple
DOM-dispatched function expression. General JavaScript-to-JavaScript calls,
writes to captured bindings and string concatenation remain incomplete.

### JavaScript string concatenation (2026-12-17)

Iteration 24. The previous trace stopped on op_add when its inputs were
strings. The managed dispatch only converted primitive numeric operands.
The new probe will require concatenation during page load and again in a
click callback, including a numeric suffix. JSC also emits op_strcat for
multi-part expressions, which needs a checked range of managed locals.

Iteration 25. The tracing interpreter compiled and linked. The fixture
now requires a page class made from the document title and a click class
made from the control ID and the number 7. Both colors depend on the exact
concatenation result. The next build applies the LLIntCLoop header patches
in repository order against the pinned source.

Iteration 26. Replaying the pinned LLIntCLoop.h patches exposed an ordering
problem. The typed entry patch depended on the interpreter entry that was
scheduled later. Moved the typed entry after that dependency and refreshed
the interpreter patch context for JSObjectInlines.h. All five header patches
now apply with zero fuzz. The uninstrumented build uses this staged header.

Iteration 27. All 118 runtime patches applied in order to a temporary
extraction of the pinned Git blobs. The resulting LLIntCLoop.h matched the
header used for the uninstrumented interpreter build. This verifies patch
staging, not a full clean WebKit rebuild. The targeted interpreter compiled.

Iteration 28. Both host C-loop tests passed. The first QEMU run (qemu29)
passed the initial DOM and Cairo checks but the guest task cleanup watchdog
expired during the second application startup, before any HTTP request.
Retrying the same trace with the original watchdog.

Iteration 29. The retry (qemu30) again hit the 300-second guest watchdog
before the HTTP test. The next Workbench and trace runs use a disposable
test kernel with the guest cleanup deadline extended to 900 seconds and
the host deadline to 960 seconds. No repository timeout or test assertion
was changed.

Iteration 30. The uninstrumented Workbench test passed with the extended
test watchdog (qemu31). The page-load expression produced the CSS class
`page-inline`. Clicking the control produced `clicked-toggle-7` and the
expected orange pixels. History, link hit testing, scrolling, redirected
HTTP navigation and shutdown passed. Screenshots are in
`build/webcore-network/qemu31/network.ppm` and `clicked.ppm`.

Iteration 31. The HTTP trace passed with the extended test watchdog.
`build/webcore-network/qemu32/serial.log` shows op_add at offset 61
during load and two op_to_primitive instructions followed by a four-part
op_strcat at offset 27 in the click callback. The expected pixels and
application cleanup checks passed. The fixture did not emit op_to_string,
so its standalone execution remains unverified. These runs used targeted
interpreter rebuilds. The default 300-second watchdog expired before the
HTTP phase on both earlier attempts.

### Nested JavaScript calls and closures (2026-12-18)

Iteration 32. The managed dispatcher already supports child frames and a
shared instruction budget, but VM entry only supplies native calls. The
next probe prepares a same-realm JavaScript function and keeps its constants,
jump targets and exception table alive for the lifetime of the child frame.

Iteration 33. The nested-call implementation compiled and linked. The
staged LLIntCLoop header now factors out CodeBlock linking for both top-level
and child frames. The HTTP trace tests a helper returning the CSS class,
then a function that returns a listener capturing a prefix.

Iteration 34. Added lexical environment allocation and captured binding
stores with scope-slot bounds checking and JSC write barriers. The first
compile used a header path absent from the exported private headers.
The retry uses the runtime's internal include path.

Iteration 35. The internal lexical environment header resolved the build
failure. The uninstrumented application linked. The compiler also reported
CHERI provenance warnings in upstream InferredValue.h. The guest test must
verify that a captured argument survives the factory frame returning.

Iteration 36. The initial call-only build in qemu33 returned the correct
page class from a nested function. The factory reached the then-unsupported
op_create_lexical_environment. The error incorrectly named op_mov because
it decoded the child offset against the caller's bytecode. The next change
carries the decoded opcode with the failure as frames unwind. All 119
runtime patches applied to the pinned source extraction.

Iteration 37. The diagnostic change compiled and linked in the targeted
WebCore build. Added a managed frame regression where the child needs
op_strcat without a concatenation callback. The result must identify
op_strcat at offset zero even though the caller starts with op_mov.

Iteration 38. Both CHERI QEMU runs passed with the nested call and
closure fixture. Workbench qemu34 navigated over HTTP, clicked the checkbox
and repainted. The qemu35 trace recorded the helper's green pixel
(ff17b890), then the listener read its captured prefix after the factory
returned and passed the checkbox repaint check. Both used targeted JSC
rebuilds against the existing no-Web-Audio WebCore and a test kernel
with an extended cleanup watchdog. These runs precede the diagnostic
change. The updated frame regression cross-compiled with the current
slice mapped into the runtime overlay but has not run in the guest.
Both host C-loop indexing tests passed.

Iteration 39. Extended the frame regression to exercise both the static
resolver and WebCore's dynamic prepare path. It checks the child opcode
and offset, then verifies a successful prepared call. The runtime QEMU
target now requires a dedicated serial marker for these checks.

Iteration 40. Recompiled the CHERI frame test with the current C-loop
header and linked it with the existing runtime objects. In
build/webcore-network/frames39/serial.log both /NewlibTest and
/NewlibReturn completed. All 37 required JSC and WTF markers appeared
twice, including the prepared-call diagnostic. The combined QEMU run
timed out at 300 seconds without the kernel SMP and scheduler stress
markers. The full runtime target remains unverified. No timeout or
kernel assertions were changed.

Iteration 41. The kernel declares ExecMemoryStressTest but has no call
site, and the QEMU runner expects a DOS completion message absent from
the source. Added test-webkit-application to verify loaded application
markers independently for /NewlibTest and /NewlibReturn. The combined
test-webkit-runtime target retains all of its original requirements.

Iteration 42. Four host regressions passed for the two-load serial
checker, covering duplicate results, boot chatter, missing or reversed
loads and success. Compared the generated combined command with the
iteration 40 command. All 54 required markers are preserved.

Iteration 43. The focused CHERI QEMU run passed all 44 application
checks independently on both loads, including nested-call diagnostics.
Evidence is in build/webcore-network/frames41/result.json. This run used
the generated test-webkit-application command with the previously linked
frames.bin and a fresh disk. A clean runtime rebuild and the combined
kernel stress suite remain unverified.

Iteration 44. Extended the HTTP listener to increment a captured argument
on each click. Workbench now checks two distinct repaints at the same
location. Orange requires count 7 and a checked input. Purple requires
count 8 and an unchecked input, proving that the callback kept its state.

Iteration 45. Added the second activation to the direct WebCore HTTP
smoke test. The runner now requires the mutable closure marker after
the second pixel check, in addition to the first repaint marker.

Iteration 46. Workbench qemu44 passed both mouse clicks and closed
the live WebCore session normally. The screenshots in
build/webcore-network/qemu44 show the initial green input in network.ppm,
orange in clicked.ppm and purple in unclicked.ppm. The existing nested-call
interpreter handled the captured counter without additional opcode work.

Iteration 47. The direct HTTP test in qemu45 passed the new mutable
click closure marker and completed application cleanup. Both runs used
the extended-watchdog test kernel and existing no-Web-Audio WebCore
libraries. The direct test rebuilt the smoke application and linked
the current interpreter object. Four host load-marker tests and
git diff --check also passed.

Iteration 48. Rebuilt the runtime overlay from the op_strcat slice. The
host-call helpers instantiate WTF containers whose destructor calls
`WTF::fastFree`, which the runtime harness does not link, so
`frame-acceptance.o` failed to link. `test_webkit_frames.cpp` now provides
that allocator shim. `make test-webkit-application` then passed in CHERI
QEMU (exit 0): the focused run verifies the current slice in the guest.

Iteration 49. Added op_get_by_val for computed property reads. The
interpreter validates the key register and uses JSC property-key conversion
and lookup. The HTTP fixture now reads document["title"] through a helper
parameter and this["id"] through a key captured by the click listener.

Iteration 50. All 120 patches applied to the pinned source and the
targeted interpreter build linked. Added a managed call test that reads
with a numeric key, checks exact CHERI capability preservation through
the result and rejects a key outside the constant pool before dispatch.
Both runtime targets now require the computed-read marker.

Iteration 51. After runtime header regeneration completed, the frame
test rebuilt against a byte-identical copy of the current slice. Both
application loads passed the computed-read regression and the existing
checks in CHERI QEMU. Evidence is in build/webcore-network/frames50.

Iteration 52. The direct HTTP guest in build/webcore-network/qemu49
passed the green page-load pixel, both checkbox repaints and application
cleanup with computed DOM reads. The focused runtime run verified 45
markers on each load. The HTTP run linked the rebuilt interpreter with
existing no-Web-Audio WebCore objects and used the extended-watchdog
test kernel. Computed writes remain outside this change.

Iteration 53. Added op_put_by_val dispatch. The interpreter checks the
base, key and value before handing the write to JSC. Integer indices use
putByIndex and other keys use toPropertyKey and put with the bytecode's
strictness. The HTTP fixture assigns className through a helper parameter
at page load and a captured property key on both clicks.

Iteration 54. All 121 patches applied to the pinned source. Added
computed-write frame checks for a missing callback, successful argument
delivery, invalid base/key/value registers with no callback side effects
and callback failure. The runtime suites require the new marker.

Iteration 55. The focused CHERI QEMU test passed 46 markers on each
of the two application loads. The computed-write checks passed twice.
Evidence is in build/webcore-network/frames54/result.json. The run
linked a rebuilt frame object against the existing runtime objects.

Iteration 56. The direct WebCore HTTP test passed with computed DOM
writes at page load and on both clicks. The green, orange and purple
pixel checks and application cleanup passed in build/webcore-network/qemu53.
This run used the rebuilt interpreter, existing no-Web-Audio WebCore
objects and the extended-watchdog test kernel. Integer-index writes
were checked at the frame boundary only. The HTTP test used string keys.

Iteration 57. Added op_new_array for empty literals and literals built
from runtime values. Checked the local register range before passing
elements in source order to JSC's array constructor. The HTTP fixture
now stores and retrieves the page class through index 0 and increments
a captured array element across clicks. Constant-buffer literals and
spread syntax use separate bytecodes and remain outside this change.

Iteration 58. All 122 patches applied to the pinned source. Added
managed-frame checks for element order, overlapping destination and
source registers, empty array creation, invalid source ranges and a
missing allocation callback. Both runtime targets require the new marker.

Iteration 59. Both CHERI QEMU application loads passed all 47 checks,
including the new array register tests. The targeted frame rebuild used
the existing runtime objects. Evidence is in build/webcore-network/frames58.

Iteration 60. The direct HTTP test in build/webcore-network/qemu57
passed application cleanup and all three rendered colors. The green
page required a write and read at index 0 of an initially empty array.
Orange and purple required the captured counter at index 1 to advance
from 6 to 7 to 8. This targeted interpreter rebuild used the existing
no-Web-Audio WebCore objects and extended-watchdog test kernel.

Iteration 61. Added op_new_array_buffer for constant literals using
JSC's copy-on-write array allocator. The HTTP fixture creates two arrays
from the same string literal and changes only the second array's first
key. Page load needs the original title key and clicks need the updated
id key. A numeric literal supplies the initial counter.

Iteration 62. All 123 patches applied to the pinned source. Added
managed-frame checks for exact capability delivery and rejection of
a local holding the same cell, a numeric constant and an out-of-range
constant. Both runtime targets now require the buffered array marker.

Iteration 63. Both application loads passed all 48 required markers in
CHERI QEMU, including the new constant-cell checks. The frame object was
rebuilt against the current slice and linked with existing runtime objects.
Evidence is in build/webcore-network/frames62/result.json.

Iteration 64. The direct HTTP test in build/webcore-network/qemu61
passed the initial green pixel, both checkbox repaints and application
cleanup. Changing one literal instance left the other intact, and the
numeric literal supplied the expected click count. This was a targeted
interpreter rebuild with existing no-Web-Audio WebCore objects and the
extended-watchdog kernel. Array spread remains unimplemented.

Iteration 65. Added op_spread and op_new_array_with_spread for JSC's
fast built-in iteration path. The HTTP fixture combines an ordinary
element, an empty spread, numeric values and string keys, then mutates
the source counter. The listener must use the earlier snapshot in source
order. Custom iterator fallback and spread in calls remain out of scope.

Iteration 66. The first compile caught a missing ordinary array callback
and an ambiguous constructArray overload. Restored the ordinary callback
alongside the spread callback and selected the contiguous array structure
used by the upstream spread path.

Iteration 67. All 124 patches applied to the pinned source. Added
managed-frame coverage for op_spread handing an exact cell capability
to op_new_array_with_spread, a missing spread allocator, and rejection
of zero and oversized operand counts. The focused frame build linked.

Iteration 68. Both CHERI QEMU application loads passed all 49 required
markers, including the spread frame checks. This run linked the rebuilt
frame test with existing runtime objects. Evidence is in
build/webcore-network/frames67/result.json.

Iteration 69. The direct WebCore HTTP test passed in
build/webcore-network/qemu65. The green page and orange and purple
click repaints verified mixed spread order, empty array expansion and
independence from later source writes. Application cleanup passed. The
test used a rebuilt interpreter with existing no-Web-Audio WebCore
objects and the extended-watchdog kernel.

Iteration 70. Added managed dispatch for calls with one spread buffer
and calls mixing ordinary and spread arguments. Both reuse the bounded
callee stack and preserve the receiver. The HTTP fixture now spreads
title arguments at load and mixes ordinary and spread arguments when
creating the listener. Nonzero vararg offsets and generic array-like
apply calls remain unsupported.

Iteration 71. The initial compile exposed an incorrect namespace for
the argument limit. The spread collector now uses JSC::maxArguments
for both single-buffer and mixed calls. Array literals retain their
existing array storage limit.

Iteration 72. All 125 patches applied. Added frame tests for both call
forms, the receiver, argument order, exact cell capabilities, nonzero
offsets and invalid register ranges. The test now uses the public WTF
vector initializer after the compiler rejected a private append method.

Iteration 73. The direct HTTP test passed in build/webcore-network/qemu70.
The green page depended on pageClass(...titleArgs). Orange and purple
click repaints depended on mixed listener arguments including an empty
spread. Application cleanup passed. The run linked a rebuilt interpreter
with existing no-Web-Audio WebCore objects and the extended-watchdog
kernel. The separate runtime guest emitted the spread marker twice
and is still awaiting thread and cleanup checks.

Iteration 74. The frames72-retry guest timed out after both spread
checks but before the second thread and cleanup markers. Repeating the
same focused runtime command with a fresh disk and unchanged timeout
passed all 50 markers on each application load, including receiver and
argument capability checks. Evidence is in build/webcore-network/frames74.
The cause of the earlier stall remains unknown.

Iteration 75. Added op_new_object using the linked JSC allocation
profile and direct named property initialization via putDirectWithReify.
The HTTP fixture creates two configuration objects from one literal,
changes only the second key and captures an object with a mutable count
in the click listener. Computed literal keys and accessors use separate
instructions and are outside this change.

Iteration 76. All 126 patches applied to the pinned source. Added
managed-frame checks for missing object allocation support, an exact
capability return, a read-only destination rejected before allocation
and a non-cell result. Both runtime targets require the new marker.

Iteration 77. The interpreter compile identified a missing declaration
for constructEmptyObject. Added the ObjectConstructor.h include used by
the upstream low-level interpreter and regenerated the port patch.

Iteration 78. The interpreter rebuilt and linked after the header fix.
The focused CHERI QEMU test passed all 51 required checks on each of
two application loads, including object allocation and cleanup. The
frame test used the rebuilt frame object with existing runtime objects.
Evidence is in build/webcore-network/frames76-object/result.json.

Iteration 79. The WebCore HTTP guest passed the initial green pixel
and orange and purple click repaints. The page and listener used
independent configuration objects and the listener updated its captured
count on both clicks. Cleanup passed in build/webcore-network/qemu75-object.
This run used the rebuilt interpreter, existing no-Web-Audio WebCore
objects and the extended-watchdog test kernel.

Iteration 80. Added computed property definitions for object literals
and both property-key conversion instructions. Direct definitions use
JSC's own-property path for names and indices. The HTTP fixture uses a
computed __proto__ data property for the page prefix and a numeric
property for the captured click count.

Iteration 81. All 127 patches applied to the pinned source. Added
managed-frame tests distinguishing direct definitions from assignments,
rejecting an invalid key before dispatch and routing both conversion
opcodes. Both runtime targets now require the computed literal marker.

Iteration 82. The focused CHERI QEMU test passed all 52 markers on
both application loads, including computed keys and application cleanup.
The test linked a rebuilt frame object with existing runtime objects.
Evidence is in build/webcore-network/frames81-key/result.json.

Iteration 83. The direct WebCore HTTP test passed in
build/webcore-network/qemu80-key. Green required the computed __proto__
property to return the page prefix. Orange and purple required the
numeric key to retain the counter across both clicks. Cleanup passed.
The test used a rebuilt interpreter, existing no-Web-Audio WebCore
objects and the extended-watchdog test kernel. Getter and setter
definitions remain pending.

Iteration 84. Added named getter, setter and paired accessor definitions.
Own named accessors on plain objects enter the bounded managed call
stack with the original receiver and shared instruction budget. The HTTP
fixture uses a page prefix getter and a click counter with a paired
getter and setter backed by a separate numeric property.

Iteration 85. All 128 patches applied to the pinned source. Added
managed-frame checks for accessor definition, invalid setter operands,
receiver preservation, the setter argument and the getter result.
Both runtime targets now require the accessor marker.

Iteration 86. Both CHERI QEMU application loads passed all 53 runtime
checks including accessor dispatch and cleanup. This test linked a
rebuilt frame object against the existing runtime objects. Evidence is
in build/webcore-network/frames85-accessors/result.json.

Iteration 87. The WebCore HTTP test passed in
build/webcore-network/qemu84-accessors. The prefix getter produced the
green page. Two clicks updated the backing property via the setter,
producing orange and purple repaints. Application cleanup passed. The
run used a rebuilt interpreter, existing no-Web-Audio WebCore objects
and the extended-watchdog kernel. Managed accessor calls currently cover
own named properties on plain objects. Computed and inherited accessor
calls remain unverified.

Iteration 88. Added computed getter and setter definitions, function
naming and managed bracket access for own accessors on plain objects.
The HTTP listener uses a runtime key for both definitions and both
calls. It still reads the separate numeric backing property to paint.

Iteration 89. All 129 patches applied to the pinned source. Added
managed-frame checks for computed accessor definitions, invalid key
operands, bracket getter dispatch and setter delivery without an
ordinary write. Both runtime targets now require the new marker.

Iteration 90. Both CHERI QEMU application loads passed all 54 required
markers including the computed accessor tests and application cleanup.
The frame test linked the rebuilt frame object with existing runtime
objects. Evidence is in build/webcore-network/frames89-computed/result.json.

Iteration 91. The direct WebCore HTTP test passed in
build/webcore-network/qemu88-computed. The named prefix getter produced
the green page. The computed getter and setter updated the separate
counter, producing orange and purple repaints. Cleanup passed. This run
used the rebuilt interpreter, existing no-Web-Audio WebCore objects and
the extended-watchdog kernel. Inherited accessors remain unverified.

Iteration 92. Managed accessor lookup now walks plain-object prototype
chains and stops at the first property, including a shadowing data
property. The HTTP fixture reads a parent getter, shadows another with
an own key and exercises a computed getter and setter two levels up.
Only the child has the backing count, so using the holder as this
would fail the repaint checks.

Iteration 93. All 130 patches applied to the pinned source. Strengthened
the named and computed accessor frame checks by using distinct CHERI
capabilities for the original receiver and resolved function. Both are
checked independently on getter and setter entry.

Iteration 94. Both CHERI QEMU application loads passed all 54 required
markers with the stronger receiver checks. The targeted frame build
linked against existing runtime objects. Evidence is in
build/webcore-network/frames93-inherited/result.json.

Iteration 95. The direct HTTP test passed in build/webcore-network/qemu92-inherited.
The green page verified the inherited prefix getter and child key
shadowing. Orange and purple verified the grandparent accessor pair
reading and writing the child counter. Cleanup passed. This run used
a rebuilt interpreter, existing no-Web-Audio WebCore objects and the
extended-watchdog kernel. Managed lookup covers plain-object chains
and leaves proxies and other exotic prototypes to JSC.

Iteration 96. Added named and computed in and delete instructions.
Membership uses JSC property lookup without reading getter values.
Deletion handles named and indexed properties and strict-mode failure.
The HTTP test removes an own prefix to expose the inherited getter
and requires an array index to be present before deletion and absent
afterward before it installs the click listener.

Iteration 97. All 131 patches applied to the pinned source. Added
managed-frame tests covering all four instructions, boolean results,
receiver capabilities, invalid destinations and invalid computed keys.
The test fails if membership or deletion enters accessor dispatch.

Iteration 98. Both CHERI QEMU application loads passed all 55 required
checks including property membership, deletion and cleanup. This run
linked a rebuilt frame object with existing runtime objects. Evidence is
in build/webcore-network/frames97-membership/result.json.

Iteration 99. The direct WebCore HTTP test passed in
build/webcore-network/qemu96-membership. The green page required
deleting the shadowing prefix and finding the inherited getter.
The orange and purple repaints required successful indexed deletion
and a negative membership check. Cleanup passed. This run used the
rebuilt interpreter, existing no-Web-Audio WebCore objects and the
extended-watchdog kernel. Strict deletion errors were not guest-tested.

Iteration 100. Connected pending JSC property exceptions to the managed
exception handler table. An exception stays pending while child frames
unwind and is consumed at op_catch. VM termination is excluded. The HTTP
fixture checks that ordinary deletion of array.length returns false
and strict computed deletion throws a TypeError caught by the caller.
The page color now requires the caught error name.

Iteration 101. The first compile rejected direct access to private VM
exception state. Updated the bridge to use JSC exception scopes and
tryClearException, which preserves termination requests.

Iteration 102. All 132 patches applied to the pinned source. Both
targeted builds linked. The frame test now distinguishes a normal
false return from a pending exception, verifies propagation past a
nonmatching handler and checks the caught cell's exact capability.

Iteration 103. The CHERI QEMU frame test passed all 56 markers on both
application loads including exception propagation and cleanup. The
rebuilt frame object used existing runtime objects. Evidence is in
build/webcore-network/frames102-errors/result.json.

Iteration 104. The direct HTTP test passed in build/webcore-network/qemu100-errors.
Ordinary deletion of array.length returned false. Strict deletion in a
child function reached the caller's catch with error.name equal to
TypeError. The green pixel, both click repaints and cleanup passed.
The run used a rebuilt interpreter, existing no-Web-Audio WebCore
objects and the extended-watchdog kernel. Exception routing from native
host calls and separate computed-write callbacks remains unverified.

Iteration 105. Native calls now restore the caller frame before routing
a pending JavaScript exception. Failed computed writes and accessor
lookups use the same handler table and retain CallFailed when no JS
exception exists. The HTTP fixture requires TypeError from an invalid
Object.setPrototypeOf call and RangeError from a computed negative
array length assignment, in addition to the strict deletion check.

Iteration 106. Added frame tests for matching and nonmatching catch
ranges on native calls and computed writes. Both paths check the exact
caught capability and verify that callback failures without a pending
exception remain interpreter failures. Both runtime targets require the
new marker.

Iteration 107. Both CHERI QEMU application loads passed all 57 runtime
checks including the new callback failure cases and cleanup. The rebuilt
frame test used existing runtime objects. Evidence is in
build/webcore-network/frames106-callbacks/result.json.

Iteration 108. The direct WebCore HTTP guest passed in
build/webcore-network/qemu105-callbacks. The page caught TypeError
from Object.setPrototypeOf and RangeError from a computed length
assignment. The green pixel, both click repaints and cleanup passed.
This targeted interpreter rebuild used existing no-Web-Audio WebCore
objects and the extended-watchdog kernel.

Iteration 109. Updated op_catch to recover the original JavaScript value
when a finally block rethrows JSC's internal exception cell. It reuses
the existing exception and keeps termination requests out of JavaScript
handlers. The HTTP fixture now requires both the original TypeError
name and a cleanup suffix written by finally before the outer catch.

Iteration 110. Added a managed-frame regression that rethrows the
internal exception register from a child handler. The caller must
recover the original payload with its exact CHERI capability. A second
case rejects an empty payload supplied by a faulty catch callback.

Iteration 111. CHERI QEMU passed all 58 required runtime checks on
both application loads, including the new finally rethrow regression.
The focused frame test reused existing runtime objects. Evidence is
in build/webcore-network/frames110-finally/result.json and serial.log.

Iteration 112. The first HTTP run with finally loaded the page and
painted the stylesheet and image, but the script pixel stayed ff555555.
The frame regression passes in isolation. The browser path still needs
diagnosis. See build/webcore-network/qemu109-finally/serial.log.

Iteration 113. The trace in build/webcore-network/qemu110 stopped
at offset 4 on op_mov. JavaScriptCore initializes the finally completion
register from an Empty constant. The interpreter now allows that move
into a local only. Added checks for resetting an initialized local,
rejecting an argument destination and rejecting a return of Empty.

Iteration 114. The rebuilt frame test passed all 58 required markers
on both CHERI QEMU loads, including the Empty initialization and
rejection cases in the value predicate tests. See
build/webcore-network/frames113-finally/result.json.

Iteration 115. The WebCore HTTP test passed in CHERI QEMU. The green
script pixel ff17b890 requires the caller to read the original TypeError
and the suffix written by finally. Checkbox repaint, mutable click
closure and application cleanup also passed. This targeted interpreter
rebuild reused existing WebCore objects with Web Audio disabled and
the extended-watchdog test kernel. Evidence is in
build/webcore-network/qemu113-finally/serial.log.

Iteration 116. Added op_check_tdz to the managed interpreter and wired
it to JavaScriptCore's ReferenceError factory. Empty bindings route
through the existing exception handlers. The HTTP fixture now requires
both a caught early read and a successful initialized read of a local let.

Iteration 117. All 132 patches applied to the pinned source. Added
a required frame test for missing error construction, uncaught and
caller-caught TDZ errors, initialized undefined and invalid registers.

Iteration 118. Validate the TDZ error capability before decoding it
as a JavaScript value. A frame regression supplies an untagged pointer
and requires ExceptionUnavailable without entering the caller's catch.

Iteration 119. All 59 required runtime markers passed on both CHERI
QEMU loads in build/webcore-network/frames117-tdz. The initial HTTP
run stalled at Workbench startup before loading the test application.
Started a fresh disk run with the capability validation included.

Iteration 120. The fresh WebCore HTTP run passed in CHERI QEMU.
The script pixel ff17b890 requires ReferenceError on the early read
and ready after initialization. Checkbox repaint, mutable click closure
and application cleanup passed. The targeted interpreter rebuild reused
WebCore objects with Web Audio disabled and the extended-watchdog
kernel. See build/webcore-network/qemu118-tdz/serial.log.

Iteration 121. Added op_typeof to PurecapCLoopSlice.h and registered
purecap-jsc-typeof.patch in tools/build_webkit_runtime.py. Linked code
uses JavaScriptCore for type strings and optimized object, function and
undefined comparisons. The HTTP fixture now checks a live document,
a JavaScript function, the page title and a number.

Iteration 122. All 133 patches applied to the pinned source. Added
a required frame test for exact input and output capabilities, the
three optimized typeof comparisons and an invalid destination.

Iteration 123. CHERI QEMU passed all 60 required runtime checks on
both application loads. The new linked typeof marker appeared twice
in build/webcore-network/frames122-typeof/serial.log.

Iteration 124. WebCore HTTP passed in CHERI QEMU. The green script
pixel ff17b890 requires the object-function-string-number suffix and
successful typeof comparisons. Checkbox repaint, mutable click closure
and application cleanup passed. The targeted build reused existing
WebCore objects with Web Audio disabled and the extended-watchdog
kernel. See build/webcore-network/qemu121-typeof/serial.log.

Iteration 125. Added op_is_cell_with_type to the managed interpreter.
The linked handler checks the cell tag before comparing its runtime
type with the pinned instruction's JSType. The page now checks string,
symbol and bigint comparisons on the title, a number, the document
and a symbol, and requires a symbol suffix in the rendered class.

Iteration 126. All 133 patches applied to the pinned source. Added
a required frame test covering a truncated type operand, linked Boolean
result, out-of-range constant and missing linked handler.

Iteration 127. WebCore HTTP passed in build/webcore-network/qemu125-cell.
The green ff17b890 script pixel requires the optimized comparisons and
the symbol suffix. Checkbox repaint, mutable click closure and cleanup
passed with the targeted interpreter rebuild, existing WebCore objects
without Web Audio and the extended-watchdog test kernel. The separate
frame run printed the new marker once and stalled after the WTF checks.

Iteration 128. A fresh disk retry with the same frame binary passed
all 61 required checks on both application loads. Evidence is in
build/webcore-network/frames126-retry/result.json. The cause of the
first stall remains undiagnosed.

Iteration 129. Implemented op_new_reg_exp in the managed interpreter
and registered purecap-jsc-regexp.patch. The linked handler checks the
constant is a RegExp and creates a fresh RegExpObject per evaluation.
The HTTP page writes lastIndex on one literal instance and requires a
second evaluation of the same literal to start at zero.

Iteration 130. Verified all 134 patches against the pinned source.
Added a required frame regression for a missing factory, invalid
destination, numeric pattern constant, exact returned capability and
a factory returning undefined.

Iteration 131. WebCore HTTP passed in build/webcore-network/qemu129-regexp.
The script pixel ff17b890 requires the re2-0 suffix from independent
lastIndex values. Repaint, click closure and cleanup also passed. This
targeted rebuild reused WebCore objects with Web Audio disabled and
the extended-watchdog test kernel. The frame suite printed the regexp
marker once before stalling after the WTF checks.

Iteration 132. The fresh disk retry passed all 62 required checks
on both application loads with the same binary. The regexp marker
appears twice in build/webcore-network/frames130-retry/serial.log.
The first stall remains unexplained. This test covers literal allocation
and independent state. Pattern matching is still unverified.

Iteration 133. Linked strict comparisons now call JavaScriptCore's
JSValue::strictEqual for cell operands. Both Boolean results and
conditional jumps use the same comparison. The HTTP fixture now checks
distinct RegExp objects, exec capture text and match index, advancement
of lastIndex and reset on an unsuccessful test call.

Iteration 134. All 135 patches applied to the pinned source. Added
a required frame test for strict equality and inequality, both jump
directions and invalid results from the linked comparison callback.

Iteration 135. The first frame run exposed an incorrect assertion in
the new mock. Its read-only and writable capabilities share an address.
The mock now checks exact capability equality so it can distinguish
them before returning the simulated JavaScript comparison result.

Iteration 136. CHERI QEMU passed all 63 required frame suite checks on
both application loads. See build/webcore-network/frames135-match.

Iteration 137. WebCore HTTP passed in build/webcore-network/qemu133-match.
The green script pixel ff17b890 requires exec to match inline at offset
2, capture line, advance lastIndex to 8 and reset it to zero after a
failed test. Checkbox repaint, click closure and cleanup also passed.
This targeted interpreter build reused the existing WebCore objects
with Web Audio disabled and the extended-watchdog test kernel.

Iteration 138. Linked abstract equality now calls JSValue::equal for
cell operands. Value instructions, jumps and null comparisons share
error handling. The HTTP fixture compares "07" with 7 in both orders,
checks strict inequality and requires a caught TypeError when neither
object conversion method is callable.

Iteration 139. All 135 patches applied to the pinned source. Added
a required frame test for abstract equality and inequality, the taken
equality branch, optimized null comparison and an absent VM callback.

Iteration 140. All 64 required checks passed on both application loads
in CHERI QEMU. The new abstract equality marker appears twice in
build/webcore-network/frames139-equality/serial.log.

Iteration 141. WebCore HTTP passed in build/webcore-network/qemu138-equality.
The green ff17b890 script pixel requires numeric string conversion,
strict inequality, non-null checks and recovery from the conversion
TypeError. Checkbox repaint, mutable click closure and cleanup passed.
This targeted interpreter build reused WebCore objects with Web Audio
disabled and the extended-watchdog test kernel.

Iteration 142. Wired linked op_not, op_jtrue and op_jfalse to JSC's
JSValue::toBoolean for cell values. Primitive checks stay local. The
HTTP fixture now requires an empty string to be falsy and a page title,
document and function to be truthy.

Iteration 143. All 136 patches applied to the pinned source. Added
a required frame test for a missing VM conversion callback, negation
of both cell values and both outcomes of each conditional jump.

Iteration 144. WebCore HTTP passed in build/webcore-network/qemu142-truth.
The green ff17b890 script pixel requires the truthy class suffix.
Checkbox repaint, mutable click closure and cleanup also passed.
The targeted interpreter build reused WebCore objects with Web Audio
disabled and the extended-watchdog test kernel. Both frame loads printed
the new marker, but the second paused after the pthread mutex checks.

Iteration 145. The fresh disk retry passed all 65 required checks on
both CHERI QEMU loads. See build/webcore-network/frames143-retry/result.json.
The initial pthread stall remains unexplained.

Unary operations and nested coercion. The WebCore HTTP test stopped
at the first object comparison because valueOf attempted JavaScript
entry while its caller was active. Synchronous coercion now uses the
current managed stack, sharing the instruction budget and depth limit.
The fixture also requires string increment, decrement, negation, bitwise
NOT and an unchanged local after a caught conversion TypeError.

Both loads passed make test-webkit-application in CHERI QEMU. The
targeted WebCore HTTP build recompiled the interpreter and reused the
WebCore archives with Web Audio disabled and the extended-watchdog
kernel. The script pixel changed from ff555555 to ff17b890. Checkbox
repaint and mutable click closure checks passed. Local evidence is in
build/webcore-network/unary/run5/result.json and serial.log.

String conversion and computed keys. The managed stack now supports
JavaScript conversion methods during string concatenation, primitive
conversion and computed property access. The HTTP fixture counts calls
to toString across a write, read, membership test, deletion, computed
literal and template substitution. It also catches a thrown key error.

Both loads passed make test-webkit-application. The targeted WebCore
HTTP run reused the Web Audio-disabled archives and extended-watchdog
kernel. The script pixel was ff17b890 and both click checks passed.
See build/webcore-network/keys/run1/result.json and serial.log.

Linked instanceof. The HTTP fixture checks Array and Object prototype
chains, a primitive left operand, a custom Symbol.hasInstance method
returning truthy and falsy strings, a thrown value and a TypeError for
a numeric right operand. The script pixel was ff17b890 and both click
checks passed in build/webcore-network/instanceof/run1. This targeted
build reused Web Audio-disabled archives and the extended-watchdog
kernel. Both loads passed make test-webkit-application, including
malformed operand checks and exception routing.

Switch dispatch. Both loads passed make test-webkit-application with
wide table indices, invalid targets and budget-limited self-loops.
The WebCore HTTP fixture exercised dense and sparse integer cases,
single characters, dynamically assembled strings and strict default
matching. The script pixel was ff17b890 and both click checks passed.
The targeted build reused Web Audio-disabled archives and the extended
watchdog kernel. See build/webcore-network/switch/run1/result.json.

Ordinary function declarations. Both loads passed make test-webkit-application
with checks for scope and result capabilities, invalid operands and
truncated instructions. The WebCore HTTP test called functions before
their declarations and verified independent state in two returned
closures. The script pixel was ff17b890 and both click checks passed.
The targeted build reused Web Audio-disabled archives and the extended
watchdog kernel. See build/webcore-network/functions/run1/result.json.

Callability and discarded results. The HTTP fixture catches TypeError
for a missing method, a plain object and a number. It verifies that
argument evaluation runs once and a subsequent valid call succeeds.
Both loads passed make test-webkit-application. The targeted WebCore
build reused Web Audio-disabled archives and the extended watchdog
kernel. The traced and untraced runs both passed. The untraced run
painted ff17b890 and passed both click checks. See
build/webcore-network/callable/run3/result.json.

### Standalone SpiceNet desktop, 2026-12-20

The opt-in Workbench build loaded /System/WebCore from a new SpiceFS disk
without the NewlibTest startup probes. The QEMU desktop test passed local
navigation, history, scrolling, an HTTP redirect, CSS, PNG and JavaScript
loading, and two checkbox clicks. Results and screenshots are under
`build/spicenet/run1/`. The standalone renderer reused cached WebCore
archives with Web Audio disabled and the updated JSC interpreter object.
The original document smoke probe also compiled with the shared page code.
A clean upstream rebuild and interactive QEMU launch remain unverified.

### Live window sizing, 2026-12-20

The v2 session passes the page dimensions to WebCore and uses WC_RESIZE
to lay out the existing document again. On the 640 × 480 desktop the CSS
50% header measured 267 px, 311 px maximized, then 267 px restored.
History, link activation, scrolling, HTTP resources and both checkbox
clicks passed after resizing. See `build/spicenet/width1/result.json`
and the webcore, maximized and restored PPM screenshots alongside it.
The test used the cached Web Audio-disabled archives.

### Long-page scrolling, 2026-12-20

The v3 session reports document height and the painted scroll position.
Workbench requests vertical scrolling on the live LocalFrameView and
positions its bounded image at the returned offset. The standalone QEMU
run reached a second checkbox at CSS top 1100px on the HTTP fixture and
verified its color changed in place. Resize, history, links and both
JavaScript interactions passed in the same run. See
`build/spicenet/scroll1/result.json`, `bottom.ppm` and `bottom-checked.ppm`.
The renderer reused the Web Audio-disabled WebCore archives.

### Renderer profiling and HTTP body reads, 2026-12-20

Two standalone QEMU runs passed with the cached Web Audio-disabled archives.
The second linked the buffered HTTP reader. Both HTTP parsers also passed
the fragmented host tests with ASan and UBSan.

| Guest measurement | profile1 | profile2 |
| --- | ---: | ---: |
| Renderer initialization after program loading | 36055 ms | 42567 ms |
| HTTP fixture main document fetch | 625 ms | 414 ms |
| HTTP fixture frame setup | 2807 ms | 307 ms |
| Parsing, synchronous resources and scripts | 24306 ms | 15685 ms |
| Explicit layout and paint | 425 ms | 169 ms |
| HTTP fixture newlib realloc calls / moves | 110 / 12 | 110 / 12 |

Logs are under `build/spicenet/profile{1,2}/serial.log`. Runs overlapped
on the host, so the timings cannot establish a speedup. The fixture
excludes public internet latency. Separate resource loading and script
execution in future measurements before choosing the next optimization.

### Workbench allocator comparison, 2026-12-20

The standard desktop now logs Workbench realloc calls, buffer moves and
bytes copied during a page load. On the local HTTP fixture the former
exact-growth policy recorded 9,129 calls, 4,215 moves and 1,190,994 bytes
copied. With bounded extra capacity the same fixture recorded 9,129 calls,
3,572 moves and 1,141,008 bytes copied. See the serial logs in
`build/spicenet/fallback2` and `build/spicenet/fallback1`, respectively.
These are allocation counts, not a timing benchmark.

The profiled WebKit desktop passed the same HTTP fixture, history,
resizing, scrolling and checkbox interactions in `build/spicenet/comparison1`.
The renderer recorded 110 newlib realloc calls and 12 moves during the
downloaded page phases. Workbench and WebCore report different scopes.

### Synchronous fetch and gzip profiling, 2026-12-20

The standalone test in `build/spicenet/gzip1` passed using the cached
Web Audio-disabled archives. The HTTP fixture used four native fetches.
The three subresource fetches took 1,901 ms of the 18,317 ms parsing
phase, including one 470 ms gzip decode of the large stylesheet.
The remaining 16,416 ms includes parser and script work. The downloaded
page recorded 110 newlib realloc calls and 12 moves. Initialization took
39,702 ms after loading the renderer. These guest measurements do not
establish an end-to-end speedup or predict public site performance.

The HTTP reader now treats the gzip trailer size as an optional allocation
hint up to 1 MiB. The host HTTP tests verified one successful growth and
recovery after a failed speculative allocation, with full validation retained.

### Native startup and desktop input, 2026-12-21

The WebKit desktop opens SpiceNet automatically with an LVGL welcome
screen. The program loader reads WebCore in 1 MiB requests so DOS can
serve other clients between requests. It clears the portion of the image
beyond the file, avoiding a redundant clear of the entire executable.

The SDL/XTest run under `build/spicenet/click10` used
`build/webcore-network/spicenet/webcore.bin`. It passed automatic launch,
single-click reopening from both desktop and dock, queued navigation,
resize, history, HTTP resources, scrolling and checkbox interactions.
The first WebCore demo screenshot followed the native welcome screenshot
by 93 seconds. This single QEMU observation includes automation delays.

### SpiceNet migration and page loading, 2026-12-21

1. **Desktop integration verified.** The original v3 session prefix remains
   compatible with the cached renderer. Library version 2 adds keyboard data.
   SDL runs `click13` and `click15` covered the original and extended renderers.
   The latter verified text insertion and Backspace in a downloaded field.
2. **Navigation timing added.** Both Workbench builds report guest time from
   URL dispatch. NetSurf records document receipt, first layout and resource
   completion. WebCore records the first completed paint. See the README for
   commands and measurement boundaries.
3. **Built-in HTTP path optimized.** Buffered copies handle fixed, chunked
   and close-delimited bodies. A bounded gzip size hint avoids repeated
   decoding when possible. Both HTTP clients passed the sanitizer tests,
   including fallback after a rejected allocation.
4. **Next migration checks.** Separate script execution, CSS parsing and
   resource waits on larger pages. Verify HTTPS navigation, forms, keyboard
   editing and recovery after renderer failure before changing the default.

The same local redirect, HTML, external script, gzip CSS and PNG fixture
ran in fresh QEMU guests. Times are cumulative milliseconds.

| Run under build/spicenet | HTTP client | Document | First layout | Complete |
| --- | --- | ---: | ---: | ---: |
| speed1 | Original | 772 | 5388 | 5837 |
| speed2 | Buffered | 548 | 4455 | 5092 |
| speed3 | Original | 468 | 5030 | 5703 |
| speed4 | Buffered | 526 | 4326 | 4919 |

All four runs counted 9,135 Workbench reallocations and 3,574 moves.
Mean completion fell from 5,770 to 5,006 ms. Two runs per build on a
local fixture give a preliminary result. Public sites and TLS were outside
this comparison.

WebCore run `click16` passed the SDL desktop and keyboard checks and
reported `paint_ms=40085` for the HTTP fixture. This single observation
excludes renderer startup. Profiling the interval before the first
stylesheet request is a priority for the next WebCore performance pass.

### WebCore on the standard desktop, 2026-12-21

The standard kernel accepts the WebCore image layout at /System/WebCore.
Workbench detects the installed renderer on first opening SpiceNet and
prefers WebCore for web URLs. The dedicated preview still auto-opens.
The full desktop target installs the renderer and font alongside the
ordinary applications on a separate 256 MiB image. Local HTML, help and
disks without the renderer still use the built-in engine.

The standard kernel and Workbench passed the built-in fixture without
WebCore (speed5). The installed desktop passed SDL input (click17) and
the headless test-desktop-webkit target (desktop-verify), including page
navigation, scripts, text entry, deletion and scrolling. The local HTTP
paint measurements were 35,642 and 19,438 ms respectively. The SDL run
overlapped a build. Host load, display and input mode varied, so these
observations cannot establish a change in engine performance.

### WebCore defaults and slow pages, 2026-12-21

Interactive `make run` prefers the full WebKit disk when it exists. An
explicit disk still wins. The native welcome screen, WebCore Help, HTTP
pages and WebCore Plain reload ran without a NetSurf page in the SDL
fixture (click18). Only the main HTML was requested on the Plain reload.
The legacy browser still passed the HTTP fixture on a disk without
WebCore (speed6). Local files and the QuickJS demo retain the built-in
engine. The renderer library now advertises revision 3 for progress and
Plain mode while retaining the original session prefix.

The real gp.se test initially failed with a misaligned store in the
WebCore task during painting (gp1). The matching Cairo tor scan converter
instruction stored a capability at offset 1176, eight bytes off the
required 16-byte alignment. The port patch aligns the sentinel and uses
the actual data offset instead of assuming no struct tail padding. The
rebuilt instruction uses offset 1184. Replaying with scripts and external
resources off but the original HTML layout intact painted the masthead
and headlines in 128.6 seconds (gp4).

The simplified Plain renderer extracts text and links with WebCore's
tokenizer. In the full desktop gp6 run it painted https://www.gp.se/ in
59.1 seconds after dispatch, with zero subresource requests. Startup is
separate. A screenshot taken during scrolling showed partially drawn text.
These observations use changing live content and host load. They do not
establish a controlled speedup or a JavaScript execution deadline.

The installed desktop also painted gp.se with JavaScript enabled (gp7)
in 280.9 seconds after dispatch. The status line reported skipped resources
after the cumulative fetch budget was exhausted. The request counter
stopped at nine while parsing and script processing continued past 205
seconds. The screenshot shows the masthead and headlines. This confirms
a first paint, not complete site functionality. The next performance step
is to split parser and JavaScript timings and bound long-running scripts.

### Revision 4 Plain mode on the installed desktop

WebCore now sends decoded text and links directly to LVGL in batches.
This removes the second HTML parse and full page layout from the native
Plain path. The HTTP body reader also accepts reads up to 16 KiB.

With a saved 960,212-byte gp.se response served over loopback HTTP, the
previous Plain path spent 51.97 s in parsing and frame creation alone.
First display took 68.62 s overall. Incremental WebCore rendering reduced
that to 29.66 s. Native labels took 2.55 s on first navigation and 2.23 s
on reload. Scrolling requested later batches and Help remained reachable.

On live HTTPS the gp8 installed desktop run recorded 8.16 s to first
display in Plain mode and extended the document on scroll. The earlier
gp6 run recorded 59.1 s. Live content and host load can vary. The serial
paint_ms counter starts at navigation dispatch and excludes renderer
startup and final display refresh. These measurements cover Plain mode
only. Full WebCore still runs page scripts and layout on one worker.

### Revision 5 early text preview in full mode

The renderer publishes a read-only text batch before constructing the
full page. Workbench checks the revision before accessing the new atomic
flag. It skips the preview for fast loads and queued navigations. The
full parser consumes the original HTML with scripts and resources enabled.

In the installed desktop preview5 regression run, the local HTTP fixture
showed text at 1,240 ms and reached interactive paint at 20,760 ms.
Extracting the preview took 87 ms. The synchronous parser and script phase
took 18,964 ms. Subresource fetches accounted for 1,245 ms across the
navigation and overlap other timings. The test verified one document
request after redirect, followed by working script controls, keyboard
input, scrolling, Plain navigation and Help. This measures earlier feedback.
It does not demonstrate a reduction in full parsing time.

### Streaming the full-mode text preview

In the installed desktop stream1 run, the loopback server withheld the
end of the document after sending 24 KiB. Workbench displayed the preview
at 1,022 ms before the server released the rest. The interactive page
painted at 14,781 ms. Input, scrolling, history and Plain mode passed.
The host HTTP tests covered all three HTTP body framing paths, stopping
observation, truncated responses and exclusion of compressed bytes.

The stream-live1 HTTPS run on gp.se displayed Swedish navigation text
at 14,626 ms via the complete-response fallback. The streaming publication
marker was absent. The run stopped after capturing the preview, so it
does not establish interactive load time or a live speedup. Record the
response encoding and time to first bytes before attributing the delay.

### Incremental gzip HTML and hart comparison

Full-mode HTML can now refill uzlib directly from the HTTP body. The
decoder maintains its DEFLATE dictionary across output windows and buffer
growth. Workbench may display provisional text before the trailer arrives.
Scripts and interactive content still require a successful download with
validated header, CRC and decoded size for each gzip member.

The host sanitizer tests exercised stored, fixed and dynamic DEFLATE,
optional headers, concatenated members, growth, corrupted headers and
trailers, truncation and all three HTTP body framing paths. The loopback
fixture flushed the first 24 KiB of HTML and withheld the compressed tail
until Workbench displayed text. The installed browser tests passed with
both two and four guest harts, including JavaScript input, history, long
scrolling, Plain mode and Help.

| Local gzip fixture | Preview | Interactive paint |
| --- | ---: | ---: |
| Two harts (gzip-h2) | 1.029 s | 12.222 s |
| Four harts (gzip-h4) | 1.019 s | 9.384 s |

These are single observations from navigation dispatch. The same renderer
and disk were used in separate QEMU snapshots. Host load can vary and all
guest harts still share one TCG execution thread. The four-hart experiment
uses its own kernel and 64 KiB of boot stacks. The default kernel retains
two harts and 32 KiB of boot stacks.

Both live gp.se runs received 987,541 bytes of decoded gzip HTML.
The four-hart guest showed preview text at 3.286 s and completed the
fetch at 6.695 s. The two-hart guest showed preview text at 4.625 s
and completed the fetch at 9.005 s. The four-hart screenshot shows three
Swedish navigation links. The tests stopped after preview capture and
download completion, so article readiness and full page load time remain
unmeasured. These timings include variable network and host delays.

### Revision 6 article rows, stylesheet speculation and script limits

Workbench can now replace a generic preview with up to 24 read-only rows
from the first 384 KiB of HTML. The streaming tokenizer publishes completed
headings and article or main paragraphs. Each row is immutable after
publication. Workbench appends subsequent rows without clearing the panel.

The four-hart article-test1 run showed a heading at 1.068 s and a second
row at 1.258 s after the fixture server released the gzip tail. The
stylesheet worker issued one request, and the renderer consumed that
response when WebCore asked for the URL. The regular page painted in
12.218 s and passed checkbox, text input, history, long scrolling, Plain
mode and Help checks. The busy fixture hit the interpreter budget after
4.008 s of measured execution and still painted at 6.443 s.

In article-live1, https://www.gp.se/ published seven article rows at
3.824 s and 24 at 4.297 s. The 986,967-byte gzip document finished fetching
at 6.816 s. A speculative stylesheet started, but there was no reuse marker
in that run. Full WebCore paint took 262.408 s with 17 resource requests
and some resources skipped. The screenshot showed the masthead and news
headlines. The frame phase took 40.933 s, parsing and script processing
159.987 s, layout 45.630 s and painting 8.234 s. The 45.010 s of tracked
resource waits overlap those stages. The purecap interpreter measured
1.472 s during navigation. Its timer excludes script compilation and
does not measure all JavaScript-related work. This was a single live run
during changing host load, including an overlapping Workbench rebuild.

### Revision 7 interactive article preview

Workbench can follow unambiguous heading and summary links after the
download validates. Relative links use the redirected document URL and
HTML base. Selecting a link asks the current render to stop at the next
checkpoint. The four-hart fixture verified navigation during a delayed
script, rejection of ambiguous and unsafe links, and Back to the redirected
source. A live gp.se headline click took 10.72 s to dispatch the next
navigation and 14.93 s from click to its first text log on the host.
Frame setup and synchronous work can still delay cancellation.

In a separate four-hart gp.se run the first text arrived at 3.253 s,
24 rows at 4.312 s and 22 links at 7.229 s. The speculative stylesheet
was reused. Full paint took 201.158 s with some resources skipped.
Parser insertion took 90.008 s, writer completion 44.891 s, layout
42.971 s and paint 8.845 s. Resource waits (45.985 s) overlap other
phases. These live measurements vary with host load and page content.

### Experimental feed layout

The four-hart local suite passed with the feed experiment enabled. A
12-card fixture checked first paint and the next card after scrolling.
On live gp.se, text appeared at 3.660 s, 24 rows at 4.643 s and 22 links
at 8.069 s. WebCore observed the articles. Layout took 36.034 s including
0.149 s to update viewport visibility. Full paint took 232.675 s, with
some resources skipped. Parser insertion took 109.890 s and writer
completion 64.089 s. The first chunk alone took 33.647 s excluding
tracked fetches. Investigate that chunk and writer completion next.

The live scroll capture was blank after 12 s with no completed viewport
refresh logged. Keep SPICEOS_EXPERIMENTAL_FEED disabled by default until
scrolling on complex pages is verified. The live runs had different
documents and host load, so the layout difference is inconclusive.

### Adaptive parser checkpoints and allocation profiling

The four-hart regression suite passed with profiling enabled. A click
during the delayed-script fixture stopped parsing at offset 1,024
(previously 16,384). The host test also verified UTF-16 boundaries,
reconstruction and chunk size limits.

On live gp.se, text appeared at 3.243 s, 24 rows at 4.460 s and 22 links
at 7.684 s. Full paint took 210.877 s with some resources skipped. Of
203 insertion calls, 80 exceeded 100 ms excluding tracked waits. The
first took 4.735 s and the slowest 7.699 s at offset 123,904 on that
basis. Insertion took 90.491 s including 46.251 s of waits. Document
completion took 52.816 s with zero tracked waits. Layout took 42.763 s
and paint 7.570 s. These results do not establish an overall speedup.

Wrapped newlib realloc calls totaled 4,067 from fetch through paint
(4 fetch, 1,388 frame, 947 insertion, 1,154 completion, 574 layout,
0 paint). These counters exclude other allocation paths. Investigate
completion inside DocumentWriter::end and synchronous resource waits
before changing allocator policy.

### Exec allocator and WebCore realloc timing

Exec uses size classes up to 2,048 bytes including allocator overhead.
A partial slab is selected from the head of its class. A bitmap replaces
the scan of up to 256 individual slot records, adding 128 KiB of protected
kernel metadata. Freeing uses page metadata and the slot offset. Empty
slab descriptors are now recycled through a protected free list. Larger
allocations still search page metadata from a per-region hint and can
scan the region again under fragmentation.

The newlib adapter retains spare alignment bytes after ordinary payloads.
Growth within capacity stays in place. Larger growth still allocates,
copies the previous logical byte count and frees the old Exec vector.
Profiling builds report realloc_us per phase, including time inside the
wrapped allocator and possible preemption. This excludes separate malloc
and free calls. Timer overhead matters for short calls.

Four-hart gp.se with the bitmap and alignment change, before the final
descriptor free list, showed first text at 2.998 s, 24 rows at 3.859 s,
22 links at 6.368 s and full paint at 200.138 s with resources skipped.
The 4,072 wrapped realloc calls took 0.231414 s combined and 859 changed
address. Insertion took 95.288 s including 45.028 s of resource waits.
Completion took 43.522 s including 0.180138 s of realloc time and no
tracked network waits. Layout took 37.396 s. The previous run used a
different document and resource mix. No controlled speedup is implied.

The final descriptor free list passed the host allocator tests, including
descriptor exhaustion, fallback and reuse. The four-hart browser suite
passed with the final kernel and profiling renderer. The local 34 KiB
fixture painted in 8.632 s. Run the installed test image with
`make -f tools/spicenet_harts.mk run-harts SPICENET_DIR=build/spicenet/alloc HARTS=4 DISK_IMAGE=build/spicenet/desktop-alloc.img`.

### WebCore completion and style profiling

The profiling renderer links four additional timers via the WebCore
symbols in CompletionProfile.h. The four-hart regression suite passed
with these enabled. In the baseline gp.se run, writer completion took
47.448 s. Document::finishedParsing occupied 34.961 s of that interval.
Style resolution took 14.880 s and render-tree commit took 15.948 s.
FrameLoader::finishedParsing took 6 ms. Layout took another 37.253 s
including two resolver calls (17.173 s) and two commits (4.132 s).
Navigation to first full paint took 228.770 s with skipped resources.
The phase clocks include nested operations and should not be summed.

A separate experiment moved the initial vertical scrollbar reservation
ahead of HTML insertion. Both gp.se runs required one style resolution
and one render-tree commit during completion, then two of each during
layout. The experiment took 303.960 s under changing host load, with
17 resource requests versus 19 in the baseline. Both runs skipped some
resources. The experiment was discarded because it saved no passes.
Next, trace which invalidations and interleaved layout requests trigger
the additional passes before changing WebCore layout behavior.

### Per-pass style tracing

The four-hart browser suite passed with per-pass tracing. A new fixture
uses 180 px and 340 px containers and a 250 px query threshold. The
first resolver call paused for layout. A dependency check invalidated
styles, the second call resumed, and the pixel test verified both colors.

On gp.se the completion pass and both layout passes each returned 2,092
update entries and one root. None paused or resumed, and the one layout
dependency check returned false. Before explicit layout, a full rebuild
was pending despite loaded stylesheets and no nodes with missing style.
The three resolution calls took 21.901 s, 14.695 s and 13.612 s. The
341.034 s navigation included 64.329 s in frame setup and some skipped
resources. The empty initial frame's resolver time is separate from the
three page passes. Equal entry counts do not imply equal computed styles.

### Font timeout and shared subresource bodies

A font-only gp.se experiment declined 12 remote sources after the network
budget expired. Completion returned 2,088 updates in one resolver pass.
No rebuild was pending afterward, and layout required no additional style
passes. Full paint took 187.609 s with some resources skipped.

The combined four-hart renderer also transfers ownership of large response
bodies into WebCore data segments. The local browser regression passed,
including 190,350 shared bytes, visible CSS and PNG content, interaction,
container queries, cancellation and Back. The host HTTP suite passed.
On live gp.se, 1,016,055 bytes avoided a copy at the subresource handoff.
Twelve remote font sources were declined after the resource timeout.
There was one page style pass with 2,091 updates and no further pass in
layout. First text arrived at 5.085 s and 22 links at 13.013 s. Full
paint took 294.463 s including 221.199 s parsing and completing the page.
Tracked resource waits overlapped that time by 47.283 s. The screenshot
showed the masthead and headlines with a resource timeout warning. Host
load, content and requests differed across live runs. The tests verify
less work at two boundaries and do not establish an overall speedup.

Run the combined installed image with
`make -f tools/spicenet_harts.mk run-harts SPICENET_DIR=build/spicenet/alloc HARTS=4 DISK_IMAGE=build/spicenet/desktop-share.img`.

### Rolling parallel resource loading

The head scanner queues up to eight eligible same-origin URLs, with stylesheets
first. Three workers can fetch concurrently, leaving a fourth connection for
demand loads. When WebCore takes a validated response, the renderer reuses
that slot for the next URL. Demand loads remove matching queued entries.
The backlog holds URLs only. WebCore still controls script execution order.

The focused four-hart QEMU test held two stylesheets and a deferred script
until all three arrived. A fourth deferred script used the first script's
result to turn the test box green. The screenshot passed, each resource was
requested once, and the renderer reported four reuses and 24 ms of worker
wait. Cold navigation took 17.806 s including 9.666 s of frame setup and
7.634 s of parsing and script work. This local test does not measure a
gp.se speedup. The live benchmark ended before navigation.

Run the tested image with
`make -f tools/spicenet_harts.mk run-harts SPICENET_DIR=build/spicenet/alloc HARTS=4 DISK_IMAGE=build/spicenet/desktop-fast.img`.

### Network handoff and gzip buffers

Fetch workers share response slots with the renderer, which joins the worker
before taking the body. NetworkingCall posts a request with a buffer capability
and waits for the matching reply. It creates and deletes a reply port per
operation. This handoff alone does not establish zero-copy delivery throughout
the network stack.

WebCore now allocates gzip input storage only for compressed responses.
Three simultaneous identity responses avoid three 64 KiB reservations.
The host HTTP sanitizer suite passed with fixed and lazy streaming buffers,
buffered gzip, and uncompressed responses. Both modified transport sources
cross-compiled for purecap. The desktop-fast image predates this change.

### Private reply port per fetch

Version 3 of network.library appends RequestWithReply. WebCore opens
version 2 or newer and uses the new entry point when available. A fetch
owns one private port across sequential operations through close, including
redirects. Workers never share a reply queue. Older libraries and failed
port allocations fall back to Request. Both paths wait for the exact reply
before the stack request goes out of scope.

The QEMU network test passed DNS timeout followed by 32 status calls on
the same port, port deletion, TCP, TLS and certificate rejection. The
four-hart WebCore fixture passed overlap, one request per resource and
the final pixel check with lazy gzip allocation and private ports enabled.
It reported 19 ms waiting for workers and 24.367 s to cold paint versus
24 ms and 17.806 s on the previous build. This does not show a page-load
speedup. Frame setup took 13.263 s including a 6.545 s first style pass
with zero updates. Parsing and scripts took 10.270 s. Profile first-use
style initialization separately from subsequent navigations.

Run the paired kernel and image with
`make -f tools/spicenet_harts.mk run-harts SPICENET_DIR=build/spicenet/lazy HARTS=4 DISK_IMAGE=build/spicenet/desktop-lazy.img`.

### Detached speculative fetches

The renderer publishes a batch of up to sixteen same-origin URLs before
frame setup. Up to six workers across navigations claim requests using
atomic compare-and-exchange. When a fetch finishes, its worker immediately
checks for another URL, even while the renderer is initializing styles.
A demand load can claim an unstarted URL first. Each response is subject
to the existing 1 MiB speculative buffer limit. This trades extra memory
for overlap when earlier requests are slow.

Workers publish completion with release/acquire atomics. Each worker owns
a batch reference independent of the page, so cancellation and teardown
can release the renderer's reference immediately. Workers check the stop
flag between requests. The renderer forwards cancellation at checkpoints
and during waits. A synchronous WebCore demand load still needs its matching
result. It checks cancellation between short sleeps. Ordinary network calls
still wait for their own replies.

Run `make test-navigation-budget` for the host regression covering a stalled
first response, backlog progress, reuse, cancellation, late cleanup and
demand loads overtaking the queue. The `--parallel-only` mode of
`tools/test_spicenet_webkit.py` checks a cold navigation. The server holds
six requests until all arrive, then keeps the first stylesheet blocked
until the seventh request arrives. The test checks reuse counts, request
counts and the final color produced by the two deferred scripts.

The four-hart cold test passed with the worker-driven queue. All four
requests reached the server in the same logged second, each response was
reused once, and the final pixel check passed. Worker wait rounded to 0 ms.
The renderer-driven refill had delayed the fourth request by eight seconds
and failed the barrier. Cold paint took 18.481 s versus 18.659 s in those
single runs. These measurements establish overlap. Overall speedup remains unmeasured.

### WebCore small allocation reuse

The resident renderer now reuses exact-size newlib backend allocations
using the browser's lock-free cache slots. Each bin stores up to eight
original Exec capabilities. Sizes 64 through 127 and 135 through 511
in steps of eight for the latter range cover small and word-sized payloads
after newlib's 63-byte allowance. The table occupies 16,128 bytes on
purecap and retains at most 172,928 bytes of blocks. Allocation failure
drains available slots before retrying. Profiling builds log reuse and
backend misses by phase. Run `make test-browser-runtime` for host checks.

With no concurrent build, sequential four-hart QEMU runs of the 223-byte
parallel fixture measured 18.243 s to paint for the control and 16.895 s
with reuse. Frame setup went from 10.383 s to 9.801 s. Parsing and scripts
went from 7.186 s to 6.558 s. The updated build reused 10,551 allocations
during parser insertion and 2,265 during frame setup. All four responses
were reused and the pixel check passed. The first style pass still took
4.675 s. Renderer startup before navigation varied from 30.514 s to
33.105 s in this pair. Another cache run painted in 13.576 s after
26.613 s startup. These are local fixture observations and timing varies.

The tested profiling image is `build/spicenet/cache/desktop.img` with
the kernel in `build/spicenet/lazy/harts-4`.

### Synchronous response cancellation

The Aftonbladet homepage reproduced a load fault at address 0x2c8 in
CachedResource::response, called by SubresourceLoader::didReceiveBuffer.
The same fault occurred with a small page requesting a cross-origin
script whose response omitted Access-Control-Allow-Origin.

On SpiceOS, ResourceHandle::create starts delivery before returning.
The loader now attaches the handle on entry to didReceiveResponseAsync,
before response policy checks. Cancellation can then clear the client
before the completion handler tries to deliver bytes. The loader keeps
itself alive across creation and leaves the handle detached if the load
ended during the call. The change is applied in the isolated WebCore
source tree by tools/configure_webkit_spiceos.py.

Use tools/test_spicenet_webkit.py with --rejected-script to serve the
document and script on different loopback ports. The screenshot must
contain a green box from the following script and a rotated blue box.
The separate --live-host aftonbladet.se mode exercises redirects and
HTTPS against live content. Both modes save the guest log and screenshot.

The first live run after the loader fix reached layout and then trapped
on a misaligned capability store in _cairo_tor_scan_converter_create.
The installed libcairo.a predated cairo-1.18.4-pool-alignment.patch.
When reusing an older sysroot, rebuild Cairo with tools/build_webcore_cairo.py
before linking the renderer. The corrected store uses offset 1184 in
place of 1176 on this purecap build.

With both fixes installed, a four-hart live navigation to aftonbladet.se
reached paint without either trap.

### Parallel loading on GP

Use tools/test_spicenet_webkit.py with --live-host www.gp.se and --harts 4.
On a cold run the six-second prefetch deadline expired for all seven
requests. HTTPS prefetch now allows 24 seconds overall. Plain HTTP keeps
the six-second limit. A completed response can be consumed after the
network wait budget expires, subject to cancellation and validation.

The follow-up run reused two stylesheets and five scripts with zero
wait for those jobs. Other requests still cost 48.5 seconds and 12 font
sources were skipped. The 145.2 seconds reported for parsing includes
that network time and 57.1 seconds of parser finalization. Compare the
speculative counters separately from total time on changing live pages.

### Connection reuse and queued replies

On four-hart QEMU, the HTTP/1.1 fixture closed the document socket
without warning. The browser retried once and fetched nine subresources
over six sockets. All seven head requests were reused and two demand
stylesheets overlapped. The network.library v4 test queued four distinct
status requests on one port before consuming replies. The browser host
test canceled 64 outstanding replies and delivered 64 on the next page.

One live www.gp.se run with pooling reached preview at 3.155 seconds
and paint at 193.196 seconds. All 16 head requests were reused. The
renderer delivered 74 of 74 queued completions and reported 71 connection
checkouts with no stale retries. The earlier queue-only run delivered
28 of 75 completions and painted at 264.033 seconds. Live content and
host load varied. A completion may also report an HTTP failure.

The pooled run still spent 23.143 seconds draining the queue before
writer.end(). Layout took 40.499 seconds including two style passes.
The resource wait total of 36.503 seconds overlaps other phase timings.

### Whole-guest instruction counts

For the CHERI QEMU 7.2 plugin API, compile the counter on the host.
Use the exact kernel that will boot in the guest. The address and size of
each function can change at every link.

```sh
sdk=/home/daleto/cheri/output/sdk
desktop=build/spicenet
cc -O2 -shared -fPIC -I"$sdk/include" tools/webcore_guest_counts.c -o "$desktop/count.so"
symbols=$("$sdk/bin/llvm-nm" -S "$desktop/kernel.elf")
lock=$(printf '%s\n' "$symbols" | awk '$4=="Lock"{print $1 ":" $2}')
release=$(printf '%s\n' "$symbols" | awk '$4=="ExecMemoryFree"{print $1 ":" $2}')
python3 tools/test_spicenet_webkit.py --qemu "$sdk/bin/qemu-system-riscv64cheri" \
    --desktop "$desktop" --harts 2 --installed "$desktop/desktop-webkit.img" \
    --live-host www.gp.se --output "$desktop/guest-counts" \
    --qemu-option=-plugin \
    --qemu-option="$desktop/count.so,out=$desktop/guest-counts/counts.txt,lock=$lock,free=$release"
```

Use single-threaded TCG. The plugin weights executed translation blocks
by their instruction counts. The totals include boot, idle time and every
guest task. They estimate instruction mix, not elapsed time. The FP counter
covers 32-bit RISC-V OP-FP and fused operations. It excludes FP loads,
stores and software arithmetic helpers. The Lock and ExecMemoryFree
ranges exclude callees. Match these totals to phase timers and serial
lock diagnostics before attributing cost to a particular subsystem.

### Live GP layout measurements (two harts, instrumented TCG)

Each row represents one navigation to www.gp.se. Times are seconds.
The layout phase includes reply delivery between explicit updates.
The layout count covers completed layouts inside those updates only.

| Change | Async callbacks | Parse and scripts | Layout phase | Layout count | Navigation to paint | Guest instructions in Lock |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Baseline | 63/74 | 187.2 | 114.6 | 3 | 324.3 | 80.2% |
| Cached deadline | 74/74 | 182.2 | 119.7 | 6 | 327.6 | 68.9% |
| Cached deadline and reply batching | 74/74 | 222.7 | 87.7 | 3 | 338.5 | 70.1% |

The final run delivered 14 replies together in 1.056 seconds with zero
additional wait. Initial layout took 61.673 seconds and the follow-up
took 24.929 seconds. The preview appeared at 90.737 seconds. The browser
progress counter includes other resource activity beyond the async queue.
Callbacks include failures. Live responses, timing and instrumentation
vary, so these runs establish no end-to-end speedup.

ExecMemoryEnter accounted for 218 of 227 long-spin reports in the last
run. A single wait can generate multiple reports. Floating-point arithmetic
accounted for about 0.012% of guest instructions. Neither instruction
shares nor spin reports measure elapsed time. Heap timings overlap layout
and include preemption and time waiting for the allocator.

### Fixed HTTP parallel navigation (two harts, profiled WebCore)

Three samples from a stalled frame initialization showed hart 0 at
pthread_getspecific's atomic exchange with a return address in
WTF::AtomStringImpl::addLiteral. The gate address also matched the ELF
symbol after relocation. Kernel Lock counters exclude this user-space spin.

| Cumulative change | Navigation to paint | Speculative replies reused | Timeouts |
| --- | ---: | ---: | ---: |
| Cached deadlines and reply batching | 35.281 s | 5/7 | 2 |
| Empty slab scrubbing outside the allocator lock | 18.315 s | 4/7 | 3 |
| Fast pthread key reads and sleeping gate | 17.913 s | 5/7 | 2 |
| Start workers after frame initialization | 16.858 s | 7/7 | 0 |
| Same build repeated | 12.464 s | 7/7 | 0 |

Only the last run passed every --parallel-only assertion including
refilling a worker before first.css finished, overlapping the two demand
loads, socket reuse and checking the painted pixels. A separate slab-only
run was stopped after 95 seconds in the spin loop. Host load varied and
some earlier tests ran concurrently. This fixture has a 459-byte document
and deliberate server barriers. It measures worker scheduling and cannot
predict a full news page load time.

### GP queue and registry measurements, December 29

On four-hart single-threaded TCG, two live GP navigations returned
971,932 HTML bytes and 968,651 characters. Both used the same kernel.
The first run included request prioritization. The second added sleeping
pthread registry gates, deferred image admission after the foreground wait
budget, and the current parser-end stylesheet wait.

| Seconds | First run | Second run |
| --- | ---: | ---: |
| Main fetch | 24.9 | 14.1 |
| Frame setup | 16.6 | 5.5 |
| Parsing and scripts | 286.3 | 136.7 |
| Layout | 27.6 | 65.8 |
| Navigation to paint | 357.4 | 225.4 |

During the first run two groups of hart 0 register samples roughly 30
seconds apart showed the PC or saved PC at 0x8666f260. The profiled
renderer loaded with a slide of 0x82240000. ELF address 0x442f260 was
the atomic exchange in ConditionWait, reacquiring the registry gate.
Render-tree work during parser completion measured 104.6 s in that run
and 10.8 s in the second. Host CPU pressure and network timing varied.
These single observations cannot isolate a speedup for any one change.
The second screenshot showed GP's navigation and headlines. Background
loads were still pending when the test stopped at paint.

The subsequent Exec task-storage cache is separate from those timings.
Run `make test-newlib-locks-host test-navigation-budget test-exec-deadlines`
to exercise wake handoff, priority, image deferral, and storage isolation.

With the task-storage cache, the installed desktop snapshot returned
972,715 bytes of GP HTML. It published a preview at 4.1 s, article links
at 11.9 s and the WebCore viewport at 201.3 s. Parsing and scripts took
119.3 s including resource waits. Layout took 62.8 s, including a 23.6 s
follow-up after eight callbacks. The final screenshot showed the masthead,
navigation and headlines. Background jobs remained pending. The separate
local delayed-image test painted at 9.3 s, then showed both GIF and WebP
pixels without reload. These are individual timings on a shared host.

### Progressive layout and remote font fallback (December 29)

The renderer now checks parser completion and blocking stylesheet readiness
before waiting for more callbacks at parser end. The first layout can reuse
styles from Document::finishedParsing(). Each background refresh also takes
one additional batch if replies arrive during the first batch. The current
HTTP transport rejects binary font MIME types, so uncached remote font
sources fall back before a request is queued.

Two-hart CHERI guest measurements on www.gp.se, in seconds

| Measurement | Previous renderer | Deferred callbacks | With font fallback |
| --- | ---: | ---: | ---: |
| Document characters | 977952 | 960348 | 976995 |
| Parser and scripts | 91.507 | 102.869 | 139.581 |
| Tracked resource waits, overlapping | 27.642 | 36.473 | 50.735 |
| Style resolution during initial layout | 7.871 | 0.169 | 0.354 |
| Initial layout phase | 33.593 | 23.017 | 35.581 |
| Navigation to paint | 145.896 | 142.656 | 200.663 |
| First background layout | unmeasured | 17.808 | 0.306 |

The two revised runs reached layout without a pending full style rebuild.
Both updated 76 entries in the first layout style pass. The previous run
updated 2110. The final run declined 24 font sources and timed out on some
resources. The initial capture showed rectangles over the masthead that
cleared on refresh. The earlier capture had the reverse sequence. These
live pages, batches and host timings differ. Overall speedup and complete
visual correctness remain unverified.

The full local browser suite passed, along with the delayed WebP and GIF
fixture, the unsupported remote font check and the navigation budget tests.
Logs are under build/spicenet/viewport/installed, build/spicenet/pass1/gp
and build/spicenet/pass2/{gp,pictures,suite}.

### Joining speculative downloads at renderer checkpoints

The two-hart parallel fixture issued seven speculative requests and two
demand requests. The previous renderer waited 1,743 ms directly for
prefetches and took 5,402 ms to paint. With asynchronous handoff the same
fixture joined all seven replies, waited 312 ms in the queue, spent zero
time waiting directly on an individual prefetch and painted in 2,152 ms.
The strengthened fixture adds a stylesheet-blocked inline script. It
exercised one stylesheet resume, delivered all nine replies in the queue,
waited 215 ms and painted in 1,435 ms. Host scheduling varies between runs.

The intermediate queue-only and tokenizer-only builds reported successful
paint for a blank 480-pixel GP document. The timer for scripts waiting on
stylesheets had no event loop to service it. Both parser changes are needed.
The guest with both fixes logged one stylesheet resume and a 29,416-pixel
page. Initial and refreshed viewport captures were identical and showed
the GP masthead and headlines. The navigation took 171.119 s including
122.748 s parsing and executing scripts, with 52.287 s of overlapping
resource waits. Some resources exceeded the budget. The preceding complete
run took 200.663 s with a slightly different document and host load.

The live screenshot check rejects a uniformly colored content region.
It cannot establish that all offscreen pictures loaded. The local
`--early-frame` fixture checks a blocked external script followed by
4,200 buffered comment tokens and a second script that changes a visible
color. See build/spicenet/pass4/early and build/spicenet/pass5/{gp,general}.

### Live frame ownership during background repaints

Workbench and WebCore revision 10 use two surfaces while displaying a live
page. The previous descriptor pointed to the same storage Cairo could
overwrite during a refresh. On the two-hart GP run in build/spicenet/pass9/gp
the first and refreshed screenshots had identical pixels in the viewport
rectangle from (80, 140) to (600, 365), excluding the right and bottom
edges. Both showed the masthead and headlines. The snapshot arrived at
39.352 s and navigation to paint took 151.396 s. Parsing and scripts
accounted for 101.858 s, including 22.732 s of tracked waits. Layout took
28.411 s. The previous run took 156.600 s on a different document. These
live timings do not establish a performance improvement.

The delayed-image fixture in build/spicenet/pass9/pictures checked that a
fixed strip remained visible during the sampled updates and that both WebP
and GIF appeared. It does not cover every frame or offscreen image.

### Full response pool and parser callback timing

The host regression holds one transfer, fills all 64 slots with images
and then submits a stylesheet. The prior queue started another image
before the stylesheet. The revised queue lets the stylesheet take an
unclaimed image slot. Both progressive and synchronous tests received
all 65 callbacks, including the displaced image exactly once.

The GP run in build/spicenet/pass10/gp reported 23 waiting-list admissions
and zero promotions. Navigation took 159.388 s. Of 106.054 s in the parser
phase, direct writer insertion took 23.650 s, writer end took 5.374 s,
explicit stylesheet script resumes took 0.340 s, 31 reply callbacks took
41.604 s and tracked waits accounted for 26.033 s. The slowest callback
took 21.451 s. Document completion took 20.877 s, including 9.634 s in
style resolution and 8.526 s in render-tree commit. The document and
JavaScript timers can overlap the writer and callback timings. These
measurements cannot identify which callback caused document completion.

An experiment in build/spicenet/pass11/gp held 60 of 63 images until
the first idle poll. Navigation took 168.136 s and the first background
repaint delivered three replies versus ten in the preceding run. The
documents and network timings varied. We kept normal image scheduling.
The seven-image fixture in build/spicenet/pass10/pictures received each
image once, displayed the seventh image and the delayed WebP, and kept
the strip above them visible during sampled updates.

### Renderer memory fills and service lookups

The two-hart parallel fixture in build/spicenet/pass10/counted and
pass12/counted includes renderer startup. A TCG plugin counted guest
instructions by translated block address. The runtime address of
`wrapFullRebuild` minus its map address gives the relocation for each
build. Summing blocks starting in the renderer's `memset` range gave
1,383,167,577 instructions with the newlib byte loop and 47,243,622 with
aligned 64-bit stores. Initialization took 32.970 s and 7.400 s
respectively. Both guests passed the six-fetch parallel fixture.
These counts apply to a short startup-heavy test.

The first live GP test with the new fill routine stopped progressing at
105 s. Both harts repeatedly sampled in the service registry spin loop
from DOS calls. Successful lookups now use the published service table.
The networking fixture in build/spicenet/pass13/network passed startup
rollback and service checks from two client tasks. One GP boot failed to
acquire DHCP and was stopped. The fresh boot in pass13/retry showed
text at 3.757 s, a snapshot at 33.639 s and full paint at 126.535 s.
Document completion took 14.871 s including 6.836 s resolving styles
and 5.737 s committing the tree. Layout took 17.843 s. The previous
successful pass10 GP navigation took 159.388 s on a different document.
The comparison includes network and scheduling differences.

### CSS nesting context initialization

The two-hart parallel fixture in build/spicenet/pass13/baseline and
pass14/counted used the same kernel and HTTP fixture. Both verified six
concurrent fetches, queue refill and the two demand loads. TCG counted
120,670,779 renderer text instructions before the change and 106,316,388
afterward. The blocks attributed to symbols containing
`WebCore::CSSParser::` fell from 15,171,942 to 627,696. The two hottest
loops had stored one zero byte per iteration across 8,240 bytes on each
nesting context push. The revised constructor leaves initialization of
the vectors to their constructors. The test guest used a rebuilt
UnifiedSource-css-23 object with the patched header and existing objects
for the rest of the renderer.

Navigation took 13.281 s and 12.333 s on the instrumented fixture. The
live GP run in pass14/gp took 142.133 s versus 126.535 s in pass13/retry.
HTML fetch and tracked resource waits rose from 35.352 s to 47.643 s.
The first and refreshed masthead crops matched. This run showed a text
preview but no provisional graphical snapshot.

### Idle repaint and GP phase measurements (2026-12-31)

The 640 × 480 two-hart CHERI QEMU test used the pass32 renderer with the
current kernel and Workbench. Temporary counters recorded calls to
`lv_obj_invalidate`, completed frames, and the sum of LVGL flush rectangle
areas. These areas count pixels submitted to the backend. A bounding box
used for a GPU flip can be larger. A QEMU plugin counted entries to
`paintSession`, both `LocalFrameView::paintContents` overloads, renderer
`nanosleep` and `spiceOSPoolSweep`.

With the old Workbench grid code and the same kernel and disk contents,
the final 6.238 s had 64 UI polls and 64 frames. The 12 visible file
buttons accounted for 768 of 792 invalidations. LVGL submitted 5,369,337
pixels across those frames, about 27% of a 640 × 480 display per frame.
The largest individual flush covered 7,663 pixels. Clearing the hidden
flag on already visible buttons caused this work on every UI poll.

With the visibility guard in `GridDraw`, the settled desktop had no
invalidations or frames over six seconds. DHCP changed one 25 × 25 area.
The local `about:webkit` navigation entered `paintSession` once and each
`paintContents` overload once. During the next 16 seconds the renderer
recorded roughly 61 sleeps and one sweep per second with no further paint.
Seven complete two-second LVGL intervals after presentation contained
zero invalidations and zero flushed pixels. The `--idle-check` test reads
the existing Workbench counters without the temporary instrumentation.

One live www.gp.se navigation displayed preview text at 1.890 s, 24
article rows at 2.289 s and the first WebCore frame at 79.183 s. The
renderer reported these elapsed times for 975,953 HTML characters.

| Phase | Seconds |
| --- | ---: |
| Main fetch | 3.211 |
| Preview | 0.126 |
| Frame setup | 2.899 |
| Parsing and scripts | 53.060 |
| Layout | 16.195 |
| Painting | 3.596 |

Parser insertion took 6.078 s and parser completion took 46.963 s.
The stylesheet script resume path accounted for 23.369 s. Document
completion took 16.132 s, including a 9.844 s style pass and 4.288 s of
render tree work. Script response delivery included a single 6.976 s
callback, with 6.527 s in bytecode generation. These nested timings
overlap. The renderer charged 0.078 s to its resource wait budget.
Fetch workers ran concurrently. These wall times do not measure CPU time.

After the first frame, 56 replies triggered a single background repaint
(1.500 s delivery, 4.140 s layout, 1.728 s paint). Two images returned
HTTP 403. The next three complete two-second display samples were quiet.
This single live run cannot isolate the speedup from the grid fix.
