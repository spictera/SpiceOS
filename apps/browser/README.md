# SpiceWeb: DOM and CSS preview

Open **Web** on the desktop or **Web Browser** in the Workbench menu.

The Workbench build fetches missing browser dependencies at the revisions
in [the source lock](sources.lock.json). Run `make fetch-browser-sources`
to fetch and prepare all pinned browser sources explicitly.

The browser now builds a retained HTML5 DOM using upstream LibDOM/Hubbub and
selects computed styles with upstream LibCSS. Linked, embedded and inline CSS,
imports, selector specificity, inheritance and viewport media queries are connected.
Native custom properties now cascade per element and supply `var()` values to
LibCSS, including inherited values, fallbacks, cycles, inline declarations and
`!important`. Variable expansion preserves token boundaries and has bounded output
and recursion. Repeated expanded declarations use bounded parsing caches.
The LVGL box bridge displays block/flex/grid layout, generated content, text, links, PNG/JPEG images,
colors, spacing, borders and CSS dimensions. HTTP and verified HTTPS are supported.

Native grid supports fixed, percentage, `em`/`rem` and fractional tracks,
integer `repeat()`, `minmax()`, `auto-fill`/`auto-fit`, numeric lines/spans, gaps,
implicit rows/columns, rectangular named template areas, and row/column auto-placement. Grid tracks are bounded to
32 columns and 128 rows. Intrinsic sizing remains approximate; named lines,
subgrid and the complete CSS grid sizing algorithm are pending.

`::before` and `::after` retain their own computed styles and boxes. String and
`attr()` content, quotation marks, and basic scoped `counter()`/`counters()` with
decimal, alphabetic and Roman numbering render natively. Generated images,
custom counter styles and the complete counter-scope algorithm are pending.

Used `@font-face` families load through the existing asynchronous HTTP/verified
HTTPS worker before layout. Native FreeType renders TrueType, OpenType/CFF and
WOFF1/WOFF2 (including Brotli and transformed tables) with family/style/weight matching,
source fallback, kerning and bounded per-size glyph caches. Explicit EOT and SVG
sources are skipped before downloading; failed
supported sources advance to the next source before using bundled fallback fonts.
HarfBuzz supplies OpenType substitutions/positioning and FriBidi supplies Unicode
bidirectional run ordering. Complex single-line text uses shaped glyph IDs,
advances and mark offsets; bundled DejaVu supplies a native fallback face.
Paragraph wrapping still needs cluster-aware line breaking and shaping at each
line boundary; multiline preformatted text currently uses character rendering.
`unicode-range` subset matching and variable-font axes remain pending. Font resources are limited to 8 MiB, WOFF expansion to
32 MiB and font sizes to 512 pixels.

This remains a partial CSS renderer. Floats, margin collapsing, full inline
formatting, advanced positioning, background sizing, forms and
cookies are pending. Modern WordPress pages can still differ substantially from
Chrome where layout or Web APIs exceed the supported subset. The custom-property
extension does not yet implement `@property`, custom-property `revert`/cascade
layers, animation tainting or escaped identifiers.
Media queries use the viewport at page load; reload after resizing to reselect them.

JavaScript executes natively in QuickJS-ng without JIT or host services. The
current Web API subset includes ordered inline/external classic scripts,
LibDOM-backed element creation/tree mutations, attributes/text, basic selectors,
class lists/style properties, promises/microtasks, load events, bubbling click
listeners with `preventDefault()`, timers and animation-frame callbacks. DOM
mutations trigger fresh style selection/layout on the UI task. External scripts
use the existing verified HTTPS worker with JavaScript MIME validation.
The DOM bridge provides document location, same-document script history,
basic HTTP URL parsing, query-parameter reads, child-list observers, attribute
selector operators, body-context HTML fragment insertion, and bounded in-memory
storage for the active document. `crypto.getRandomValues()` reads the SpiceOS
entropy device into integer typed arrays. Same-window `postMessage()` supports
JSON data with target-origin checks. Module entry scripts run
after the first paint. External modules currently require the document origin
and a self-contained bundle.
Selector queries can filter on a required attribute in LibDOM before running
the remaining predicates in JavaScript. Module evaluation is bounded separately
from compilation. Bundles of at least 1 MiB have a 10-second startup budget.
The Workbench poll runs one due timer at a time, with a 1.5-second callback
limit and a separate budget for Promise jobs.
Scripted network requests support asynchronous, credential-free XMLHttpRequest
GETs with text or JSON responses. Cross-origin requests check both the response
origin and preflight approval for supported custom headers. Request bodies,
redirects, and credentialed requests are outside this profile.

Scripts run after the initial HTML parse, before first style selection; parser
blocking, `document.write`, module imports, full async scheduling, HTML fragment
serialization, Fetch, complete XMLHttpRequest, persistent origin storage and
the full browser object model remain
pending. Reflows can reuse up to 32 external stylesheets totaling 2 MiB for the
current document. They can still refetch fonts and reset scroll position.
At most 256 initial script elements run per page. Each script is limited
to 4 MiB source, the JS heap to 32 MiB and the native JS stack to 64 KiB;
interrupt deadlines stop runaway scripts. If QuickJS exceeds a deadline,
SpiceNet keeps the current DOM and stops further script downloads, callbacks
and queued data requests for that document. Ordinary script errors do not
trigger this behavior. Navigation or reload creates a fresh script context.
For pages with expensive scripts, select **Plain** before opening the URL
to skip them from the start. This describes the built-in engine. The
[WebKit build](webkit/README.md) has a separate JavaScriptCore runtime.

The retained DOM and JS wrappers share
node references until navigation. No filesystem/process APIs are exposed to JS.

### Chromium rendering references

Capture the reference browser at the same content viewport before comparing
layout. Node 22+ and a local Chromium installation are required:

```sh
node tools/browser_chromium_reference.mjs --url https://spictera.com \
    --width 526 --height 264 --out build/browser/chromium-reference
python3 tools/test_browser_chromium_reference.py
python3 tools/test_browser_variables_reference.py
python3 tools/test_browser_render_reference.py
python3 tools/test_browser_fonts.py
```

The recorder uses a disposable browser profile and saves `screenshot.png`, the
post-script `document.html`, and `layout.json` with resolved styles, element
rectangles, pseudo-elements, font status, resource URLs and exact viewport metrics.
Pass `--chrome PATH` to select Chromium; `--no-sandbox` is an explicit option for
test environments where Chromium's sandbox cannot run. Native image regression
fixtures include inline replaced images, and flex fixtures include inline elements
that must retain their flex-item boxes. These checks cover individual rendering
rules; they do not establish Chromium compatibility for complete modern sites.

## Build and use

```sh
make -j8 kernel.elf workbench.bin
make run DISPLAY_BACKEND=gtk
```

Address field examples:

- `about:welcome`: bundled welcome page.
- `about:javascript`: offline JavaScript demo. **Run again** updates the result and run count.
- `about:help`: current port status and usage.
- `file:/docs/example.html`: UTF-8 HTML read through dos.library.
- `https://example.com/`: a small live HTTPS page.
- `http://neverssl.com/`: a small plain HTTP page.

Bare hostnames default to HTTPS. The Go arrow and circular Reload arrow use
vector icons, with a blue pressed background and a one-pixel icon offset.
Back and Forward use the same button states; unavailable controls are dimmed.

Press Enter or Go. Back, Forward and Reload work for successful navigations.
Use **Plain** to browse with the browser's default styles.
This can make server-provided content readable when the site's styles depend
on JavaScript that could not run. The setting follows navigation. Plain view
skips scripts on newly opened pages and keeps links navigable.
Local links resolve through DOS; network links resolve against the final page URL,
including redirected URLs. History holds 12 entries. Unsupported URLs display an error and keep the existing page. The
fixture `pages/example.html` is installed only into the disposable test disk;
normal builds do not add files to the user's disk.

## Boundaries and memory

- `styled.c`: HTML5 DOM, stylesheet discovery/imports and LibCSS selector callbacks.
- `grid.c`: bounded grid track parsing, named-area validation and placement data.
- `javascript.c` / `dom_bootstrap.js`: QuickJS lifecycle, LibDOM bindings and Web API subset.
- `platform_runtime.c`: RTC/monotonic time and portable C services for scripting/shaping.
- `font.c` / `font_engine.c`: native web-font resources, FreeType faces and LVGL glyph caches.
- `css_variables.c`: per-element custom-property inheritance and bounded substitution.
- `patches/`: reproducible native LibCSS parser/cascade extensions, applied by builds
  and the source fetcher without resetting existing checkouts.
- `page_view.c`: computed-style-to-LVGL box bridge and image resources.
- `view.c`: browser controls, history and asynchronous resource orchestration.
- `http.c`: transport-independent HTTP/1.1 GET and URL resolution; HTML, CSS and
  image requests negotiate and validate their MIME types separately.
- `fetch.c`: worker task and networking.service transport through network.library.
- `runtime.c`: freestanding libc backed by Exec AllocVec/FreeVec. Aligned metadata
  retains CHERI provenance. The image worker also uses this allocator.
- `document.c`: legacy bounded-tokenizer adapter retained for parser regression
  tests and the shared responsive-image source selector.
- `compat/`: private freestanding headers. No host libc or iconv is linked.
- `netsurf.mk`: purecap builds of the pinned upstream libraries. The offline
  `generate_css.py` invokes LibCSS's own property-parser generator in the build tree.

Workbench uses a 256 KiB heap-backed, page-aligned stack with exact CHERI
bounds, separate from the fixed kernel and boot-module slots. DOM depth remains
bounded to 256 levels; style selection walks the tree iteratively and generated
counter state lives on the heap. This avoids the former 32 KiB stack overflow
that could corrupt the adjacent service registry during complex page selection.
The deep-DOM/font-fetch regression can be run with:

```sh
python3 tools/test_lvgl_qemu.py --browser-stack --accel tcg,thread=single
```

The GUI task owns the retained DOM, computed styles and widgets. Network reads
and image decoding run on the worker; message ports transfer completion ownership.
Only the GUI task calls LVGL. Linked styles load before creating the visual boxes;
used web fonts load before layout; images then appear progressively. Navigation can be queued while a resource loads.
The window remains interactive during network waits. Closing hides the window and
does not cancel its current request. Individual operations time out within 15
seconds, with a 45-second deadline per resource.

Network buffers grow until allocation fails. Local files remain capped at 32 KiB.
The browser libc keeps up to eight freed blocks per 16-byte size class through
2 KiB (about 1 MiB of cached payload). Reused blocks are cleared before reuse.
Each size class uses atomic masks to reserve and publish individual slots.
A preempted worker leaves other slots available. Workers check each candidate
once before falling back to Exec. Allocation failure tries to release the
cache before retrying Exec. `realloc` keeps an existing block when its capacity
already covers the request.
The DOM bridge bounds traversal at 20,000 nodes / 256 levels and stylesheet discovery
at 128 sheets, including imports. These are structural/memory safeguards rather
than the old 32 KiB HTML decode limit. LVGL box allocation now uses Exec instead
of its former 512 KiB static pool, with allocator regression coverage.

SpiceFS and the installer accept files up to 8 MiB without changing the v2 disk
encoding. Large file I/O is split into the block driver's existing 1 MiB requests.
Whole-file scratch buffers are allocated lazily on the heap, outside boot slots.
The filesystem slot is 0x410000 bytes, networking starts at 0x81410000, and the
8 MiB Workbench slot starts at 0x81500000. The physical heap begins after it at
0x81d00000. Linker/loader checks enforce these boundaries. Upgrade the kernel and
Workbench together; kernels with the old file/module limits cannot load this build.

## HTTP and HTTPS

The client supports Content-Length, connection-close and chunked response bodies,
up to five redirects, relative URLs and partial network reads/writes. It advertises
`gzip, identity` and decodes gzip after removing HTTP chunk framing. It rejects
unsupported content/compression, conflicting length headers, incomplete responses
and responses beyond the available memory or header limits. HTTPS
redirects to HTTP are refused. There are no cookies, authentication, HTTP/2,
IPv6 or Brotli/deflate content decoding yet. Inline PNG/JPEG images are fetched as subresources. This is a text-layout
preview; a successful fetch does not imply full compatibility with modern CSS or JS.
HTTP framing follows [RFC 9112](https://www.rfc-editor.org/rfc/rfc9112.html).

TLS uses networking.service's existing certificate, hostname and UTC date checks.
The service enables P-384 certificates, SNI for virtual hosting, and TLS 1.2 extended master secret support.
`certs/roots.pem` contains all 118 roots in the pinned Mozilla-derived bundle
from [curl's CA extraction](https://curl.se/docs/caextract.html). The networking
service accepts CA PEM input up to 256 KiB minus one byte. Provenance,
bundle checksum and certificate fingerprints are recorded in `certs/sources.json`.
The certificate data is MPL-2.0; see `certs/LICENSE.txt`. `certs/embed.py` generates
the C header offline. Builds do not download or silently update trust roots.

An optional `SYS/Prefs/browser-ca.pem` file replaces the bundled roots. It must
contain valid PEM certificates and be smaller than 256 KiB. Invalid overrides fail
HTTPS requests; the client never disables verification. This also lets local test
servers supply their own CA entirely through the disposable test disk, without
adding test roots to production binaries.

The HTTP layer is currently app-local. Its transport interface keeps it separate
from LVGL and Exec, so it can later move into http.library without moving widget
code into that library. Embeddable HTML rendering would have its own web-view API.

## Upstream sources

`sources.lock.json` records exact upstream revisions. The linked NetSurf components include `libhubbub`, `libparserutils`, `libdom`,
`libcss` and `libwapcaplet`; the gzip decoder additionally links uzlib as described below. The NetSurf core and LibNSUtils remain pinned for later port stages. Their existing COPYING
files remain with each project in `third_party/`; the linked parser/DOM/CSS libraries use MIT licences. NetSurf itself is GPL-2.0.

Vendored sources build offline. To obtain missing pinned checkouts explicitly:

```sh
make fetch-browser-sources
```

This requires Git and network access and refuses to replace an existing checkout
at a different revision. Perl generates the upstream entity and charset alias
tables. `generate_tables.py` also generates a case-insensitive linear element
lookup from upstream `element-type.gperf`, avoiding a host gperf dependency. No
handwritten replacement tokenizer or charset decoder is used. Upstream C sources
are otherwise unchanged. Capability-preserving memcpy/memmove are supplied by
the existing Workbench libc implementation.

## Validation

```sh
make test-browser-parser
make test-browser-http
make test-browser
make test-browser-network
```

Parser tests run against upstream sources with host ASan/UBSan, covering entities,
hidden scripts/styles, links, malformed input, repeated parsing and limits. Leak
Sanitizer is disabled because it cannot enumerate threads inside the sandbox.
QEMU tests use a fresh disposable disk, exercise real address-field keyboard
input, history, reload, relative/absolute links and local files, reject unsupported
schemes, and capture framebuffer evidence. HTTP tests use fragmented reads and
writes to check framing, URL resolution, redirects, truncation and limits. The
network QEMU test starts disposable HTTP/TLS servers, installs its CA only on the
test disk, and checks redirects, chunking, relative links, verified HTTPS, bad
certificate/size rejection and window responsiveness during a slow request. To retain evidence:

```sh
python3 tools/test_lvgl_qemu.py --browser --output /tmp/browser-evidence
```

## Next port stages

1. Replace the initial LVGL box bridge with NetSurf's full box/layout and redraw
   callbacks. DOM construction and CSS selection are now connected; full layout
   compatibility remains separate work.
2. Introduce offscreen surfaces and clipping in graphics.library as required by
   the real redraw interface. LVGL continues to own the browser's controls.
3. Connect NetSurf resource-fetch callbacks to the existing HTTP worker; add
   cancellation and general CSS/font subresource loading. HTTP framing, redirects, worker completion
   and verified HTTPS are already implemented.
4. Extract shared fetching into http.library. HTTP retrieves resources;
   embeddable HTML rendering would belong in a separate webview interface, useful
   to mail and other apps. Neither interface needs to expose LVGL internals.
5. Extend the QuickJS/LibDOM Web API bindings and implement parser-blocking and
   module script scheduling. Improve cluster-aware wrapping for HarfBuzz runs.
6. Add a general app loader/window interface to run the browser separately from
   Workbench. Directory separation alone does not establish process isolation.

To exercise a public page with the production trust roots (separately from the
local test CA):

```sh
python3 tools/test_lvgl_qemu.py --browser-live-url https://example.com/ --output /tmp/browser-live
```

The Swedish keyboard layout is selected under **Preferences → Keyboard** and is
saved per user; see [keymap settings](../../libraries/keymap/README.md).

A TLS log flag `0x00000008` means an untrusted certificate chain, rather than a
clock error. Expired certificates use `0x01`; future certificates use `0x0200`.
Failure logs include the chain depth, common name and current UTC epoch value.
The clock still comes from the QEMU Goldfish RTC. Certificate verification is
never bypassed. SHA-1 support is present to parse older self-signed trust anchors;
the default chain-verification profile continues to reject SHA-1 signatures.

The live `gp.se` test authenticates both `gp.se` and its `www.gp.se` redirect with
the full trust bundle. Gzip is supported, and network page buffers grow to accommodate larger pages. Full CSS/DOM rendering remains separate work. `https://example.com/` is a small live page verified with gzip in QEMU.

## Gzip decoding

`gzip.c` validates gzip headers, optional header CRC, each member's data CRC32 and
uncompressed size, including concatenated members. Raw DEFLATE decoding comes from
[uzlib](https://github.com/pfalcon/uzlib), pinned in `sources.lock.json` under the
zlib licence (see `third_party/uzlib/LICENSE`). Only `tinflate.c` and `crc32.c` are
linked; paranoid input checks are enabled. Upstream sources are unmodified.
The wrapper performs the framing and integrity checks itself rather than using
the upstream gzip wrapper, which leaves some checks unimplemented.

The fetch worker starts with 64 KiB of compressed-input space and 32 KiB of HTML space. Both buffers grow geometrically as needed, with one reserved byte to detect when decoding needs more space. Growth preserves received data and does not repeat the network request. The parser receives 4 KiB chunks so its input workspace does not scale with the entire page.
Buffer growth during fetching and gzip decoding run on the worker task. Both chunked and Content-Length bodies
are supported; corrupt, truncated, unsupported and allocation-failing streams fail before
HTML parsing. Other content encodings remain unsupported.

`make test-browser-http` now checks stored/fixed/dynamic DEFLATE blocks, gzip
optional headers, CRC/size corruption, every truncation of a sample, concatenation,
exact limits and randomized malformed input under ASan/UBSan. `make test-browser-network` additionally checks real gzip and chunked-gzip transfers,
checksum rejection and page-buffer growth in QEMU.

## Inline images

The tokenizer preserves `img` positions, alt text, and enclosing links. The viewer
fetches PNG and JPEG images through the same verified HTTP/TLS worker as
pages. Binary image requests explicitly negotiate image MIME types and permit NUL
bytes, while page requests continue to require HTML. Relative image URLs resolve
against the final page URL after redirects.

WordPress `data-src` / `data-lazy-src` and their `srcset` variants are supported
without JavaScript. A width candidate up to 440 pixels is preferred when present;
otherwise the source URL is used. If a responsive candidate cannot load or decode,
the original source is tried once. `noscript` duplicates are suppressed. Identical
source references share decoded pixels within a page. Images appear progressively,
with alt-text placeholders for failed or unsupported resources. Navigation during
an image request waits for that request, then stops loading the old page's images.
Closing the window remains responsive while requests run.

PNG decoding uses the already vendored LVGL LodePNG source, compiled with
private Exec-backed buffers instead of the GUI allocator/cache. JPEG decoding uses
a JPEG-only build of stb_image, including progressive scans. Its exact commit,
upstream checksums and the small CHERI pointer-alignment/null-return patch are
recorded under `vendor/stb/`. Both upstream licences are retained. PNG CRC/integrity
checks remain enabled. PNG input supports up to 8 bits per channel; JPEG supports
baseline and progressive scans. Source dimensions are limited
to 4096 by 4096, and output fits within 440 by 280 without enlarging small images.
Decoded image storage is released on navigation/reload, after deleting its widgets
and dropping decoder-cache entries. Unsupported inline formats (16-bit PNG, SVG,
WebP and GIF) show fallback text. CSS backgrounds and script-generated images are
not rendered; full WordPress styling still requires broader layout/CSS support.

Validation:

```sh
make test-browser-images test-browser-parser test-browser-http
python3 tools/test_lvgl_qemu.py --browser-images
python3 tools/test_lvgl_qemu.py --browser-live-url https://spictera.com --browser-live-images
```

Host image tests use ASan/UBSan to check color channels, alpha, resizing, unsupported
formats, and every truncated prefix of PNG/JPEG fixtures. QEMU checks actual red
and green framebuffer pixels, lazy/responsive sources, corrupt-image fallback,
and navigation/reload. The fixtures are generated test patterns, not website assets.

## CSS validation

```sh
make test-browser-css test-browser-runtime test-browser-http test-lvgl-memory test-exec-memory-host
python3 tools/test_lvgl_qemu.py --browser-css
```

The sanitizer-backed CSS test checks real HTML5 DOM construction, inline/external
stylesheets, redirect-relative imports, specificity/`!important`, inherited colors,
image dimensions, viewport media queries, import cycles and repeated destruction.
QEMU checks actual background pixels, flex-row placement, media-hidden content,
CSS image sizing, verified HTTPS styles/imports and navigation/reload. It also
boots the larger Workbench executable through the chunked filesystem read path.

### FreeType attribution

The native font decoder uses pinned FreeType 2.14.3 under the FreeType License.
Portions of this software are copyright © The FreeType Project
(www.freetype.org). All rights reserved. The license and notices are retained in
`freetype/FTL.TXT` and `freetype/LICENSE.TXT`.

### Native engine dependencies and display

Brotli 1.2.1, QuickJS-ng 0.18.0, HarfBuzz 15.1.0, FriBidi 1.0.18 and
musl 1.2.6 are pinned in `sources.lock.json`; only portable math/time routines
from musl are linked. The source fetcher verifies the checksum of FriBidi's
release-generated Unicode tables. License files remain in each upstream tree
(`COPYING`, `COPYRIGHT`, or `LICENSE`); FreeType and DejaVu notices apply as above.
`compat/math.h` and `compat/features.h` derive from musl's MIT-licensed headers.
The C++ build uses the host compiler's freestanding template headers (a host C++
compiler is required), with guest adapters and no host libc/libstdc++ linkage.

Task contexts preserve all 32 floating-point registers and FCSR across timer
preemption and hart scheduling. The QEMU memory regression deliberately
clobbers FP state in the scheduler to verify restoration on both harts.
The GPU queries QEMU display information and allocates the negotiated framebuffer
(up to 3840×2160); LVGL desktop/window bounds follow the actual dimensions.
`make run` retains the configured 1280×800 mode. To test that mode independently:

```sh
python3 tools/test_lvgl_qemu.py --accel tcg,thread=single --display-size 1280x800 --display-only
make test-browser-javascript test-browser-fonts test-browser-css
```

The bundled WOFF2 regression fixture was generated from DejaVuSans.ttf with
fontTools 4.68.0 and Brotli 1.2.1 and retains the DejaVu font license.
