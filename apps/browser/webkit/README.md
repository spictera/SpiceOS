# WebKit port activity

JSCOnly builds the WTF and JavaScriptCore archives for SpiceOS. A loaded
CHERI QEMU smoke application evaluated JavaScript, completed a full collection,
and evaluated a second script. See [the port status](STATUS.md) and
[the purecap audit](PURECAP.md) for the tested boundary.

## WebCore on the full Workbench desktop

The ordinary kernel and Workbench support WebCore. SpiceNet checks for
`/System/WebCore` when first opened. With the renderer installed, open
SpiceNet from the dock and enter a URL while the worker starts. Without it,
the built-in browser remains available. The existing 16 MiB disk is too
small for the renderer and stays unchanged.

Build and launch a separate 256 MiB desktop with the standard apps, WebCore
and DejaVu Sans. Use an existing renderer to skip the WebKit build.

```sh
make run-desktop-webkit SPICENET_RENDERER=build/webcore-network/keyboard/webcore.bin
```

Omit the override to build the renderer from source. Use
`make build-desktop-webkit` to install without launching or
`make test-desktop-webkit` to test the disk in a temporary QEMU snapshot.
Both accept the same override. Close any emulator using the image before
rebuilding. To start the already installed desktop without reinstalling,
run the following command.

```sh
make run-installed DISK_IMAGE=build/spicenet/desktop-webkit.img
```

After installing the full WebKit image, `make run` prefers it when present.
An explicit `DISK_IMAGE` still takes precedence. The small-disk desktop
continues to work with `make run-standalone`.

### Checking the installed renderer and image loading

`make run` refreshes Workbench and keeps the installed WebCore binary.
After editing the renderer, use `make build-desktop-webkit` to refresh it.
For a prebuilt renderer, pass `SPICENET_RENDERER=path/to/webcore.bin`.
Close any guest using the disk before installing.

Revision 9 lets Workbench opt in to progressive image loading. The renderer
identifies image requests by WebCore's image Accept header. Once only images
remain, the renderer can paint without waiting for them. After parsing and
blocking stylesheets finish, a clean, paintable first layout can hand off late
requests along with images. Each refresh takes the ready replies and then
one more batch if workers finished during callback delivery. Both batches
share one layout update and repaint.
If the foreground wait budget expires, already accepted jobs may still finish. The remaining
queue slots can hold up to 64 additional images per navigation. Workers
cannot claim these deferred images until the renderer polls the idle page
after first paint. Workbench grants a separate refresh command
when replies are ready. The renderer then processes callbacks together,
updates layout and repaints the viewport. It checks for another batch after
250 ms. Navigation drops outstanding handles before replacing the page.
Older Workbench versions keep the original synchronous handoff.

To check both HTTP delivery and decoded WebP and GIF pixels on the
installed desktop, use a fresh output directory and a matching kernel.
The local server holds the WebP response until first paint. Compare
`painted.ppm` with `updated.ppm` to see the image appear without a reload.

```sh
python3 tools/test_spicenet_webkit.py --qemu "$QEMU_SYSTEM" --desktop . \
  --installed build/spicenet/desktop-webkit.img --image-formats \
  --output build/spicenet/image-check
```

The `WebCore async` line counts renderer callbacks. `images` counts
successful image HTTP responses delivered to the callback, including
responses whose clients have since cancelled. `failed` includes transport
errors and non-2xx statuses. `unsupported` and `timeout` are subsets of
failures. `discarded` counts outstanding requests when the queue closes.
The counters exclude synchronous and speculative fetches. Only a pixel
check confirms decoding and painting.

### CPU usage under CHERI QEMU

The browser UI and the SpiceNet.WebCore worker are separate guest tasks.
The default kernel parks harts numbered 2 and above (`MAX_HARTS` in
`exec/smp_config.h`). The installed desktop requests four harts by default.
Use `QEMU_SMP=2` to match the default browser tests. All guest harts share one
host execution thread. Keep `-accel tcg,thread=single` with this CHERI QEMU
build because its tagged memory implementation is unsafe under MTTCG.

The renderer rechecks available worker capacity before delivering a
batch, after refilling a slot from the backlog, and before returning an
idle refresh request. This lets ready transfers overlap callbacks even
when speculative workers previously occupied every worker slot. Once a
worker runs out of speculative jobs it can claim queued demand requests
on the same thread, even while the renderer is inside a callback. The
`inherited` counter in `WebCore workers` counts these demand transfers.
The batch retains the native pool until the last worker exits. DOM,
style, layout and painting remain on the renderer task.

For a four-hart experiment, use the separate kernel target with an
installed browser image. Set `HARTS=2` for the comparison run.

```sh
make -f tools/spicenet_harts.mk run-harts HARTS=4 DISK_IMAGE=build/spicenet/desktop-links.img
```

The target compiles kernel objects into `build/spicenet/harts-4` and
boots QEMU with the matching CPU count. The linker reserves one boot
stack per configured hart. To run the automated tests, build with
`make -f tools/spicenet_harts.mk HARTS=4` and give
`tools/test_spicenet_webkit.py` the options
`--desktop build/spicenet/harts-4 --harts 4` alongside `--installed`,
`--qemu` and `--output`. Keep the same renderer and disk image for both runs.

### Slow pages and Plain mode

Revision 7 enables **underlined article links** after the HTML download
passes validation. A heading or paragraph needs one HTTP or HTTPS target
covering all its non-whitespace text. The renderer resolves relative links
using the final URL after redirects and the first HTML base URL. It skips
credential-bearing URLs, same-document fragments and destinations that
exceed the browser's URL buffer.

Selecting a link queues the destination, stops new resource requests and
asks the interpreter to interrupt. The renderer checks for cancellation
between frame setup stages, between chunks of 16,384 UTF-16 code units, and before layout
and painting. An in-flight network or WebCore call can still delay the
switch. Back returns to the source page. The serial log records when links
become available and reports frame setup, parser insertion and finalization
timings. The slowest chunk measurement excludes tracked resource waits.

Revision 6 builds on the read-only text preview introduced in revision 5.
It scans up to 384 KiB of decoded HTML during full navigation. It replaces
the initial text with headings and paragraphs from article or main content
as they arrive, appending up to 24 rows. The preview ignores CSS and
script changes. In revision 6 links only work on the full page.
The serial log reports each update with `article_ms` and the row count.

When the article preview fills all 24 rows, the renderer keeps it visible
until the final graphical paint. This avoids forcing layout and painting
a partial document during parser insertion. Shorter previews still allow
the provisional graphical frame. The `--early-frame` guest test covers both paths.

After frame initialization, the renderer can start up to six concurrent
HTTP or three HTTPS requests alongside parsing. The
preview scanner considers the first sixteen stylesheet candidates and
sixteen deferred or async classic scripts in the head. The queue holds
sixteen same-origin URLs, with stylesheets first. A base URL or a detected CSP meta tag disables speculation. Workers only fetch
bytes. WebCore still controls script execution and CSS application.
HTTPS prefetch has a 24-second deadline and HTTP has six seconds. Each request
has a 1 MiB limit per buffer and does not follow redirects. Reuse requires an exact URL match,
a 200 response and an expected MIME type. Failed speculation falls back
to normal loading within the remaining resource budget.

When an asynchronous ResourceHandle matches an unfinished prefetch,
the renderer reserves a reply slot and returns to parsing. Parser checkpoints
and idle polls transfer the validated body exactly once. Workers retain
only the native batch, so navigating away can release WebCore handles
while a fetch is still running. A ready hit can still complete immediately.
Explicit synchronous API calls and requests that exhaust both the response
pool and waiting list retain the fallback path. The parser can also wait
for blocking resources at completion.

The `joined` field in `WebCore async` counts prefetched responses delivered
through the reply queue. These are included in both queue completions and
speculative reuse. The serial line
`WebCore speculative` reports starts, reused responses and renderer time
waiting for requested workers. Detached workers release their own batch references on exit.

During full navigation the purecap JavaScript interpreter checks elapsed
time at entry and every 256 bytecode instructions. The limits are 1.5 s
per outer call and 4 s cumulatively, excluding tracked resource waits.
The Plain button also requests interruption. Parsing, compilation and
native functions can exceed these intervals. Interrupted scripts can
leave parts of a page unavailable. Rebuild the JavaScriptCore interpreter
as well as the renderer and Workbench when upgrading from revision 5.

After one second Workbench can show an initial text preview. Revision 5
stops at the first batch within 256 KiB. Revision 6 continues looking
for article rows. Both previews and the full parser share one download.
The serial log records `preview_ms` and `paint_ms` from dispatch, excluding
browser startup. The `resources` timer includes synchronous waits and
overlaps parser, script and layout timings.

Full HTML navigation checks cancellation between synchronous writer calls.
The first call takes up to 1,024 UTF-16 units. Subsequent chunks double
after less than 50 ms of work and halve above 100 ms, within 512–16,384
units, shortened at surrogate boundaries and the document end. Tracked
network waits are excluded from that decision. An individual writer call
or document completion can still block for longer. The SpiceOS parser
patch resumes buffered input synchronously after a blocking script.
Otherwise the tokenizer can schedule a continuation timer that never
fires on this port. When a stylesheet unblocks a script, the renderer
also services its zero-delay timer after the resource callback returns.
The `WebCore parser stylesheet resumes` line counts these checkpoints.
Rebuild WebCore when updating the patch. The
`--early-frame` test holds a script during provisional paint and checks
that a second script past the 4,096-token yield checkpoint also runs.

The `WebCore slices` line reports calls, calls over the target, first-call
work and tracked waits in insertion and completion. A profiling build
also reports `parser-insert` and `parser-end` separately. The realloc
counter measures calls to wrapped newlib `_realloc_r` across the renderer,
including worker activity. It does not measure total allocation time.
The profiling renderer also logs `WebCore stages` for phases that enter
document or frame-loader completion, CSS resolution or render-tree commit.
Times are inclusive. For example, `document_ms` can include `style_ms`,
`tree_ms` and `loader_ms`. Calls nested within the same timer count once.
The first eight outer resolver calls per phase get a `WebCore style-pass`
line. `updates` counts element and text entries returned to the caller,
not every node inspected. `roots` counts update roots. `paused` and
`resumed` identify a resolver requesting and returning from interleaved
layout. `prior_invalidations` counts positive layout dependency checks
so far in the phase. These checks cover container and positioning
dependencies, but other changes can also invalidate styles.
`WebCore pre-layout` reports pending recalculation, a pending full rebuild,
missing styles and stylesheet readiness before the explicit layout call.
The profile also reports the following measurements.

* `WebCore writer` times synchronous HTML insertion, the call to
  `writer.end()` and explicit attempts to resume stylesheet-blocked
  scripts. These intervals include any WebCore work they trigger.
* `WebCore render slices` reports foreground progressive navigation.
  When a resource callback reaches the end of the main HTML parser, it
  retains that parser and returns. The queue releases the response slot,
  refills it, then resumes completion before delivering another response.
  `completion` counts these handoffs and `completion_ms` measures them
  separately from reply delivery. Both are included in navigation time.
  Detached or cancelled parsers are released without finishing.
  The `style`, `tree` and `layout` counters record cooperative yields.
  Every eight traversal checkpoints the renderer checks a 32 ms target,
  services native transfers and yields the task if due. The scheduler
  preserves traversal state on the task stack. It cannot dispatch another
  WebCore callback into the unfinished walk. A single expensive node,
  script or layout operation can exceed the target.
* `WebCore workers` samples the queue at parser insertion, parser completion
  and first paint with background loads. `running` counts outstanding fetch
  workers across pages, including blocked workers. `limit` is the current
  queue's cap. `runnable` counts published jobs awaiting a claim. `ready`
  counts completed replies awaiting delivery. `deferred` counts image slots
  held until idle, `backlog` counts requests waiting for slots and `prefetch`
  counts unresolved joins. The counters are sampled independently. They do
  not measure hart utilization.
* `WebCore slow reply` records callbacks lasting at least one second,
  with worker counts on entry and exit. `new_fetches` counts demand
  transfers started by this pool during the callback. A zero value can
  mean existing transfers were still in progress. A callback can run
  parser, JavaScript and style work on the renderer task.
* `WebCore reply stages` pairs with a slow reply by its submission
  `order` within the navigation. The reply logs its decoded byte size and
  kind (0 stylesheet, 1 script, 2 image, 3 other, 4 error). No URL or
  script text is logged by these probes. `blocking_ms` and `deferred_ms`
  measure the HTML script runner's load and end-of-parsing paths.
  `pending_ms` measures pending script processing. `evaluate_ms` covers
  classic script evaluation, including global initialization
  (`globals_ms`) and program code cache lookup, parsing and bytecode
  generation on misses (`bytecode_ms`). `execution_ms` is the interpreter
  budget timer. These times overlap and include scheduling delays.
  `programs` and `chars` count program code requests and source code
  units. A reply can release several scripts or resume buffered HTML
  parsing after the timed script runner returns.
* `WebCore parser replies` times the renderer's resource callbacks through
  parser completion. It reports cumulative delivery time, the slowest
  callback and its HTTP status (zero for a transport error). A callback
  can resume parsing and run style resolution. Its time overlaps those
  stage timers. Worker transfers and sleeping between replies are excluded
  unless they happen concurrently with a callback.
* `WebCore delivery` groups those replies by response MIME type and
  separates transport and HTTP errors. Each row gives the byte count,
  total and longest callback times, plus inclusive document completion,
  style, tree, layout and script times. These stages can nest. Do not
  add them together or infer CPU time from elapsed callback time.
* `WebCore frame-layout` counts outer calls to
  `LocalFrameViewLayoutContext::layout(bool)` by phase. This time is
  inclusive and can overlap style work.
* `WebCore layout-round` times each explicit document flush. The initial
  call is round zero. `layouts` and `layers` are deltas of WebCore's own
  completed layout and layer position counters for this view. A pending
  timer on entry does not imply a timer fired. Check the completed counts
  to distinguish cheap redundant calls from actual layout passes.
* `WebCore layout-replies` measures servicing resources between rounds.
  `wait_ms` is part of this interval. Callback execution can consume
  additional time.
* `WebCore background repaint` reports the number of callbacks and
  separate milliseconds for delivery, layout and paint. These costs occur
  after the navigation paint marker.
* `WebCore heap` reports cumulative elapsed microseconds inside the
  renderer's newlib backend allocation and free calls, including lock
  contention and preemption. The guest timebase is 10 MHz. Concurrent
  calls overlap. Cache hits and direct allocations outside those wrappers
  are excluded.

The renderer caches up to eight zeroed blocks per exact backend size.
With newlib's 63 bytes of overhead, the bins cover payloads of 1 through
192 bytes and multiples of eight through 1024 bytes. Reuse preserves
the original Exec capability and bounds. All 296 bins together can retain
806,592 requested bytes plus allocator overhead. The renderer trims the
cache on allocation failure and at shutdown.

The renderer supplies its own `memset` and `memcpy` in `renderer_main.c`. The app
object precedes the static newlib archive. Keep `-ffreestanding -fno-builtin`
on this translation unit so the compiler cannot replace a fill or copy loop with
a recursive call. `RendererFill.h` handles unaligned edges with bytes
and uses aligned 64-bit integer stores inside the requested range.
This intentionally clears capability tags. `RendererCopy.h` copies aligned
whole words with capability loads and stores to preserve tags. Partial
words and copies with differing alignment use byte operations. Run
`make test-browser-runtime` for alignment, value and boundary tests.

The probes wrap calls crossing object-file boundaries. Recheck the symbols
in `CompletionProfile.h` when upgrading WebCore or libc++.
The renderer also wraps WebCore's font request entry point in
`renderer.cpp`. The current WebCore HTTP subresource transport rejects
binary font MIME types. The renderer declines uncached HTTP(S) font
sources before scheduling network work. Local sources, data URLs and
recognized cache hits continue through WebCore. When the transport gains
font support, enable `SpiceOSFetchSupportsRemoteFonts` and update the
fallback check in the image fixture. The 45-second wait limit still applies.

### Shared storage and scheduling

The renderer, Workbench and network service are separate tasks. The
network service writes through a caller-supplied buffer capability. The
caller waits for the matching reply before reusing the request. TCP still
copies from its receive ring, and TLS and gzip process the bytes. The
renderer's gzip decoder uses zlib's table-driven inflate; uzlib's
bit-by-bit decoder dominated subresource CPU on the emulated guest. Up to
six workers fetch speculative resources after WebCore initializes its
frame. WebCore takes ownership of each response after its worker publishes completion. DOM,
style, layout and Cairo painting stay on the renderer task.

During HTML insertion, ResourceHandle submits ordinary HTTP(S) loads to
a 64-slot queue. Workers claim slots atomically and perform the native
fetch and decompression. The renderer retains each WebCore handle, checks
completed slots after each writer call, and delivers callbacks there.
When the pool fills, a renderer-owned list can hold 128 more requests.
It stores URLs and callback metadata without reserving response buffers.
When a non-image request arrives at a full pool, the renderer can reclaim
an unclaimed image slot with an atomic compare-and-exchange. It moves the
image to the waiting list with its original arrival order. Workers keep
any transfers they have already claimed. Each completed slot admits another
waiting request, preferring non-image loads and preserving arrival order
within each priority. The queue logs the current waiting count, cumulative
admissions (`queued`), rejected admissions (`overflow`) and image slots
reassigned to non-image requests (`promoted`).
The queue shares the prefetch worker count. Cancellation releases the
renderer references without joining workers. Late responses are freed
when the last pool reference goes away. Workers check for pending
non-image jobs before claiming each image. The queue logs the number of
images admitted after budget expiry in `deferred_images`. Cancellation and explicit resource skipping
apply to those jobs too.

Workers publish completed slot indices to a per-navigation reply queue.
The renderer detaches each batch atomically and reverses it for delivery
in publication order. Dropping a navigation releases its handles and stops
new claims. Late replies stay with the discarded pool.

WebCore keeps up to two idle HTTP/1.1 connections across navigations
in a live renderer session with fixed trust roots. Reuse requires the
same hostname, port and TLS mode and a fully consumed length-delimited
or chunked GET response. Idle handles expire after 30 seconds. A stale
pooled GET may retry once on a fresh socket before any response bytes
arrive. `session_reused` counts checkouts, including stale ones.
`stale_retries` counts those retries. On network.library v4 workers can
submit closes to a shared reply port. Connect, read and write still
wait for replies on their own workers.

In progressive mode the renderer calls `writer.end()` after the last
HTML chunk. It checks for parser completion and blocking stylesheets
after each batch of replies, resuming scripts released by stylesheets.
Other modes drain callbacks within the resource budget before signalling
end of input. The queue stays alive through parser completion and layout.
Once parsing finishes with blocking stylesheets
loaded, a body, a render view and no missing styles, progressive mode
can go straight to layout using the styles resolved by finishedParsing().
A clean, paintable viewport can defer further callbacks to Workbench.
Otherwise the renderer can run up to four additional layout flushes as
callbacks arrive.
If parsing or blocking stylesheets remain unfinished after the resource
budget expires, the renderer allows up to 20 seconds of additional waiting.
That wait ends when both finish or only progressive images remain. At the
deadline each round also collects replies published during earlier
callbacks without waiting for more network traffic. Draining pending work
(`settle()`) keeps the enqueue hook active; `drain()` and `finish()`
close it. Finishing the queue fails any still-pending loads, and those
WebCore callbacks can arm the layout timer. The renderer therefore
finishes the queue before a final bounded layout flush: a layout timer
armed by a late callback or post-layout task never fires without a run
loop, and painting skips a view that still needs layout, which left the
page blank. The `WebCore async` line reports
accepted loads, callbacks delivered (including failures) and time spent
sleeping during that drain. The existing fetch path still handles
prefetch matches, queue overflow, explicit synchronous loads and loads
outside HTML insertion. TLS processing still runs in networking.service.

Run `make test-navigation-budget` for the worker lifetime test. The
`--parallel-only` QEMU test requires two media-qualified stylesheets
to overlap without prefetch, in addition to the seven prefetched URLs.
Rebuild both the WebCore port and renderer when changing these hooks.

For asynchronous subresource delivery, a WebCore data segment owns each
nonempty response body until its last reference is released. The fetcher
sizes the first allocation from the HTTP range or gzip size hint with a
1 KiB minimum. Chunked and unknown-length responses may still grow and
copy their accumulated bytes. Streaming HTML previews start with a 32 KiB
window. Profile field `shared_bytes` counts bytes handed off
without copying at this boundary. The main HTML document decodes directly
from the fetch buffer. UTF-8 conversion, subsequent decoding and display
composition are outside this counter.

For non-ASCII UTF-8 inputs over 1,024 bytes, the SpiceOS WTF overlay
decodes into a `StringBuffer<char16_t>` and transfers ownership to
`StringImpl`. Decoding still validates each sequence. When more than
a quarter of the allocation would be unused, the final string gets a
compact copy instead. The scalar decoder widens ASCII runs directly
because fixed-size `memcpy` probes become calls under `-fno-builtin`.
Rebuild the runtime overlay and WTF when changing this patch.

### JavaScriptCore parser scopes

The parser keeps ten scopes inline. Each scope stores up to six sets of
used variables inline, including temporary sets used while parsing possible
arrow parameters. The SpiceOS overlay constructs each empty set in its
destination slot. This avoids copying the 144-byte purecap set and clearing
the moved-from temporary. The stack growth policy remains unchanged.

The `--parallel-only` guest test checks the result of a closure with
shadowing, a default parameter and seven nested parentheses. The green
box requires the captured value to survive the return from the outer
function. Rebuild the runtime overlay and JavaScriptCore when changing
`spiceos-jsc-scope-in-place.patch`.

### Live frame ownership

Session revision 10 lets Workbench choose the next Cairo surface with
`paint_target`. A null pointer selects the inline session pixels. Once
LVGL displays that surface, Workbench allocates one alternate 1024 × 768
ARGB buffer (3 MiB). Each successful paint updates the LVGL descriptor
before Workbench selects the other buffer. Failed commands and clicks
without a repaint leave the displayed surface in place. The command
state's release/acquire handoff covers the target pointer and pixels.
This keeps background drawing off the displayed surface without copying
the frame or taking a lock. The provisional snapshot has separate storage.

Revision 12 can supply two taller surfaces with a row stride and height.
A resize can temporarily use the fixed surfaces while LVGL still owns
the previous band. If even the alternate fixed surface cannot be allocated,
the single-buffer fallback can show partial updates during a redraw.
The WebP and GIF fixture (`--image-formats`) checks a delayed image after
the initial paint and a GIF below the original viewport after scrolling.

### Parser tests

Use `--layout-profile` with `tools/test_spicenet_webkit.py` to compare
renderers on the same local 160-card document. It exercises nested text,
percentage widths, positioned boxes, overflow and paint containment.
The test checks the painted area of a normal child and a clipped absolute
child. Include the layout work inside document completion when comparing
profiles. The final explicit layout can be a no-op on this fixture.

The staged `spiceos-webcore-tree-layout.patch` transfers the traversal's
node reference to each element and constructs render parents in place.
It skips pseudo-element work when no public pseudo rules match and no
cached style needs removal. First-line and first-letter still check
ancestors. The `--early-frame` test removes the class supplying both
generated boxes and verifies that the final paint clears them.

The staged `spiceos-webcore-selector-walk.patch` advances the matcher's
private context in place for child and descendant selectors. For ordinary
ancestors, a class or ID mismatch skips recursive matching. Matching
candidates still go through the full matcher, as do shadow hosts. The
`--parallel-only` guest test checks the final color after a deferred script
sets a class. A nearer ancestor fails a child relation, a farther one
matches, and a reversed ancestor chain must fail.

The staged `spiceos-webcore-css-nesting.patch` gives the CSS parser's
nesting context a user-provided default constructor. This keeps both
vectors' normal initialization and avoids zeroing their unused inline
storage on each push. An in-class `= default` would reintroduce the
zero-initialization during value initialization. The full guest suite
checks nested sibling rules and their parent width on `/containers`.

Run the host boundary checks with
`c++ -std=c++17 tools/test_webcore_parser_slices.cpp -o /tmp/spice-slices && /tmp/spice-slices`.

Experimental builds with `-DSPICEOS_EXPERIMENTAL_FEED` log
`WebCore feed visibility ready`. They try to defer offscreen
article layout when the preview sees at least eight article start tags.
The scan stops after 24 rows or 384 KiB, so some feeds will be missed.
The user stylesheet requests `content-visibility: auto` with a 240 px
initial height estimate. Author CSS can override this. Card positions
and scroll height can shift as content becomes visible. WebCore still
parses the document and runs scripts. The `WebCore feed layout_ms` log
separates initial layout from viewport updates. Both are included in
the full layout timer.

Renderers logging `WebCore streaming preview ready` resume the tokenizer
after roughly 16 KiB of new data.
This provisional text is read-only. Workbench clears it on a failed
navigation. Builds logging `WebCore gzip preview ready` also decode gzip
HTML as it arrives. The text may appear before the final checksum.
The interactive parser and scripts wait for a complete response with
valid gzip headers, member checksums and lengths. The serial log identifies
the HTML encoding, decoded byte count and time spent fetching it.
Time spent tokenizing during download is included in `fetch`. The
`preview` field measures work after the download.

Use the **Plain** toolbar button before entering a URL to request a
text-and-links view. The highlighted button stays selected for web
navigation until you turn it off. A click on a loaded web page reloads it
in the selected mode. A click during a network load queues a reload and
asks WebCore to skip remaining subresources. This cannot preempt JavaScript,
layout, painting or a network request already in progress.

Revision 4 logs `Browser: WebCore native text ready`. WebCore downloads
the HTML and tokenizes it into batches of up to 24 UTF-8 text and link
records. Workbench displays them with LVGL and requests more as you
scroll, without downloading the document again. Revision 3 uses a
simplified WebCore document instead. Both paths skip scripts, images and
external stylesheets. Pages that generate content in JavaScript may have
little readable text. Full mode stops accepting new foreground subresource
requests after 45 seconds of tracked waits. Progressive images can still
queue for background loading as described above. This budget excludes the main
document, CPU work and the time by which the last request exceeds the
budget. The status line reports the current stage and elapsed seconds.

When updating an existing build, restage Cairo with
`tools/build_webcore_cairo.py` before relinking the renderer to include
the purecap scan converter alignment patch. A larger renderer may require
a new `WEBKIT_DESKTOP_DISK` if the old disk lacks a contiguous extent.

## Dedicated SpiceNet test desktop

Run `make run-spicenet-webkit` to build the experimental desktop and open
QEMU. The WebKit desktop uses SDL and an absolute pointer. SpiceNet opens
automatically. If you close it, single-click SpiceNet on the desktop or dock
to reopen it. The welcome window stays available while the browser loads `/System/WebCore` in a worker task. The status line under the address
bar shows elapsed seconds. Click **Open the WebKit demo** or enter a URL
while WebCore starts. The latest request opens when the renderer is ready.
The demo is also available at `about:webkit`.
Ending the session with `about:webkit/stop` requires a reboot to restart it.

Use `make test-spicenet-webkit` for the automated desktop test. Both targets
create a fresh 160 MiB disk under `build/spicenet/run-*/` and leave the
regular desktop and disk alone. To reuse an existing renderer, append
`SPICENET_RENDERER=path/to/webcore.bin` to either command.

To check idle repainting, use the normal Workbench build with its matching
`workbench.elf` and an existing renderer. Choose a new output directory.

```sh
make kernel.elf workbench.bin
python3 tools/test_spicenet_webkit.py --idle-check --desktop . \
    --renderer build/spicenet/renderer/webcore.bin \
    --qemu "$HOME/cheri/output/sdk/bin/qemu-system-riscv64cheri" \
    --output build/spicenet/idle-check
```

The test waits for DHCP and the status indicators to settle, checks the
desktop, opens SpiceNet from the dock and verifies the pixels of the
`about:webkit` demo. In each six-second idle sample the UI must keep
polling while the display frame counter stays unchanged. QEMU reads both
counters from guest memory. A frozen UI cannot pass by producing no frames.

The shared session keeps the original v3 page buffers at fixed offsets.
Library version 2 appends keyboard data. Workbench checks the library
version before sending a key, so cached version 1 renderers keep their
mouse and navigation support. Look for `Browser: WebCore keyboard ready`
in the run's `serial.log` to identify a keyboard-capable renderer.
Click inside the page to give it keyboard focus. Tab stays with Workbench.
The keyboard test uses the background color of a text field to verify
insertion and deletion on the downloaded page.

To test the actual SDL window with a private X display, use the same
renderer and desktop you built for the interactive launcher. The test
checks automatic launch, reopens the browser from both the desktop
and dock, selects the demo during startup and runs
the navigation and HTTP checks. Choose an unused output directory.

```sh
xvfb-run -a env SDL_VIDEODRIVER=x11 python3 tools/test_spicenet_webkit.py \
  --qemu "$HOME/cheri/output/sdk/bin/qemu-system-riscv64cheri" \
  --renderer build/webcore-network/spicenet/webcore.bin \
  --frontend-input --output build/spicenet/frontend-$(date +%s)
```

### Identify the engine and measure page loads

The dedicated WebKit desktop opens a native LVGL welcome screen before
the first frame. It needs no HTML parser or JavaScript runtime. The
browser on disks without WebCore, built-in help, local HTML and fallback renderer still
use NetSurf Hubbub, LibDOM, LibCSS and QuickJS. Once the live session
is ready, SpiceNet sends HTTP
and HTTPS navigation directly to WebCore. Downloaded pages run scripts
in JavaScriptCore. The status bar shows `WebCore live session` after paint.

Run `make test-spicenet-builtin` and `make test-spicenet-webkit` separately
to exercise both browsers against the same local HTTP fixture. The tests
print cumulative guest milliseconds from URL dispatch. NetSurf reports
main document receipt (`document_ms`), first layout (`layout_ms`) and
completion of the resource queue (`complete_ms`). WebCore reports the
first completed renderer paint (`paint_ms`). These milestones exclude
startup and the final LVGL screen update. Compare each engine with its
own previous runs, since their resource scheduling differs.

Run `make test-spicenet-webkit SPICENET_PROFILE=1` for a separate profiling
build. The same flag works with `run-spicenet-webkit`. A supplied
`SPICENET_RENDERER` overrides the build and must already be instrumented.
Look for `WebCore profile` in the run directory's `serial.log`.

Each line reports elapsed guest milliseconds, calls through newlib's
`_realloc_r` and successful moves of existing buffers for that phase.
The counters cover the renderer image, including concurrent activity.
They exclude the Workbench allocator, direct Exec allocations and other
allocation APIs. Initialization starts after program loading. Page phases
cover main document retrieval, frame setup, parsing with synchronous
resources and scripts, explicit layout and paint. They exclude LVGL
presentation. Compare cold loads and reloads separately.

The profiler counts synchronous native fetches in `requests` (one call
can follow redirects). The `fetch_ms` counter includes waits for
speculative workers. Worker gzip decoding can overlap renderer work,
so `gzip_ms` is not additive and may exceed the synchronous fetch time. The `gzip_calls` field includes retries. The HTTP desktop
fixture expects four fetches and one gzip decode for its large stylesheet.
Subtract `fetch_ms` from the parsing phase to estimate the remaining work,
which still combines parsing, script execution and other WebCore activity.

Run `make test-spicenet-builtin` to open the same HTTP fixture with the
standard Workbench and no installed WebCore renderer. The serial line
`Browser: NetSurf page realloc=… moved=… copied_bytes=…` counts Workbench
libc calls from the start of HTML parsing through resource completion.
The counters include concurrent Workbench work, exclude the initial
HTML download and wrap at 2³². A move copies the logical bytes of an
existing buffer. Calls with a null pointer count as calls only.
These figures and WebCore's separate newlib counters cover different
allocators and phases. They cannot directly compare engine speed.

### Window sizing and scrolling

Workbench provides the LVGL controls. WebCore lays out the live document
at the content width (up to 1024 pixels) and repaints on window resize
without reloading. The surface height follows the content area within
480–768 pixels. LVGL reserves the full document height and draws the
scrollbar at the edge of the page. WebCore paints document coordinates
directly with `paintContents` because `ScrollView::paint` clips to the
viewport. The default band spans up to 2.5 viewport heights, capped at
6 MiB per buffer. LVGL scrolls within this band while WebCore prepares
the next one near an edge. If a fling outruns painting, LVGL holds the
nearest cached rows and disables clicks on them until the new band arrives.
The renderer resolves pending layout after moving the viewport and asks
WebCore to decode available images during band painting. This can add
paint time but avoids depending on a second draw for offscreen images.
A short document needs only one band. The final band stops at the bottom.
The offline preview keeps its original 320 × 180 format. Rebuild Workbench
and the renderer together for the v3 session layout.

The desktop test covers maximize and restore, local HTTP, links, history,
JavaScript interactions and a checkbox 1,100 pixels down the page. The renderer still uses test platform
strategies and runs as a trusted task. Use controlled pages only. General
HTTPS browsing and editable forms remain unverified.

`make configure-webkit-spiceos` builds WTF with the staged SpiceOS toolchain.
`make build-javascriptcore-spiceos` also attempts the upstream JavaScriptCore
CMake target with the purecap guards enabled. Its compiler diagnostics and
build result are recorded in `build/runtime/newlib-purecap/webkit-cmake/`.

With the WebCore dependencies staged in the purecap sysroot, run
`make build-webcore-spiceos WEBKIT_SOURCE=build/webkit-jsc-pinned` to configure
WebCore, generate the JavaScriptCore C-loop headers, and cross-build the
WebCore archive. The build log and report are written under
`build/runtime/newlib-purecap/webkit-webcore/`.

The WebCore configure passes `-DUSE_CXX_STDLIB_ASSERTIONS=OFF`. libc++'s
hardened mode adds a bounds check to every container access, which is
noticeable on the emulated guest: a gp.se load dropped from 208 s to 191 s
with the flag off. To change an existing build directory, run
`cmake -DUSE_CXX_STDLIB_ASSERTIONS=OFF .` in it and rebuild WebCore.

### Resume checks (2026-11-29)

- `python3 tools/test_webkit_offset_table.py` passes three host tests,
  including a binary round trip through the real pinned offlineasm reader.
  Replay preserves the generated configuration index and every payload, checks
  magic framing, and adds no synthetic trailing value. The existing generated
  table contains 1,147 entries for configuration 2287. This validates framing,
  not the interpreter ABI or the legacy scalar substitutions in `fold_replay.py`.
- `make build-javascriptcore-spiceos` passes the staged purecap runtime build,
  then stops at `WebKitCommon.cmake differs from pinned upstream`. The local
  checkout currently lacks `Source/cmake`, `Source/ThirdParty`, and
  `Tools/Scripts`; an incremental CMake rebuild independently reports missing
  unifdef/gtest/gmock sources. Neither the checkout nor its deletions were reset.
  Evidence: `build/runtime/newlib-purecap/webkit-resume.log` and
  `webkit-cmake/javascriptcore-current.log` beneath that runtime directory.
- The indexing-scale failure at `LowLevelInterpreter.asm:405` is resolved for
  C-loop generation by `purecap-cloop-index-scale.patch`. Only the C++ backend
  accepts the additional 16/32-byte strides; shared native-assembly validation
  remains unchanged. `stage_webkit_cloop.py` checks the pinned original and
  stages the patch outside the checkout. The configure/build environment selects
  it through `RUBYLIB` and records the staged backend and patch hashes.
- `python3 tools/test_webkit_cloop.py` passes both tests: legacy output,
  larger strides, positive/negative offsets, invalid-scale/native rejection,
  and complete LLInt generation using the existing target extractor. The full
  generator check skips explicitly if Ruby or that extractor is unavailable.
  On this host it ran without skipping and generated 44,086 lines. This is
  generation evidence only: generated C++ still contains conventional value
  operations and the legacy substitutions in `fold_replay.py` remain unaudited.
  Supplying legacy tags or shrinking the purecap slot size does not establish
  a safe executable interpreter.

### Isolated JSC continuation
The missing inputs are now available in a separate, clean pinned sparse
worktree at `build/webkit-jsc-source`. The original checkout was not reset.
The configure helper accepts `--output` to keep its staged source, CMake cache,
logs, and report independent of the previous build:

```sh
python3 tools/configure_webkit_spiceos.py --webkit build/webkit-jsc-source \
  --output build/runtime/newlib-purecap/webkit-jsc-isolated --build-jsc --jobs 4
```

The Make target also accepts a pinned checkout and a dedicated output directory.
Use a checkout at revision `78c26c626da9a882c878c9e055c1a148d093eb3c` with
the JSCOnly sources, `Source/CMakeLists.txt`, CMake modules, and generator
scripts present. The following command uses the local pinned checkout.

```sh
make build-javascriptcore-spiceos \
  WEBKIT_SOURCE=build/webkit-jsc-pinned \
  WEBKIT_CMAKE_OUTPUT=build/runtime/newlib-purecap/webkit-jsc-marked-vector \
  WEBKIT_JOBS=3
```

### MarkedVector and managed frame checks (2026-12-08)

Purecap `MarkedVector` uses separate pointer and JavaScript value storage
formats. It receives the inline array capability from the derived vector and
uses the boxed API value as the GC root when registering pointer storage.
Managed call frames return `JSValue` to WebKit callers and expose optional
slot reads to the interpreter and API adapters.

The target compiler accepted the affected runtime, C API and inspector units.
The offset-table and C-loop host tests passed. The loaded runtime fixture
emitted all 36 WebKit-specific success markers in CHERI QEMU. The aggregate
`test-webkit-runtime` target timed out waiting for separate kernel markers.

The clean build regenerated LLInt and linked WTF before reaching a conventional
stack-walker call in `ScriptCallStackFactory.cpp`. The inspector now uses the
managed interpreter's stack trace for purecap console and script stack
capture. The patched inspector translation unit passes the target compile check.
The next archive attempt reached the native stack and call-site implementations
in `CLoopStack.cpp` and `CallFrame.cpp`. It also found that the inspector's
debugger script map has a 160-byte entry against WTF's 150-byte limit.
Application linking, source evaluation, and live collection are still pending.

The follow-up moves call-site diagnostics, source lookup, and debugger
stack capture to the managed caller chain. Purecap keeps the native C++
recursion check and uses the managed dispatcher's frame limit for JavaScript
frames. The debugger owns script records separately from its hash table.
The capability-aware `MarkedVector` now backs argument buffers, including
the varargs paths that register spilled values with the collector. Source
taint queries read the managed chain and treat a failed prevalent-domain
walk conservatively.

Runtime staging and the 36 WebKit-specific CHERI QEMU fixture checks passed.
Target compiler checks also passed for the affected interpreter, inspector,
parser, and runtime translation units. Additional target checks found
conventional stack-walker calls in `Error.cpp`, `FunctionPrototype.cpp`, and
`JSGlobalObject.cpp`, plus type mismatches in `MicrotaskQueueInlines.h` and a
missing keep-alive scope in `ObjectConstructorInlines.h`.

The next pass ports those error-location, function reflection, and realm
lookups to managed frames. Purecap cloned arguments read the typed argument
slots after the stack walk. The keep-alive scope holds the entire typed
`JSValue` in memory. Queued microtasks retain all three arguments and store
the dispatcher flag separately from the capability.

The next translation unit exposed conventional register access in
`CommonSlowPaths.cpp`. JavaScriptCore archive linking and the loaded
script and collection tests remain pending.

In that directory, bootstrap, SpiceOS threads, ICU, WebKit configuration, and the
fresh WTF archive build passed. Generic `FindThreads` still fails as expected;
the explicit SpiceOS adapter passes instead. The first JSC archive attempt failed;
a subsequent stable-overlay retry is recorded in `javascriptcore-retry.log`.
That retry exposed `No magic values found`: the configure-time replay step
ran before its generated inputs existed. The next bootstrap phase now configures
first, builds the desired-offset and exported-header prerequisites, folds the
replay with the target compiler, and only then links the extractor and generates
LLInt. The generated include path is written into the toolchain before configure,
not appended to an in-memory settings dictionary afterward.

The reordered bootstrap folded 1,147 symbolic entries successfully. An explicit
CMake generation check rebuilt the isolated extractor and produced LLIntAssembly.h
with exit status zero; evidence is in `fold-replay.log`,
`offset-prerequisites.log`, and `bootstrap-assembly.log`. No old extractor was
copied into the isolated build. This verifies the formerly blocked generation
step, not yet a complete from-empty engine build or executable interpreter.
The helper now records LLInt generation as its own acceptance check.

The full-generator regression now uses the isolated source/build pair by default
instead of an old extractor from before checkout restoration. Override them with
`WEBKIT_TEST_SOURCE` and `WEBKIT_TEST_BUILD` when testing another matching pair.
All five host tests pass without skips with the repaired isolated extractor.
Do not regenerate the shared runtime overlay while a CMake build consumes it:
the initial attempt overlapped overlay regeneration and its transient missing
header errors are not evidence of new engine defects.

An independent target syntax check of `UnifiedSource-llint-1.cpp` records the
real managed-entry boundary in `llint-syntax-updated.log` and the new
`bootstrap-llint-syntax.log`. It rejects the guarded
C-loop entry and conventional `CallerFrameAndPC`/`setCallerFrame` operations.

### Current clean-build results (2026-11-30)

The clean build from the pinned isolated worktree now passes CMake
configuration, all three dependency probes except the intentionally unsupported
generic `FindThreads` check, target flag verification, offset generation, folding
of all 1,147 symbolic entries, and full `LLIntAssembly.h` generation. The 32-byte
value slot reaches the opcode dispatch table, so the C-loop backend now accepts
128-byte strides there. The JSC compile no longer reports the placeholder
`MarkedArgumentBufferWithSize` declaration as incomplete: a small JSValue-backed
implementation is staged by `purecap-jsc-typed-argument-buffer.patch`.

This is not a runnable engine. The fresh isolated run (`webkit-clean8.log`)
reached 144 of 144 JSC build steps and stopped at exactly two sites in
`LowLevelInterpreter.cpp`: a 64-bit `bit_cast` into the 32-byte encoded value
(line 165) and the deliberately undeclared `CLoop` entry (line 237). Both are
consequences of enabling the tested operand/dispatch profiles; there are no
other compiler errors in that log. Neither can be fixed safely by deleting the
guard. The engine still needs a typed C-loop register and entry ABI before that
translation unit can compile, and then a loaded script/GC test before any claim
about evaluation.

The staged typed argument buffer also has no GC registration or concurrent
publication contract, and the browser remains Workbench with LVGL chrome rather
than a WebCore-rendered page. WTF archive and JSC compile progress are evidence
for buildability, not JavaScript evaluation.

### Typed C-loop entry (2026-11-30)

The two `LowLevelInterpreter.cpp` sites above are now addressed without changing
`CLoopRegister`:

- `purecap-cloop-typed-entry.patch` declares `JSC::LLInt::CLoop::execute` for
  purecap as a checked wrapper around the already-tested managed dispatcher.
  Initialization passes, a missing VM and a missing `ProtoCallFrame` are
  asserted, not silently reinterpreted.
- `purecap-cloop-conventional-guard.patch` stages `LowLevelInterpreter.cpp`
  itself (it was previously absent from the overlay) and excludes the
  conventional 64-bit loop body only when `CPU(CHERI_PURECAP)`. Non-CHERI
  builds are byte-identical to upstream.

The acceptance check now distinguishes entry behavior: the header must compile
with the managed profiles and must still be refused when the operand profile is
absent. The layout probe also compiles with that profile. WTF links and this
translation unit passes a target `-fsyntax-only` check.

The C++ runtime needed two fixes the engine exposed, both staged in the runtime
tooling rather than WebKit: libc++ now builds with localization headers enabled
and newlib's `_GNU_SOURCE` surface (WebKit's prefix header uses `<locale.h>`,
`locale_t` and `isascii`). `_XOPEN_SOURCE` is applied only to the WebKit target,
not the link-check probes. JavaScriptCore still has to compile and link after
these changes; no script has been evaluated and no collector has run.

### Capability-typed engine and API (2026-12-01)

On this ABI `uintptr_t`/`intptr_t` are 16-byte capability integers, which caused
several exact failures that are now staged:

- `purecap-capability-hash.patch` — `DefaultHash<uintptr_t>`/`<intptr_t>` did not
exist, and `IntHash` would have used a 16-byte unsigned type. Hashing uses the
64-bit address, matching `PtrHash`; no other integer changes path.
- `purecap-capability-print.patch` — an ambiguous `printInternal` for capability
integers; out-of-line address printers are added next to the 128-bit ones.
- `purecap-jsc-api-value-conversion.patch` — `bit_cast` from a pointer to the
32-byte value record was invalid. Purecap uses the existing pointer/JSCell path
that already boxes primitive API values through `toRef(vm, value)`.
- `purecap-jsc-api-frame-and-signal.patch` — API callbacks now use the
capability-preserving argument `Vector` fallback and handle the managed frame's
optional `this`; `JSConfigureSignalForGC` is gated on `USE(PTHREADS)`, which is
false for the SpiceOS Exec-thread adapter.

Two build-correctness fixes were needed as well. Headers staged in the overlay
were losing to real source `-I` entries, so the overlay now takes precedence,
but only when the configured source is `build/webkit-jsc-source`. The
conventional C-loop body in `LowLevelInterpreter.cpp` is excluded under purecap;
non-CHERI builds are byte-identical to upstream.

**Verification.** WTF links (176/176). Configuration, flag verification, offset
generation, folding of 1,147 entries, and `LLIntAssembly.h` generation all pass.
The target compiler now accepts `LowLevelInterpreter.cpp`, both API callback
headers, `APICast.h`, `JSValueRef.cpp`, and `Int128`. Every JavaScriptCore
unified unit except `UnifiedSource-API-2.cpp` compiles. The remaining
errors (20) are all in `JSContextGetBacktrace`, which iterates the native
`StackVisitor` and reinterprets `CallFrame*` pointers; SpiceOS needs the managed
frame walk plus a JSValue-to-`JSObjectRef` conversion for it. That is the next
concrete task.

This is still not a runnable engine: no JavaScript source has been evaluated,
no collection has run, and the browser remains Workbench with LVGL chrome.
The call slow path now prepares its CodeBlock in a typed local and installs it
through `setCodeBlock`, matching the existing Repatch migration. The compiler
no longer reports `addressOfCodeBlock` at that call site. The staged runtime
build and all five host regression tests pass after this change. A linked JSC
archive, JavaScript evaluation, and live collection remain unverified.

### Debugger and layout assumptions (2026-12-03)

The debugger and the remaining width-sensitive headers are now staged. None of
the changes remove a guard; they either read the same data through the owned
managed frames or restate a size assumption for 32-byte typed values:

- `purecap-jsc-debugger-frame.patch` builds `Debugger::EmptyTopLevelCallFrameForDebugger`
  from a real `PurecapFrameStack` entry and walks `m_currentCallFrame` through
  its typed caller link instead of the native `topEntryFrame`.
- `purecap-jsc-debugger-call-frame.patch` mirrors `StackFrame` for the managed
  chain: `functionName` prefers the object callee's calculated display name and
  falls back to `FunctionExecutable::ecmaName`; `thisValue` unwraps the optional
  slot; positions come from `codeBlock->lineColumnForBytecodeIndex` including an
  override line number, instead of `StackVisitor::computeLineAndColumn`. Debugger
  eval is origin-free and untrusted because `callerSourceOrigin` also reads the
  walker's evaluated frame.
- `purecap-jsc-layout-assumptions.patch` records the widened records: one inline
  microtask argument (`QueuedTask` 64 bytes), an 80-byte `JSONCache::AtomStringSlot`,
  a 48-byte `WeakMapBucketDataKeyValue` with a 6-word empty buffer, an
  `EncodedJSValueHash` for weak-map keys, and a `MarkedVector.h` include in
  `Heap.cpp`.
- `purecap-jsc-weakblock-ownership` is not a patch: `SpiceOSWeakBlock.h`/`.cpp`
  replace the weak block outright. A typed `WeakImpl` is exactly one weak-block
  header atom, so the header region is a single atom instead of two words and
  cannot carry three ownership states in its free bits. Ownership moves to its
  own atomic word; the atom bit words keep their upstream meaning.
- `purecap-jsc-precise-cacheline.patch` widens
  `PreciseAllocation::cacheLineAdjustment` to four half-alignments. The typed
  `JSObjectWithButterfly` header spans four 16-byte atoms, so two half-aligned
  precise allocations no longer share a cache line with the upstream two-atom
  adjustment. `MarkedBlock::atomSize` stays 16 to keep `JSCell::atomSize`'s
  invariant; widening the atom itself broke `LowLevelInterpreter.cpp`.
- `purecap-jsc-llint-layout-extractor.patch` now owns
  `LLIntOffsetsExtractor.cpp` completely for purecap: the conventional body is
  compiled only in the `#else` branch, and the purecap branch emits the
  frame/register/value layout section plus the replayed offset table. It has to
  own the file because the symbolic table names members and tags that the
  purecap headers remove.

**Verification.** The runtime overlay stages all 82 patches
(`webkit-runtime/report.json`), and the layout probe, frame, register, value,
primitive and C-loop acceptance checks still pass. `UnifiedSource-debugger-1.cpp`
(`Debugger.cpp` and `DebuggerCallFrame.cpp`) now passes a target `-fsyntax-only`
check, and every JavaScriptCore unified unit except `LowLevelInterpreter.cpp`
compiled in the run before the precise-allocation fix. That unit and a linked
archive remain to be verified; no script has been evaluated and no collector has
run.

The layout probe previously read a stale VFS snapshot: the helper picked the
last snapshot name instead of the newest, and a CMake build's generated
`PurecapOffsetTableEntries.h` was resolving into the freestanding probe. The
helper now uses the newest snapshot, and the probe defines `__has_include(x)` as
0 so the replay emitter's include stays a CMake-build concern. Concurrent
overlay staging is reported explicitly through a `configure-in-progress` marker
rather than silently replacing evidence mid-build.

## Source

The upstream instructions at https://webkit.org/getting-the-code/ point to:

```
git clone --depth 1 --single-branch https://github.com/WebKit/WebKit.git WebKit
```

The old git://git.webkit.org endpoint stalled during initial acquisition.
The checkout lives at the kernel root and is ignored by the parent repository.
A shallow checkout avoids downloading the complete project history. Initial checkout revision: `78c26c626da9a882c878c9e055c1a148d093eb3c`.
Record any revision changes before preparing platform patches.
Do not run upstream dependency installers against the kernel sysroot.

## Portability runtime first

The first deliverable is a reusable SpiceOS application runtime/sysroot. WebKit
should consume it rather than accumulating another browser-private libc.
The pinned newlib feasibility experiment, experimental purecap foundation
patch and native capability-jump/copy tests are implemented, and the patched
candidate builds libc/libm archives. A separate Exec-backed allocator archive
now passes host and native concurrency tests. Ordinary wrappers, per-task errno
and normal task-exit cleanup also pass native tests. Exec-backed retargetable
locks now replace newlib's dummy implementation and pass host/native ownership,
recursive-depth and concurrent exclusion tests. The candidate sorting patch also
preserves capabilities in pointer-bearing objects through qsort and both qsort_r
interfaces, with native regression coverage; see
[`libc/newlib/README.md`](../../../libc/newlib/README.md). DOS descriptors, real upstream stdio, monotonic/RTC clocks and single-use loaded
application startup now have an isolated native acceptance image. The runtime
still needs its remaining purecap audit and browser dependency validation before
production integration. The first dependency experiment now builds the pinned
Brotli decoder/common libraries against newlib; `make test-newlib-brotli` exercises
them in a loaded SpiceOS application. This validates the runtime/dependency boundary
and does not build WebKit or replace the current browser. Upstream newlib is not
yet selected for the production browser. A C++23 allocation/container foundation
now passes loaded-app tests with libc++ source headers and newlib exit handlers;
see `make test-newlib-cxx`. The actual WTF platform-header gate
(`make probe-webkit-runtime`) remains the unmodified baseline and rejects 16-byte
capability pointers. A staged WTF overlay now distinguishes address/capability
width, selects the SpiceOS interpreter policy, and fixes capability loss in small
memory copies. `make test-webkit-runtime` validates this slice natively;
`make probe-webkit-purecap` passes platform classification and an opt-in
32-byte capability-preserving value record and primitive JSValue subset, then
stops at unmigrated heap/GC/interpreter consumers. Native tests cover tagged states,
numeric boundaries, capability metadata, encode/decode calls, container growth,
slot copies and tracing extraction. An additional opt-in now supplies 32-byte value Registers and bounded typed
frame-header/argument/local storage, with native copy and metadata tests. A fourth profile now adds owned CallFrame creation, stable LIFO frames,
managed-chain walking and cell-valued-slot enumeration. The compiler generates
experimental layout constants. Legacy word aliases, RegisterInlines, C-loop
entry, native stack integration and concurrent decoding remain guarded. See [the purecap audit](PURECAP.md) for the tested
boundary and remaining work. The foundation does not supply full libc++abi or a complete pthread platform.

Useful precedents:

- AROS separates Exec-only `stdc.library`, DOS-dependent `stdcio.library`, and
  `posixc.library` for partial POSIX compatibility. This dependency split fits
  SpiceOS well: https://developers.aros.org/cs/documentation/autodocs/stdc.html
  and https://developers.aros.org/cs/documentation/autodocs/posixc.html
- AmigaOS documents newlib and clib2 runtime choices and pthreads support:
  https://wiki.amigaos.net/wiki/AmiWest_Lesson_1
- MorphOS provides libnix and ixemul; its SDK sources are useful references,
  subject to each component's license: https://morphos-team.net/sources
- AmigaLabs describes how its WebKit work expanded into clib4 and toolchain
  work: https://amigalabs.net/ and https://github.com/AmigaLabs/clib4
- Newlib documents target system-call hooks, reentrancy and allocator locking:
  https://sourceware.org/newlib/libc.html

Proposed layering (SpiceOS design, not a claim about identical upstream designs):

1. Core C runtime: one set of headers, capability-safe strings, numeric/math
   functions, aligned Exec-backed allocation and task-local errno/reentrancy.
   Keep application runtime state out of the freestanding kernel.
2. Native service adapters: DOS-backed descriptors and stdio; RTC/monotonic
   clocks; networking-backed sockets; Exec-backed thread and synchronization
   primitives. Define handle ownership, error translation and teardown.
3. Optional POSIX compatibility: paths, poll/select, pthread APIs and supported
   filesystem operations. Unsupported operations must return appropriate errors,
   rather than pretending that process IDs, fork or mmap semantics exist.
4. C++ runtime and WebKit platform support: libc++/ABI needs, allocation,
   threading, run loop, graphics/fonts and networking integration.

### Newlib feasibility gate

Build a separate riscv64 purecap application sysroot and pin a candidate newlib
revision. First verify headers/ABI, pointer-width assumptions, varargs, setjmp,
alignment, atomics, TLS and capability-preserving copies. Define the target hooks
required by the chosen configuration, including file I/O, time and reentrancy.
Do not assume a conventional `_sbrk` heap: choose either a correctly supported
Exec-backed heap backend or a deliberate allocator replacement, with a single
malloc/free ownership contract and working lock hooks. Avoid two mallocs in one
image. Newlib alone does not provide the complete browser platform or pthreads.

Acceptance: a native application can allocate/reallocate, format output, read a
DOS file, report errors independently across tasks, and use monotonic time;
concurrent allocation and CHERI pointer-copy tests pass. Then port one browser
dependency against this sysroot before attempting JavaScriptCore. Compare the
maintenance cost with other libc options if the purecap feasibility gate fails.

## First milestones

1. Complete the portability runtime feasibility gate above, then inventory WTF, bmalloc and JavaScriptCore requirements against the
   riscv64 purecap compiler and Exec. Establish a separate cross-build/sysroot;
   the browser's current private C/C++ compatibility headers are only a subset.
2. Build a small WTF/JavaScriptCore executable in interpreter-only mode. Audit
   pointer representation, tagged values, alignment, atomics and conservative GC
   for CHERI capabilities before enabling WebCore. Existing bytewise pointer
   copies must use the shared capability-preserving string implementation.
3. Implement platform services: threads and synchronization, monotonic/wall time,
   timers/event dispatch, file and resource access, Unicode and text dependencies.
   Reuse Exec allocation through C wrappers with matching ownership and overflow
   checks. An AllocMem macro cannot supply free/realloc size metadata.
4. Bring up WebCore with a software rendering surface. Connect input, viewport,
   font shaping and damage updates to Workbench/LVGL. Select and cross-build the
   graphics/text dependencies after inspecting the chosen upstream revision.
5. Adapt networking.service for resource loading, cancellation, redirects,
   verified TLS, cookies and origin policy. The current GET interface alone is
   insufficient for a complete modern browser.
6. Gate browser replacement on native local HTML/CSS/JS rendering, navigation,
   HTTPS, input and lifecycle tests. Then compare the existing Chromium fixtures.

## Shared runtime groundwork

`libc/string.c` and root `string.h` supply the kernel, networking service,
Workbench/browser and standalone player. The same source is compiled separately
for each executable. Do not merge or edit third-party library internals merely
because they contain similarly named routines.

Browser malloc/calloc/realloc/free already wrap Exec AllocVec/FreeVec, with aligned
size metadata and a bounded cache. Networking calloc/free also wrap Exec but
apply a 256 KiB per-allocation policy. Preserve that policy when introducing a
future common allocator. AllocMem takes flags and FreeMem needs a size; they
cannot be direct C aliases for malloc/free. Calloc must check multiplication
overflow and clear memory; realloc must preserve the old block on failure.
