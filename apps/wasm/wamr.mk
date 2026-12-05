# WAMR uses a pinned Git checkout, with a verified release archive override.
WAMR = build/wamr/source
WAMR_ARCHIVE ?=
WAMR_LIB = build/wamr/libiwasm.a
WAMR_HEADERS = -I apps/wasm -I $(WAMR)/core/iwasm/include
WASM_CC ?= clang
WASM_FLAGS = --target=wasm32-wasi -O2 -nostdlib -ffreestanding -fno-builtin -Wl,--export-table -Wl,--allow-undefined

$(WAMR):
ifneq ($(WAMR_ARCHIVE),)
	python3 tools/fetch_wamr.py "$(WAMR_ARCHIVE)" "$@"
else
	python3 tools/checkout_dependency.py "$@" https://github.com/bytecodealliance/wasm-micro-runtime.git 8c18e3f68b16c4bcaf05996b2636f6ed2b4cf629
endif

$(WAMR_LIB): apps/wasm/platform_cheri_spiceos.c apps/wasm/platform_cheri_spiceos.h apps/wasm/platform_internal.h apps/wasm/compiled_pointer.h tools/build_wamr.py tools/fetch_wamr.py
$(WAMR_LIB): | $(WAMR) build/runtime/newlib-purecap/sysroot/usr/include/math.h
	python3 tools/build_wamr.py "$(CC)" "$(dir $(CC))llvm-ar" "$(WAMR)"

$(WORKBENCH_BUILD)/wb_wasm_host.o: apps/wasm/wb_wasm_host.c apps/wasm/wb_wasm_host.h apps/wasm/wb_wasi.inc $(WAMR_LIB) | $(WORKBENCH_BUILD)
	$(CC) $(WB_CFLAGS) $(WAMR_HEADERS) -c $< -o $@

build/wasm/doom.wasm: apps/wasm/demo_app.c apps/wasm/workbench_wasm.h
	mkdir -p $(@D)
	$(WASM_CC) $(WASM_FLAGS) $< -o $@

.PHONY: wasm-demo test-wasm
wasm-demo: workbench.bin build/wasm/doom.wasm
	python3 tools/install_wasm_demo.py "$(DISK_IMAGE)" workbench.bin build/wasm/doom.wasm

build/wasm/loop.wasm: apps/wasm/test_app.c
	mkdir -p $(@D)
	$(WASM_CC) $(WASM_FLAGS) -DTEST_LOOP $< -o $@

build/wasm/probe.wasm: apps/wasm/test_app.c
	mkdir -p $(@D)
	$(WASM_CC) $(WASM_FLAGS) $< -o $@

test-wasm: kernel.elf workbench.bin build/wasm/doom.wasm build/wasm/loop.wasm build/wasm/probe.wasm
	python3 tools/test_lvgl_qemu.py --wasm --qemu "$(QEMU_SYSTEM)"
