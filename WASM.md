# Objective
Implement a standalone WebAssembly (`.wasm`) application runtime and file-association launcher inside our pure-capability CHERI RISC-V Single-Address-Space OS (SpiceOS) Workbench.
- **Host Environment:** Pure-capability CHERI RISC-V (`-march=rv64gcxcheri -mabi=l64pc128d`), `newlib` C standard library, and LVGL (v9.x) GUI Workbench.
- **No Browser / No JavaScript:** Must execute standalone `wasm32-wasi` (WASI Preview 1) `.wasm` binaries directly via WAMR (`libiwasm`) with zero JS/HTML dependencies.
- **System Integration:** Register the `.wasm` file extension / `application/wasm` MIME type in the Workbench file manager/launcher so clicking or executing any `*.wasm` file instantiates it inside an isolated WAMR sandbox and attaches it to LVGL graphics, mouse, keyboard, and PCM audio.

---

## 1. WAMR (`libiwasm`) Porting & Purecap CHERI Requirements
Integrate **WebAssembly Micro Runtime (WAMR)** compiled for purecap CHERI RISC-V + `newlib`:
- **Build Flags:**
  - Enable Fast Interpreter (`WAMR_BUILD_INTERP=1`, `WAMR_BUILD_FAST_INTERP=1`), disable JIT/AOT (`WAMR_BUILD_JIT=0`, `WAMR_BUILD_AOT=0`).
  - Enable WASI (`WAMR_BUILD_LIBC_WASI=1`, `WAMR_BUILD_LIBC_BUILTIN=1`).
  - Disable hardware `mmap` guard-page checks (`WAMR_DISABLE_HW_BOUND_CHECK=1`).
- **CHERI Spatial Safety in Platform Layer (`platform_cheri_spice.c`):**
  - Implement `os_malloc`, `os_realloc`, `os_free`, `os_mmap`, `os_munmap`, `os_mprotect`, `os_time_get_boot_us`, and mutex/thread stubs on top of `newlib` and `<cheriintrin.h>`.
  - Every `os_mmap` allocation for a Wasm module's linear memory MUST be strictly bounded using `cheri_bounds_set(mem, size)` and zero-initialized so guest Wasm code cannot access Workbench memory in our SpiceOS.
  - Ensure all pointer-to-integer casts use `uintptr_t` (`__uintcap_t`) so there are zero CHERI capability tag-stripping warnings under `-mabi=l64pc128d`.

---

## 2. Host Native API (`workbench` WAMR Module)
Register a `NativeSymbol` table under the module name `"workbench"` providing graphics, input, audio, and timing to `.wasm` apps:

### A. Graphics & Window Management (LVGL)
1. `int32_t wb_create_canvas_window(const char *title, int32_t width, int32_t height, uint32_t tick_cb_idx)`
   - Creates an `lv_win` window on `lv_scr_act()` with a title bar and a close button (`LV_SYMBOL_CLOSE`).
   - Allocates a host-owned `ARGB8888` framebuffer (`width * height * 4` bytes) and attaches it to an `lv_canvas` inside the window's content area.
   - If `tick_cb_idx != 0`, creates a 16ms (~60 FPS) `lv_timer` that invokes the Wasm indirect function table entry `tick_cb_idx` via `wasm_runtime_call_indirect`.
   - Returns a positive integer handle (`app_id`) or `-1` on error.
2. `void wb_blit(const uint32_t *wasm_pixels, uint32_t byte_len)` (WAMR signature `"(*~)"`)
   - Validates `wasm_pixels` + `byte_len` against Wasm linear memory, copies pixels into the host `lv_canvas` buffer, and calls `lv_obj_invalidate(canvas)`.
3. Optional Native Widget Wrappers (for utility apps like calculators/editors):
   - `wb_create_window`, `wb_add_label`, `wb_add_button` (with Wasm callback index), `wb_set_text`.

### B. Keyboard & Mouse Input (LVGL Input Group -> Wasm)
Maintain per-instance input state inside `WasmAppContext`:
- **Keyboard:** Attach the window/canvas to the active `lv_group_t` and register an `LV_EVENT_KEY` / `LV_EVENT_PRESSED` / `LV_EVENT_RELEASED` handler. Maintain a `uint32_t key_mask` (arrows, Enter, Space, Escape, Z/X/A/B) plus a small ring buffer of keycodes.
- **Mouse:** Register `LV_EVENT_PRESSING`, `LV_EVENT_RELEASED`, and `LV_EVENT_SCROLL` on the `lv_canvas`. Translate screen coordinates via `lv_indev_get_point()` into canvas-local `(x, y)` coordinates and button bitmask (`left=1, right=2, middle=4`).
- **Expose Host Input Functions to Wasm:**
  - `uint32_t wb_get_keys(void)` — returns current `key_mask`.
  - `int32_t wb_get_mouse(int32_t *out_x, int32_t *out_y, uint32_t *out_buttons)` — writes canvas-relative pointer coordinates and button mask into Wasm linear memory (validated via WAMR pointer bounds checks).

### C. Audio Output (PCM Ring Buffer -> OS Audio Driver)
- **Host Audio API:**
  - `int32_t wb_audio_init(int32_t sample_rate, int32_t channels)` — opens/configures a lock-free S16LE PCM ring buffer connected to the SpiceOS audio output driver (or stubs cleanly if no audio hardware is present).
  - `int32_t wb_audio_write(const int16_t *pcm_samples, uint32_t byte_len)` (WAMR signature `"(*~)i"`) — copies signed 16-bit PCM samples from Wasm linear memory into the host audio ring buffer and returns bytes queued.

---

## 3. Instance Lifecycle & Crash Isolation
- Support running **multiple concurrent `.wasm` apps** (`WasmAppContext g_apps[MAX_WASM_APPS]`).
- Store `WasmAppContext *` in `wasm_runtime_set_user_data(exec_env, app)` so every host call knows which window/instance invoked it.
- **Clean Teardown:** When the user clicks the window's close button (`LV_EVENT_CLICKED` on close btn) OR if `wasm_runtime_call_wasm` / `wasm_runtime_call_indirect` traps (e.g., Wasm out-of-bounds memory access or division by zero):
  1. Stop and delete the app's `lv_timer`.
  2. Display an error dialog/status if a Wasm trap occurred (never crash the Workbench!).
  3. Destroy `exec_env`, deinstantiate `module_inst`, unload `module`, free the `lv_canvas` framebuffer, close audio handle, and delete the `lv_win`.

---

## 4. Workbench MIME-Type & Launcher Integration
1. **Launcher Entry Point (`wb_launch_wasm(const char *filepath, int argc, char **argv)`):**
   - Reads the `.wasm` binary from the `newlib` filesystem into a bounded buffer.
   - Configures WASI arguments (`wasm_runtime_set_wasi_args`) with `argv` and preopened sandbox directory (e.g., `/apps/data` or current directory) so `.wasm` apps can load assets/saves safely.
   - Instantiates the module, resolves `_start` (or `main`), and executes initialization. If the app registered a `tick_cb_idx`, keep the instance alive in the LVGL event loop until the window is closed; otherwise clean up immediately after `_start` finishes.
2. **File Manager / MIME Registry:**
   - Map file extension `.wasm` and MIME type `application/wasm` to `wb_launch_wasm()`.
   - Register a CLI command `wasmrun <file.wasm> [args...]` and double-click file-manager association in the Workbench.

---

## 5. Deliverables Requested from the AI
1. `platform_cheri_spice.h` & `platform_cheri_spice.c` (WAMR `newlib` + purecap CHERI platform layer).
2. `wb_wasm_host.h` & `wb_wasm_host.c` (WAMR initialization, `workbench` native symbols for LVGL canvas/widgets, keyboard/mouse input, PCM audio, lifecycle cleanup, and `wb_launch_wasm()`).
3. Workbench MIME-type registration hook connecting `.wasm` / `application/wasm` to `wb_launch_wasm()`.
4. A sample standalone `demo_app.c` compiled with WASI-SDK (`clang --target=wasm32-wasi -Wl,--allow-undefined -Wl,--export-table`) demonstrating `wb_create_canvas_window`, `wb_blit`, `wb_get_keys`, `wb_get_mouse`, and `wb_audio_write`.


## Running the demo on SpiceOS

**Signal Vault** is an original first-person maze built as `build/wasm/doom.wasm`.
Double-click `doom.wasm` in the Workbench drawer or enter `wasmrun /doom.wasm`
in SpiceShell. Use Up and Down to move and Left and Right to turn. Clicking
either side of the canvas also turns the camera. Collect the three amber
signals. Space plays a test chime and Enter restarts after all three signals
are collected.

Build and install Workbench and the demo at the root of a SpiceFS image with
`make wasm-demo DISK_IMAGE=build/qemu-wasm-demo.img`. Then boot that image
with `make run DISK_IMAGE=build/qemu-wasm-demo.img`. The demo build can use
WASI SDK Clang via `WASM_CC=/path/to/wasi-sdk/bin/clang`. Ordinary Clang
with WebAssembly support also builds this freestanding sample. Workbench
builds the pinned WAMR source using the SpiceOS CHERI SDK and newlib headers.
The build fetches the pinned WAMR Git revision into `build/wamr/source`
when that directory is missing. To prepare it offline, supply the matching
release archive with `WAMR_ARCHIVE=/path/to/WAMR-2.4.4.tar.gz`. The archive
override is checked against the pinned checksum. [WAMR 2.4.4 release](https://github.com/bytecodealliance/wasm-micro-runtime/releases/tag/WAMR-2.4.4)

The runtime uses WAMR's fast interpreter with software memory checks and
instruction limits. Workbench supports up to four live canvas windows.
The audio bridge accepts 44.1 kHz PCM16 mono or stereo from one application
at a time, using the existing SpiceOS output device. The native import declarations
are in [workbench_wasm.h](apps/wasm/workbench_wasm.h).

The SpiceOS WASI Preview 1 implementation supports arguments, empty environment,
console output, monotonic time, process exit, and read-only access relative to
the `/apps/data` preopen when it exists. File writes and additional WASI
imports require further porting. WASI applications can use their own guest
libc allocator. The optional WAMR built-in libc and native LVGL widget
wrappers are outside the current canvas host API.

Run `make test-wasm QEMU_SYSTEM=/path/to/qemu-system-riscv64cheri` to exercise
the launcher, input, audio, multiple instances, the instruction limit and
WASI in a disposable QEMU image.
