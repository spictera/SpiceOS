.DEFAULT_GOAL := all

CHERI=/home/daleto/cheri/output/sdk/bin
QEMU=/home/daleto/cheri/output/sdk/bin
# Override explicitly to compare a private low-latency emulator build.
QEMU_SYSTEM ?= $(QEMU)/qemu-system-riscv64cheri

# Prefer an installed full WebKit desktop for interactive runs. Explicit
# disk overrides, installer targets and legacy tests keep their own disks.
SPICENET_DIR = build/spicenet
WEBKIT_DESKTOP_DISK ?= $(SPICENET_DIR)/desktop-webkit.img
ifneq ($(filter run,$(MAKECMDGOALS)),)
ifneq ($(wildcard $(WEBKIT_DESKTOP_DISK)),)
DISK_IMAGE ?= $(WEBKIT_DESKTOP_DISK)
endif
endif
DISK_IMAGE ?= qemu-spicefs-standalone.img
DISK_IMAGE_SIZE ?= 16M
DISPLAY_BACKEND ?= sdl
CAMERA_SHM ?=
CAMERA_QMP ?=
ifneq ($(strip $(CAMERA_SHM)),)
QEMU_CAMERA = -object memory-backend-file,id=cam0,size=8192,share=on,mem-path="$(CAMERA_SHM)" -device ivshmem-plain,memdev=cam0
endif
ifneq ($(strip $(CAMERA_QMP)),)
QEMU_CAMERA_QMP = -qmp unix:"$(CAMERA_QMP)",server=on,wait=off
endif
QEMU_AUDIO_BACKEND ?= sdl,id=snd0
POINTER_DEVICE ?= virtio-tablet-device

CC=$(CHERI)/clang
LD=$(CHERI)/ld.lld
OBJCOPY=$(CHERI)/llvm-objcopy

#         -march=rv64gxcheri \
#         -march=rv64gcxcheri \

CFLAGS = -target riscv64-unknown-freebsd-purecap \
         -march=rv64gxcheri -mabi=l64pc128 \
         -mno-relax -ffreestanding -nostdlib -O2 -static \
         -fno-plt -fno-pic \
	 -I .

LWIP_DIR = third_party/lwip
TLS_DIR = third_party/mbedtls-networking
LWIP_BUILD = build/lwip
LWIP_SOURCES = \
	$(LWIP_DIR)/src/core/def.c \
	$(LWIP_DIR)/src/core/dns.c \
	$(LWIP_DIR)/src/core/inet_chksum.c \
	$(LWIP_DIR)/src/core/init.c \
	$(LWIP_DIR)/src/core/ip.c \
	$(LWIP_DIR)/src/core/mem.c \
	$(LWIP_DIR)/src/core/memp.c \
	$(LWIP_DIR)/src/core/netif.c \
	$(LWIP_DIR)/src/core/pbuf.c \
	$(LWIP_DIR)/src/core/raw.c \
	$(LWIP_DIR)/src/core/stats.c \
	$(LWIP_DIR)/src/core/sys.c \
	$(LWIP_DIR)/src/core/tcp.c \
	$(LWIP_DIR)/src/core/tcp_in.c \
	$(LWIP_DIR)/src/core/tcp_out.c \
	$(LWIP_DIR)/src/core/timeouts.c \
	$(LWIP_DIR)/src/core/udp.c \
	$(LWIP_DIR)/src/core/ipv4/dhcp.c \
	$(LWIP_DIR)/src/core/ipv4/acd.c \
	$(LWIP_DIR)/src/core/ipv4/etharp.c \
	$(LWIP_DIR)/src/core/ipv4/icmp.c \
	$(LWIP_DIR)/src/core/ipv4/ip4.c \
	$(LWIP_DIR)/src/core/ipv4/ip4_addr.c \
	$(LWIP_DIR)/src/netif/ethernet.c
LWIP_OBJECTS = $(patsubst $(LWIP_DIR)/src/%.c,$(LWIP_BUILD)/%.o,$(LWIP_SOURCES))

LDFLAGS = -fuse-ld=lld -T kernel.ld -Wl,--build-id=none
# Specific flags for filsystem service
USER_LDFLAGS = -fuse-ld=lld -T user.ld -Wl,--build-id=none
FILESYSTEM_BUILD = build/filesystem
FILESYSTEM_OBJECTS = $(FILESYSTEM_BUILD)/spice_fs.o \
	$(FILESYSTEM_BUILD)/filesystem_service.o \
	$(FILESYSTEM_BUILD)/module_header.o \
	$(FILESYSTEM_BUILD)/uart.o

EXEC_DIR = exec
EXEC_BUILD = build/exec
MEMORY_SOURCES = exec/memory_platform.c \
	exec/memory_physical.c \
	exec/memory_slab.c \
	exec/memory_allocator.c \
	exec/ExecAllocMem.c \
	exec/ExecFreeMem.c \
	exec/ExecAllocVec.c \
	exec/ExecFreeVec.c \
	exec/ExecAvailMem.c \
	exec/ExecAllocAbs.c \
	exec/ExecCreateMemList.c \
	exec/ExecAddMemList.c \
	exec/ExecRemMemList.c \
	exec/ExecAllocPooled.c  \
	exec/ExecCreatePool.c  \
	exec/ExecDeletePool.c  \
	exec/ExecFreePooled.c

EXEC_SOURCES = $(MEMORY_SOURCES) \
	exec/task_join.c \
	exec/wait_word.c \
	exec/task_storage.c \
	exec/BlockCurrentTask.c \
	exec/DisableTimerInterrupts.c \
	exec/ExecAddDevice.c \
	exec/ExecAddHead.c \
	exec/ExecAddLibrary.c \
	exec/ExecAddTail.c \
	exec/ExecAddTask.c \
	exec/ExecCloseLibrary.c \
	exec/ExecCreateIORequest.c \
	exec/ExecCreateMsgPort.c \
	exec/ExecCloseDevice.c \
	exec/ExecDoIO.c \
	exec/ExecCurrentHart.c \
	exec/CurrentTask.c \
	exec/ExecDeleteIORequest.c \
	exec/ExecDeleteMsgPort.c \
	exec/ExecEnableHartInterrupts.c \
	exec/ExecEnqueue.c \
	exec/ExecInsert.c \
	exec/ExecFindTask.c \
	exec/ExecGetMsg.c \
	exec/ExecNewList.c \
	exec/ExecOpenDevice.c \
	exec/ExecOpenLibrary.c \
	exec/ExecRemHead.c \
	exec/ExecRemLibrary.c \
	exec/ExecRemove.c \
	exec/ExecRemTail.c \
	exec/ExecPutMsg.c \
	exec/ExecReplyMsg.c \
	exec/ExecWaitPort.c \
	exec/ExecWakeTask.c \
	exec/InitExecLibrary.c \
	exec/IsMessagePort.c \
	exec/MessageCredentials.c \
	exec/kernel_services.c \
	exec/Lock.c \
	exec/SignalHart.c \
	exec/RestoreTimerInterrupts.c \
	exec/Unlock.c \

EXEC_H = \
	exec/task_join.h \
	exec/wait_word.h \
	exec/task_storage.h \
	exec/smp_config.h \
	exec/ctx_offsets.h \
	exec/ports.h \
	exec/types.h \
	exec/lists.h \
	exec/io.h \
	exec/devices.h \
	exec/execbase.h \
	exec/internal.h \
	exec/memory.h \
	exec/memory_page.h \
	exec/memory_internal.h \
	exec/memory_capability.h \
	exec/legacy_compat.h

EXEC_OBJECTS = $(patsubst $(EXEC_DIR)/%.c,$(EXEC_BUILD)/%.o,$(EXEC_SOURCES))

# Hybrid legacy-RISC-V compartment implementation. The library definition
# (the public LegacyLibrary_t header) lives in libraries/legacy_library.h; the
# code lives here under legacy/.
LEGACY_DIR = legacy
LEGACY_BUILD = build/legacy
LEGACY_SOURCES = legacy/library.c \
	legacy/dispatch.c \
	legacy/linux_syscall.c \
	legacy/legacy_isa.c

LEGACY_OBJECTS = $(patsubst $(LEGACY_DIR)/%.c,$(LEGACY_BUILD)/%.o,$(LEGACY_SOURCES))

DEVICE_SOURCES = \
	devices/EnumerateVirtioDevices.c \
	devices/FindDevice.c \
	devices/FindDeviceByDriver.c \
	devices/driver_io.c \
	devices/GetDeviceAt.c \
	devices/GetDeviceCount.c \
	devices/LockDevices.c \
	devices/RegisterDevice.c \
	devices/RegisterPciAudio.c \
	devices/RegisterPlatformDevice.c \
	devices/UnlockDevices.c \
	devices/VirtioRegisters.c \
	devices/VirtioTypeName.c \
	devices/device_drivers.c \
	devices/device_service.c \
	devices/main.c \
	devices/virtio.block/block.c \
	devices/virtio.block/device.c \
	devices/virtio.gpu/gpu.c \
	devices/virtio.gpu/device.c \
	devices/virtio.input/input.c \
	devices/virtio.input/device.c \
	devices/virtio.network/network.c \
	devices/virtio.network/device.c \
	devices/virtio.network/ethernet.c \
	devices/virtio.entropy/entropy.c \
	devices/virtio.entropy/device.c \
	devices/platform.audio/ac97_audio.c \
	devices/platform.camera/device.c \
	devices/platform.serial/uart.c \
	devices/platform.serial/device.c \
	devices/platform.rtc/rtc.c \
	devices/platform.rtc/device.c
DEVICE_OBJECTS = $(patsubst devices/%.c,build/devices/%.o,$(DEVICE_SOURCES))

SERVICE_SOURCES = \
	services/FindService.c \
	services/ServiceStart.c \
	services/StartFilesystemService.c \
	services/StartNetworkingService.c \
	services/notification.c \
	services/service_registry.c
SERVICE_OBJECTS = $(patsubst services/%.c,build/services/%.o,$(SERVICE_SOURCES))

FILESYSTEM_CLIENT_OBJECT = build/filesystem/fs_client.o

CLANG_RESOURCE_INC := $(shell $(CC) -print-resource-dir)/include

ESPEAK_DIR = third_party/espeak-ng
ESPEAK_BUILD = build/espeak-purecap
ESPEAK_CFLAGS = $(filter-out -I . -fno-pic,$(CFLAGS)) \
	-nostdinc \
	-I$(abspath apps/speak/compat) \
	-isystem $(abspath $(NEWLIB_PURECAP)/sysroot/usr/include) \
	-isystem $(CLANG_RESOURCE_INC) \
	-idirafter $(abspath .) \
	-D_GNU_SOURCE \
	-fPIC -fno-builtin \
	-ffunction-sections -fdata-sections

all: $(DISK_IMAGE) $(EXEC_OBJECTS) kernel.elf workbench.bin modplayer.bin mp3player.bin videoplayer.bin narrator.bin icon-package host-espeak-data
	python3 tools/prepare_standalone_image.py $(DISK_IMAGE)
	python3 tools/install_workbench.py "$(DISK_IMAGE)" workbench.bin $(if $(DESKTOP_WEBCORE),"$(DESKTOP_WEBCORE)")
	python3 tools/install_modplayer.py $(DISK_IMAGE) modplayer.bin
	python3 tools/install_mp3player.py $(DISK_IMAGE) mp3player.bin
	python3 tools/install_videoplayer.py $(DISK_IMAGE) videoplayer.bin
	python3 tools/install_icons.py $(DISK_IMAGE)
	python3 tools/install_espeak_data.py $(DISK_IMAGE) narrator.bin

trap.o: trap.S exec/ctx_offsets.h exec/smp_config.h
	$(CC) $(CFLAGS) -c $< -o $@

boot.o: boot.S exec/smp_config.h filesystem_service.bin networking_service.bin
	$(CC) $(CFLAGS) -c $< -o $@

$(FILESYSTEM_BUILD):
	mkdir -p $@

$(FILESYSTEM_BUILD)/spice_fs.o: filesystem/spice_fs.c filesystem/spice_fs.h filesystem/consent.inc services/notification.h workbench/identity.h devices/virtio.block/block.h proto/exec.h exec/execbase.h exec/ports.h | $(FILESYSTEM_BUILD)
	$(CC) $(CFLAGS) -fno-builtin -c $< -o $@

$(FILESYSTEM_BUILD)/filesystem_service.o: filesystem/filesystem_service.c filesystem/spice_fs.h | $(FILESYSTEM_BUILD)
	$(CC) $(CFLAGS) -fno-builtin -c $< -o $@

$(FILESYSTEM_BUILD)/module_header.o: filesystem/module_header.S user.ld | $(FILESYSTEM_BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

filesystem_service.elf: $(FILESYSTEM_OBJECTS) user.ld
	$(CC) $(CFLAGS) $(USER_LDFLAGS) $(FILESYSTEM_OBJECTS) -o $@

filesystem_service.bin: filesystem_service.elf
	$(OBJCOPY) -O binary $< $@

exec.o: exec.c exec/types.h libraries/device_library.h devices/virtio.block/block.h libraries/dos_library.h libraries/display_library.h devices/virtio.gpu/gpu.h devices/virtio.input/input.h services/service.h services/filesystem_service.h filesystem/spice_fs.h kernel_services.h devices/virtio.network/network.h devices/virtio.entropy/entropy.h
	$(CC) $(CFLAGS) -c $< -o $@

build/libraries/network_library.o: libraries/network_library.c libraries/network_library.h networking/service.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

WORKBENCH_BUILD = build/workbench
LVGL_DIR = third_party/lvgl
LVGL_BUILD = build/lvgl
LVGL_SOURCES = $(shell find $(LVGL_DIR)/src -name '*.c' 2>/dev/null)
LVGL_OBJECTS = $(patsubst $(LVGL_DIR)/src/%.c,$(LVGL_BUILD)/%.o,$(LVGL_SOURCES))
WB_INCLUDES = -I workbench/include -I $(LVGL_DIR) -DLV_CONF_INCLUDE_SIMPLE
WB_CFLAGS = $(CFLAGS) $(WB_INCLUDES) -Oz -ffunction-sections -fdata-sections -MMD -MP
WORKBENCH_OBJECTS = $(WORKBENCH_BUILD)/package.o $(WORKBENCH_BUILD)/main.o $(WORKBENCH_BUILD)/file_associations.o \
	$(WORKBENCH_BUILD)/uart.o \
	$(WORKBENCH_BUILD)/lvgl_backend.o \
	$(WORKBENCH_BUILD)/lvgl_desktop.o $(WORKBENCH_BUILD)/gesture.o \
	$(WORKBENCH_BUILD)/spice_ui.o \
	$(WORKBENCH_BUILD)/lvgl_memory.o \
	$(WORKBENCH_BUILD)/lvgl_font.o \
	$(WORKBENCH_BUILD)/lvgl_font_extra.o \
	$(WORKBENCH_BUILD)/keymap.o \
	$(WORKBENCH_BUILD)/keymap_preferences.o \
	$(WORKBENCH_BUILD)/string.o \
	$(WORKBENCH_BUILD)/module_header.o

# Rendering and input handling must keep pace with the audio producer.
$(LVGL_OBJECTS) $(WORKBENCH_BUILD)/lvgl_backend.o $(WORKBENCH_BUILD)/lvgl_desktop.o: WB_CFLAGS += -O2
$(LVGL_OBJECTS) $(WORKBENCH_BUILD)/lvgl_backend.o $(WORKBENCH_BUILD)/lvgl_desktop.o: Makefile

$(WORKBENCH_BUILD):
	mkdir -p $@

$(WORKBENCH_BUILD)/main.o: workbench/main.c workbench/include/lvgl_backend.h workbench/include/lv_conf.h | $(WORKBENCH_BUILD)
	$(CC) $(WB_CFLAGS) -c $< -o $@

$(WORKBENCH_BUILD)/spice_ui.o: workbench/src/spice_ui.c workbench/include/spice_ui.h workbench/include/lv_conf.h | $(WORKBENCH_BUILD)
	$(CC) $(WB_CFLAGS) -fno-builtin -c $< -o $@

$(WORKBENCH_BUILD)/%.o: workbench/src/%.c workbench/include/lvgl_backend.h workbench/include/lv_conf.h | $(WORKBENCH_BUILD)
	$(CC) $(WB_CFLAGS) -fno-builtin -c $< -o $@

$(LVGL_BUILD)/%.o: $(LVGL_DIR)/src/%.c workbench/include/lv_conf.h
	mkdir -p $(@D)
	$(CC) $(WB_CFLAGS) -fno-builtin -c $< -o $@

$(WORKBENCH_BUILD)/module_header.o: workbench/module_header.S workbench/desiree_icons.argb workbench/user.ld | $(WORKBENCH_BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(WORKBENCH_BUILD)/load.o: workbench/load.c workbench/load.h workbench/module.h libraries/dos_library.h $(EXEC_H) | $(WORKBENCH_BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

include apps/wasm/wamr.mk
include third-party.mk
include apps/browser/netsurf.mk

WORKBENCH_OBJECTS += $(WORKBENCH_BUILD)/wb_wasm_host.o
# Reparse after cloning so the LVGL and browser source lists are complete.
WORKBENCH_CHECKOUTS := $(LVGL_DIR) $(BROWSER_BUILD_CHECKOUTS)
WORKBENCH_MISSING := $(filter-out $(wildcard $(WORKBENCH_CHECKOUTS)),$(WORKBENCH_CHECKOUTS))
ifneq ($(WORKBENCH_MISSING),)
workbench.elf: $(WORKBENCH_MISSING)
	if test -d "$(firstword $(WORKBENCH_MISSING))"; then $(MAKE) $@; fi
else
workbench.elf: $(WORKBENCH_OBJECTS) $(LVGL_OBJECTS) $(BROWSER_ENGINE_OBJECTS) $(BROWSER_OBJECTS) $(WAMR_LIB) workbench/user.ld
	$(CC) $(CFLAGS) -fuse-ld=lld -T workbench/user.ld -Wl,--build-id=none -Wl,--gc-sections $(WORKBENCH_OBJECTS) $(LVGL_OBJECTS) $(BROWSER_ENGINE_OBJECTS) $(BROWSER_OBJECTS) $(WAMR_LIB) -o $@
endif

workbench.bin: workbench.elf
	$(OBJCOPY) -O binary $< $@

kernel_string.o: kernel_string.c string.h stdlib.h
	$(CC) $(CFLAGS) -fno-builtin -c $< -o $@

$(LWIP_BUILD):
	mkdir -p $@

$(LWIP_BUILD)/%.o: $(LWIP_DIR)/src/%.c | $(LWIP_BUILD)
	mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@

$(EXEC_BUILD):
	mkdir -p $@

EXEC_PARK_H = exec/task_park.h exec/task_registers.h exec/register_snapshot.h
$(EXEC_BUILD)/kernel_services.o $(EXEC_BUILD)/task_join.o: $(EXEC_PARK_H)

$(EXEC_BUILD)/%.o: $(EXEC_DIR)/%.c $(EXEC_H) | $(EXEC_BUILD)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

build/services/%.o: services/%.c services/service.h services/service_internal.h $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

build/services/StartFilesystemService.o: services/filesystem_service.h filesystem/module.h

$(FILESYSTEM_CLIENT_OBJECT): filesystem/fs_client.c filesystem/spice_fs.h services/service.h $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

build/libraries/device_library.o: libraries/device_library.c libraries/device_library.h devices/virtio.h exec/types.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/devices:
	mkdir -p $@

build/devices/platform.rtc/rtc.o build/devices/platform.rtc/device.o: devices/platform.rtc/rtc.h

build/devices/%.o: devices/%.c devices/virtio.h devices/driver.h libraries/device_library.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

build/libraries/dos_library.o: libraries/dos_library.c libraries/dos_library.h filesystem/spice_fs.h services/service.h kernel_services.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

kernel.o: kernel.c services/filesystem_service.h exec/types.h exec/ctx_offsets.h exec/smp_config.h kernel_services.h
	$(CC) $(CFLAGS) -c $< -o $@

trap_c.o: trap_c.c $(EXEC_H)
	$(CC) $(CFLAGS) -c $< -o $@

KERNEL_OBJECTS = build/installer/package.o $(EXEC_OBJECTS) $(DEVICE_OBJECTS) $(SERVICE_OBJECTS) $(FILESYSTEM_CLIENT_OBJECT) $(WORKBENCH_BUILD)/load.o boot.o kernel.o trap.o trap_c.o exec.o build/libraries/device_library.o build/libraries/dos_library.o build/libraries/display_library.o kernel_string.o build/libc/string.o build/libraries/network_library.o build/libraries/location_library.o build/libraries/program_library.o $(LEGACY_OBJECTS) build/networking/client.o

build/installer/package.o: installer/package.c installer/package.h libraries/dos_library.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(WORKBENCH_BUILD)/package.o: installer/package.c installer/package.h libraries/dos_library.h | $(WORKBENCH_BUILD)
	$(CC) $(WB_CFLAGS) -c $< -o $@

$(WORKBENCH_BUILD)/lvgl_desktop.o: workbench/src/spice_commands.inc workbench/src/spice_shell.inc workbench/src/desktop_settings.inc workbench/src/consent_prompt.inc installer/package.h apps/whisper/voice.h apps/whisper/gesture_prefs.h
exec.o: installer/package.h

kernel.elf: $(KERNEL_OBJECTS) filesystem_service.bin networking_service.bin kernel.ld
	$(CC) $(CFLAGS) $(LDFLAGS) $(KERNEL_OBJECTS) -o $@

$(DISK_IMAGE):
	@if [ ! -e "$@" ]; then truncate -s $(DISK_IMAGE_SIZE) "$@"; fi

icon-package:
	python3 tools/make_icons.py
	python3 tools/make_native_icons.py

PACKAGE_VERSION ?= 0.1.0
DESKTOP_PACKAGE ?= build/spiceos-desktop.spice

.PHONY: desktop-package
desktop-package: workbench.bin icon-package
	mkdir -p "$(dir $(DESKTOP_PACKAGE))"
	python3 tools/package_desktop.py "$(DESKTOP_PACKAGE)" --version "$(PACKAGE_VERSION)"

NATIVE_DESKTOP_PACKAGE ?= build/spiceos-desktop.native.spice
INSTALLER_PACKAGE ?= $(NATIVE_DESKTOP_PACKAGE)

INSTALLER_APP_PACKAGES ?= $(APP_PACKAGE_DIR)/modplayer.spice \
	$(APP_PACKAGE_DIR)/mp3player.spice \
	$(APP_PACKAGE_DIR)/videoplayer.spice \
	$(APP_PACKAGE_DIR)/narrator.spice
INSTALLER_BUNDLE ?= build/installer-bundle.native.bin

.PHONY: installer-bundle
installer-bundle: $(INSTALLER_BUNDLE)

$(INSTALLER_BUNDLE): $(INSTALLER_PACKAGE) $(INSTALLER_APP_PACKAGES) tools/make_installer_bundle.py
	mkdir -p "$(@D)"
	python3 tools/make_installer_bundle.py "$@" $(INSTALLER_PACKAGE) $(INSTALLER_APP_PACKAGES)

.PHONY: native-desktop-package kernel-install.elf
native-desktop-package: $(NATIVE_DESKTOP_PACKAGE)

$(NATIVE_DESKTOP_PACKAGE): kernel.elf workbench.bin icon-package tools/package_desktop.py tools/pack_native.py tools/spice.py
	mkdir -p "$(@D)"
	python3 tools/package_desktop.py "$@" --native --version "$(PACKAGE_VERSION)"

APP_PACKAGE_DIR ?= build/packages
SCUMMVM_PROGRAM ?= build/scummvm/ScummVM
SCUMMVM_PACKAGE_VERSION ?= 2.9.1

.PHONY: app-packages scummvm-package modplayer-package mp3player-package videoplayer-package narrator-package
app-packages: scummvm-package modplayer-package mp3player-package videoplayer-package narrator-package

scummvm-package:
	@test -f "$(SCUMMVM_PROGRAM)" || { echo "Build ScummVM first (see apps/scummvm/README.md)"; exit 1; }
	python3 tools/package_app.py scummvm "$(SCUMMVM_PROGRAM)" "$(APP_PACKAGE_DIR)/scummvm.spice" --version "$(SCUMMVM_PACKAGE_VERSION)"

modplayer-package: modplayer.bin
	python3 tools/package_app.py modplayer "$<" "$(APP_PACKAGE_DIR)/modplayer.spice" --version "$(PACKAGE_VERSION)"

mp3player-package: mp3player.bin
	python3 tools/package_app.py mp3player "$<" "$(APP_PACKAGE_DIR)/mp3player.spice" --version "$(PACKAGE_VERSION)"

videoplayer-package: videoplayer.bin
	python3 tools/package_app.py videoplayer "$<" "$(APP_PACKAGE_DIR)/videoplayer.spice" --version "$(PACKAGE_VERSION)"

narrator-package: narrator.bin host-espeak-data
	python3 tools/package_app.py narrator "$<" "$(APP_PACKAGE_DIR)/narrator.spice" --version "$(PACKAGE_VERSION)"

kernel-install.elf: $(KERNEL_OBJECTS) filesystem_service.bin networking_service.bin kernel.ld installer/boot_payload.S $(INSTALLER_PACKAGE)
	mkdir -p build/installer
	$(CC) $(CFLAGS) -DINSTALLER_PACKAGE_PATH='"$(abspath $(INSTALLER_PACKAGE))"' -c installer/boot_payload.S -o build/installer/boot_payload.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(KERNEL_OBJECTS) build/installer/boot_payload.o -o $@

INSTALLER_FIRMWARE ?= build/spiceos-installer-fw.bin
INSTALLER_USB ?= build/spiceos-installer-usb.img
MTOOLS_MCOPY ?= mcopy
QEMU_BOOT_ARGS ?= -bios none -kernel kernel.elf
QEMU_BOOT_FILES ?= kernel.elf
QEMU_SMP ?= 4

.PHONY: installer-firmware installer-usb installer-usb-all installer-bundle run-usb-installer run-bootable-disk
installer-firmware: $(INSTALLER_FIRMWARE)
installer-usb: $(INSTALLER_USB)

# USB media that installs the desktop and every separate application package.
installer-usb-all: kernel-install.elf-bundle tools/make_installer_usb.py
	mkdir -p "$(dir $(INSTALLER_USB))"
	python3 tools/make_installer_usb.py kernel-install.elf-bundle "$(INSTALLER_USB)" --mcopy "$(MTOOLS_MCOPY)"

kernel-install.elf-bundle: $(KERNEL_OBJECTS) filesystem_service.bin networking_service.bin kernel.ld installer/boot_payload.S $(INSTALLER_BUNDLE)
	mkdir -p build/installer
	$(CC) $(CFLAGS) -DINSTALLER_PACKAGE_PATH='"$(abspath $(INSTALLER_BUNDLE))"' -c installer/boot_payload.S -o build/installer/boot_payload.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(KERNEL_OBJECTS) build/installer/boot_payload.o -o $@

$(INSTALLER_FIRMWARE): $(UBOOT_ARCHIVE) installer/uboot/spiceosload.c tools/build_installer_firmware.py
	@test -n "$(UBOOT_ARCHIVE)" || { echo "Set UBOOT_ARCHIVE to the U-Boot v2025.10 source tarball"; exit 1; }
	python3 tools/build_installer_firmware.py "$(UBOOT_ARCHIVE)" "$@" --llvm-bin "$(CHERI)"

$(INSTALLER_USB): kernel-install.elf tools/make_installer_usb.py
	mkdir -p "$(@D)"
	python3 tools/make_installer_usb.py kernel-install.elf "$@" --mcopy "$(MTOOLS_MCOPY)"

run-usb-installer: $(INSTALLER_FIRMWARE)
	@test -f "$(INSTALLER_USB)" || { echo "Run make installer-usb to build the installer media"; exit 1; }
	test -f "$(DISK_IMAGE)"
	$(QEMU_SYSTEM) -M virt -accel tcg,thread=single -m 1G -smp 2 -cpu any -display none -serial stdio \
		-bios "$(INSTALLER_FIRMWARE)" -global virtio-mmio.force-legacy=false \
		-device qemu-xhci,id=xhci \
		-drive "if=none,id=installusb,format=raw,readonly=on,file=$(INSTALLER_USB)" \
		-device usb-storage,bus=xhci.0,drive=installusb \
		-drive "if=none,id=disk0,format=raw,file=$(DISK_IMAGE)" \
		-device virtio-blk-device,drive=disk0

run-bootable-disk: $(INSTALLER_FIRMWARE)
	$(MAKE) run-installed QEMU_SMP=2 QEMU_BOOT_FILES= QEMU_BOOT_ARGS='-bios "$(INSTALLER_FIRMWARE)"'

# A separate persistent image keeps existing installations untouched.
.PHONY: run-standalone
run-standalone:
	python3 tools/prepare_standalone_image.py qemu-spicefs-standalone.img
	$(MAKE) run DISK_IMAGE=qemu-spicefs-standalone.img

run: kernel.elf workbench.bin modplayer.bin mp3player.bin videoplayer.bin narrator.bin $(DISK_IMAGE) icon-package host-espeak-data
	@echo "Starting Workbench on $(DISK_IMAGE)"
	python3 tools/prepare_standalone_image.py $(DISK_IMAGE)
	python3 tools/install_workbench.py $(DISK_IMAGE) workbench.bin
	python3 tools/install_modplayer.py $(DISK_IMAGE) modplayer.bin
	python3 tools/install_mp3player.py $(DISK_IMAGE) mp3player.bin
	python3 tools/install_videoplayer.py $(DISK_IMAGE) videoplayer.bin
	python3 tools/install_icons.py $(DISK_IMAGE)
	python3 tools/install_espeak_data.py $(DISK_IMAGE) narrator.bin
	$(MAKE) run-installed DISK_IMAGE="$(DISK_IMAGE)"

.PHONY: run-installed
run-installed: $(QEMU_BOOT_FILES)
	test -f "$(DISK_IMAGE)"
	$(QEMU_SYSTEM) \
		-M virt \
		-accel tcg,thread=single \
		-m 1G \
		-smp $(QEMU_SMP) \
		-cpu any \
		-display $(DISPLAY_BACKEND) \
		-serial stdio \
		$(QEMU_BOOT_ARGS) \
		-global virtio-mmio.force-legacy=false \
		-drive if=none,id=disk0,format=raw,file=$(DISK_IMAGE) \
		-audiodev $(QEMU_AUDIO_BACKEND) \
		-device AC97,audiodev=snd0 \
		$(QEMU_CAMERA) \
		$(QEMU_CAMERA_QMP) \
		-device virtio-blk-device,drive=disk0 \
		-device virtio-keyboard-device \
		-device virtio-gpu-device,xres=1280,yres=800 \
		-device $(POINTER_DEVICE) \
		-netdev user,id=net0 \
		-device virtio-net-device,netdev=net0 \
		-object rng-random,id=rng0,filename=/dev/urandom \
		-device virtio-rng-device,rng=rng0

# Obsolete, regenerable build output. QEMU run directories are identified by
# the disk.img they leave behind (each is a 256 MB raw image plus logs and link
# maps from an iteration). Source checkouts (webkit-*, scummvm, wamr*,
# mediapipe-venv), downloaded packages, third_party and private emulator builds
# are kept.
clean:
	rm -f *.o *.elf *.bin
	rm -f build/*.o build/*.elf build/*.bin build/*.img build/*.log build/*.map build/*.saspkg build/*.spice
	rm -rf $(LWIP_BUILD) $(LVGL_BUILD) $(WORKBENCH_BUILD) $(NET_BUILD) build/tests build/exec build/filesystem build/installer build/packages build/videoplayer build/mp3player build/modplayer build/browser build/libraries build/devices build/services
	find build -maxdepth 5 -type f -name disk.img -printf '%h\n' | sort -u | xargs -r rm -rf
	find build -maxdepth 4 -type f \( -name '*.map' -o -name 'disk.img' -o -name '*.log' \) -delete

build/libraries/display_library.o: libraries/display_library.c libraries/display_library.h devices/virtio.gpu/gpu.h devices/virtio.input/input.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

$(WORKBENCH_BUILD)/lvgl_desktop.o: workbench/include/lvgl_icons.h libraries/dos_library.h libraries/display_library.h
$(WORKBENCH_BUILD)/lvgl_backend.o: libraries/display_library.h devices/virtio.input/input.h
$(EXEC_BUILD)/InitExecLibrary.o: libraries/display_library.h

.PHONY: test-lvgl
test-lvgl: kernel.elf workbench.bin
	python3 tools/test_lvgl_qemu.py --qemu $(QEMU_SYSTEM) --disk $(DISK_IMAGE)

-include $(wildcard $(WORKBENCH_OBJECTS:.o=.d) $(LVGL_OBJECTS:.o=.d))

HOST_CC ?= cc
.PHONY: test-lvgl-memory
.PHONY: test-browser-runtime
test-browser-runtime:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -pthread -fsanitize=address,undefined -g -O1 tools/test_browser_runtime.c -o build/tests/test-browser-runtime
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-browser-runtime
	$(HOST_CC) -std=c11 -Wall -Wextra -pthread -fsanitize=address,undefined -g -O1 tools/test_renderer_cache.c -o build/tests/test-renderer-cache
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-renderer-cache

test-lvgl-memory:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Iworkbench/include -I$(LVGL_DIR) -DLV_CONF_INCLUDE_SIMPLE -DWB_LVGL_MEMORY_HOST_TEST tools/test_lvgl_memory.c workbench/src/lvgl_memory.c -o build/tests/test-lvgl-memory
	build/tests/test-lvgl-memory

MEMORY_ALGORITHM_SOURCES = $(filter-out exec/memory_platform.c exec/ExecAllocPooled.c exec/ExecCreatePool.c exec/ExecDeletePool.c exec/ExecFreePooled.c,$(MEMORY_SOURCES))
.PHONY: test-exec-memory-host
test-exec-memory-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -O1 -g -Wall -Wextra -pthread -DEXEC_MEMORY_HOST_TEST -I. -Itools tools/test_exec_memory_host.c $(MEMORY_ALGORITHM_SOURCES) -o build/tests/test-exec-memory
	build/tests/test-exec-memory

build/tests/exec-memory-test.o: exec.c $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_MEMORY_SELF_TEST -c $< -o $@

build/tests/exec-memory-cases.o: tools/test_exec_memory_kernel.c tools/exec_memory_cases.h $(EXEC_PARK_H) $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -Itools -c $< -o $@

build/tests/trap-memory-test.o: trap.S exec/ctx_offsets.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_FPU_TEST_CLOBBER -c $< -o $@

kernel-memory-test.elf: kernel.elf build/tests/exec-memory-test.o build/tests/exec-memory-cases.o build/tests/trap-memory-test.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o trap.o,$(KERNEL_OBJECTS)) build/tests/exec-memory-test.o build/tests/exec-memory-cases.o build/tests/trap-memory-test.o -o $@

.PHONY: test-exec-memory
test-exec-memory: test-exec-memory-host kernel-memory-test.elf workbench.bin
	python3 tools/test_exec_memory_qemu.py --qemu $(QEMU_SYSTEM) --disk $(DISK_IMAGE)


NET_BUILD = build/networking
TLS_BUILD = build/networking/tls
NET_INCLUDES = -I networking -I networking/include -I $(LWIP_DIR)/src/include -I $(TLS_DIR)/include
NET_CFLAGS = $(CFLAGS) $(NET_INCLUDES) -DMBEDTLS_CONFIG_FILE='"net_tls_config.h"' -Os -fno-builtin -ffunction-sections -fdata-sections -MMD -MP -include string.h
TLS_SOURCES = $(wildcard $(TLS_DIR)/library/*.c)
TLS_OBJECTS = $(patsubst $(TLS_DIR)/library/%.c,$(TLS_BUILD)/%.o,$(TLS_SOURCES))
NET_OBJECTS = $(addprefix $(NET_BUILD)/,main.o tls.o libc.o string.o stdlib.o lwip_port.o uart.o module_header.o)

$(NET_OBJECTS): | $(LWIP_DIR) $(TLS_DIR)

$(NET_BUILD)/client.o: networking/client.c networking/service.h $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(NET_BUILD)/%.o: networking/%.c networking/service.h networking/internal.h networking/include/net_tls_config.h
	mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@

$(NET_BUILD)/lwip_port.o: networking/lwip_port.c networking/lwip_port.h networking/lwipopts.h networking/include/arch/cc.h
	mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@

$(NET_BUILD)/module_header.o: networking/module_header.S networking/user.ld
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(TLS_BUILD)/%.o: $(TLS_DIR)/library/%.c networking/include/net_tls_config.h
	mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@

# Mbed TLS objects are discovered from the checkout when Make parses this file.
NETWORK_CHECKOUTS := $(LWIP_DIR) $(TLS_DIR)
NETWORK_MISSING := $(filter-out $(wildcard $(NETWORK_CHECKOUTS)),$(NETWORK_CHECKOUTS))
ifneq ($(NETWORK_MISSING),)
networking_service.elf: $(NETWORK_MISSING)
	if test -d "$(firstword $(NETWORK_MISSING))"; then $(MAKE) $@; fi
else
networking_service.elf: $(NET_OBJECTS) $(LWIP_OBJECTS) $(TLS_OBJECTS) networking/user.ld
	$(CC) $(CFLAGS) -fuse-ld=lld -T networking/user.ld -Wl,--build-id=none,--gc-sections $(NET_OBJECTS) $(LWIP_OBJECTS) $(TLS_OBJECTS) -o $@
endif

networking_service.bin: networking_service.elf
	$(OBJCOPY) -O binary $< $@

build/services/StartNetworkingService.o: services/networking_service.h networking/module.h
$(EXEC_BUILD)/InitExecLibrary.o: devices/virtio.network/ethernet.h
-include $(wildcard $(NET_OBJECTS:.o=.d) $(TLS_OBJECTS:.o=.d) $(LWIP_OBJECTS:.o=.d))

$(LWIP_OBJECTS): networking/lwipopts.h networking/include/arch/cc.h networking/include/net_tls_config.h


build/tests/network-entry.o: exec.c $(EXEC_H) services/networking_service.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_NETWORK_SELF_TEST -c $< -o $@

build/tests/network-cases.o: tools/test_networking_kernel.c build/tests/network_fixture.h networking/service.h libraries/network_library.h services/service_internal.h services/notification.h
	$(CC) $(CFLAGS) -Ibuild/tests -c $< -o $@

kernel-network-test.elf: kernel.elf build/tests/network-entry.o build/tests/network-cases.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o,$(KERNEL_OBJECTS)) build/tests/network-entry.o build/tests/network-cases.o -o $@

.PHONY: test-networking
test-networking:
	python3 tools/test_networking_qemu.py --qemu $(QEMU_SYSTEM) --disk $(DISK_IMAGE)

exec.o: services/networking_service.h networking/module.h networking/service.h

build/devices/virtio.network/ethernet.o: networking/service.h services/service.h $(EXEC_H)
build/libraries/network_library.o: services/service.h
$(EXEC_BUILD)/InitExecLibrary.o: libraries/network_library.h

$(FILESYSTEM_BUILD)/ac97_audio.o: devices/platform.audio/ac97_audio.c devices/platform.audio/audio.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(WORKBENCH_BUILD)/ac97_audio.o: devices/platform.audio/ac97_audio.c devices/platform.audio/audio.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(FILESYSTEM_BUILD)/uart.o: devices/platform.serial/uart.c devices/platform.serial/uart.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(WORKBENCH_BUILD)/uart.o: devices/platform.serial/uart.c devices/platform.serial/uart.h
	mkdir -p $(@D)
	$(CC) $(WB_CFLAGS) -c $< -o $@

$(NET_BUILD)/uart.o: devices/platform.serial/uart.c devices/platform.serial/uart.h
	mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@

$(EXEC_BUILD)/ExecOpenDevice.o: devices/driver.h
$(FILESYSTEM_BUILD)/filesystem_service.o: devices/platform.serial/uart.h
kernel.o: devices/platform.serial/uart.h
-include $(wildcard $(DEVICE_OBJECTS:.o=.d))

.PHONY: test-device-layout
test-device-layout:
	python3 tools/test_networking_qemu.py --qemu $(QEMU_SYSTEM) --disk $(DISK_IMAGE) --reorder-devices

-include $(wildcard build/libraries/*.d)


$(WORKBENCH_BUILD)/keymap.o: libraries/keymap/keymap.c libraries/keymap/keymap.h
	mkdir -p $(@D)
	$(CC) $(WB_CFLAGS) -c $< -o $@

.PHONY: test-keymap-host test-keymap
test-keymap-host:
	python3 tools/test_keymap.py
test-keymap: kernel.elf workbench.bin
	python3 tools/test_lvgl_qemu.py --keyboard

.PHONY: test-browser-javascript
test-browser-javascript:
	python3 tools/test_browser_javascript.py

build/libraries/program_library.o: libraries/program_library.c libraries/program_library.h libraries/program_image.h exec/memory_capability.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fno-builtin -MMD -MP -c $< -o $@

$(LEGACY_BUILD)/library.o: legacy/library.c libraries/legacy_library.h legacy/dispatch.h legacy/linux_syscall.h legacy/stack.h exec/legacy_compat.h legacy/legacy_elf.h legacy/legacy_isa.h libraries/dos_library.h exec/execbase.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fno-builtin -MMD -MP -c $< -o $@

$(LEGACY_BUILD)/linux_syscall.o: legacy/linux_syscall.c legacy/linux_syscall.h legacy/dispatch.h exec/legacy_compat.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fno-builtin -MMD -MP -c $< -o $@

$(LEGACY_BUILD)/dispatch.o: legacy/dispatch.c legacy/dispatch.h exec/legacy_compat.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fno-builtin -MMD -MP -c $< -o $@

$(LEGACY_BUILD)/legacy_isa.o: legacy/legacy_isa.c legacy/legacy_isa.h exec/legacy_compat.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fno-builtin -MMD -MP -c $< -o $@

$(EXEC_BUILD)/InitExecLibrary.o: libraries/program_library.h libraries/legacy_library.h

include apps/modplayer/modplayer.mk
include apps/mp3player/mp3player.mk
include apps/videoplayer/videoplayer.mk

# Compile the same freestanding string implementation into each isolated image.
build/libc/string.o: libc/string.c string.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fno-builtin -c $< -o $@
$(WORKBENCH_BUILD)/string.o: libc/string.c string.h | $(WORKBENCH_BUILD)
	$(CC) $(WB_CFLAGS) -fno-builtin -c $< -o $@
$(NET_BUILD)/string.o: libc/string.c string.h
	mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@
$(NET_BUILD)/stdlib.o: kernel_string.c stdlib.h
	mkdir -p $(@D)
	$(CC) $(NET_CFLAGS) -c $< -o $@

.PHONY: test-libc-string
test-libc-string:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -fno-builtin -fsanitize=undefined -g tools/test_libc_string.c libc/string.c -o build/tests/test-libc-string
	build/tests/test-libc-string

# Isolated candidate evaluation; a failed ABI/build check returns nonzero.
NEWLIB_ARCHIVE ?=
.PHONY: probe-newlib-runtime
probe-newlib-runtime:
	python3 tools/probe_newlib_runtime.py --sdk "$(CHERI)/.." $(if $(NEWLIB_ARCHIVE),--archive "$(NEWLIB_ARCHIVE)")

NEWLIB_PURECAP = build/runtime/newlib-purecap
NEWLIB_EXEC_ARCHIVE = $(NEWLIB_PURECAP)/exec-allocator/libc-exec.a

$(addprefix $(NEWLIB_PURECAP)/,build/libc.a build/libm.a sysroot/usr/include/math.h sysroot/usr/include/machine/setjmp.h sysroot/usr/include/sys/config.h sysroot/usr/include/malloc.h sysroot/usr/include/sys/lock.h) &:
	$(MAKE) probe-newlib-purecap
	test -f "$@"

.PHONY: probe-newlib-purecap test-newlib-runtime
probe-newlib-purecap:
	python3 tools/probe_newlib_runtime.py --patched --sdk "$(CHERI)/.." $(if $(NEWLIB_ARCHIVE),--archive "$(NEWLIB_ARCHIVE)")

include apps/speak/speak.mk

# Prepare the experimental sysroot with probe-newlib-purecap before this build.
build/tests/newlib-memory-cases.o: tools/test_exec_memory_kernel.c tools/exec_memory_cases.h $(EXEC_PARK_H) $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -Itools -DNEWLIB_ABI_SELF_TEST -c $< -o $@
build/tests/newlib-runtime.o: tools/test_newlib_runtime_kernel.c $(NEWLIB_PURECAP)/sysroot/usr/include/machine/setjmp.h
	mkdir -p $(@D)
	$(CC) $(filter-out -I .,$(CFLAGS)) -I$(NEWLIB_PURECAP)/sysroot/usr/include -I. -fno-builtin -c $< -o $@
build/tests/newlib-jump-probe.o: tools/newlib_jump_register_probe.S
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
build/tests/newlib-setjmp.o: libc/riscv/setjmp.S
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
NEWLIB_TEST_OBJECTS = build/tests/newlib-wait-word-test.o build/tests/newlib-application-kernel.o build/tests/newlib-locks-test.o build/tests/newlib-context-test.o build/tests/newlib-alloc-test.o build/tests/newlib-memcpy.o build/tests/newlib-memmove.o build/tests/newlib-memory-cases.o build/tests/newlib-runtime.o build/tests/newlib-jump-probe.o build/tests/newlib-setjmp.o
kernel-newlib-test.elf: kernel.elf build/tests/exec-memory-test.o build/tests/trap-memory-test.o $(NEWLIB_TEST_OBJECTS) $(NEWLIB_EXEC_ARCHIVE)
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o trap.o,$(KERNEL_OBJECTS)) build/tests/exec-memory-test.o build/tests/trap-memory-test.o $(NEWLIB_TEST_OBJECTS) $(NEWLIB_EXEC_ARCHIVE) -Wl,--gc-sections -o $@
test-newlib-runtime: kernel-newlib-test.elf workbench.bin build/tests/newlib-application.bin
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu $(QEMU_SYSTEM) --disk $(DISK_IMAGE) --accel tcg,thread=single --fresh-disk --require-marker 'newlib capability jumps, mixed varargs and object copies passed' --require-marker 'newlib Exec allocator ownership, alignment, failures and reentrancy passed' --require-marker 'newlib task-local malloc, errno, strtok and task-exit cleanup passed' --require-marker 'newlib retargetable locks, recursive ownership and cross-task exclusion passed' --require-marker 'newlib capability-preserving qsort and qsort_r passed' --program build/tests/newlib-application.bin --require-marker 'newlib loaded application stdio, DOS descriptors and clocks passed' --require-marker 'newlib loaded startup, constructors, exit callbacks and stream cleanup passed'

NEWLIB_MACHINE = $(NEWLIB_PURECAP)/sources/newlib-4.6.0.20260123/newlib/libc/machine/riscv
build/tests/newlib-memcpy.o: $(NEWLIB_MACHINE)/memcpy.c libc/string.c
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(NEWLIB_PURECAP)/sysroot/usr/include -fno-builtin -Dmemcpy=NewlibMemcpy -c $< -o $@
build/tests/newlib-memmove.o: $(NEWLIB_MACHINE)/memmove.c libc/string.c
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(NEWLIB_PURECAP)/sysroot/usr/include -fno-builtin -Dmemcpy=NewlibMemcpy -Dmemmove=NewlibMemmove -c $< -o $@

# Browser aliases share the tested runtime implementation.
build/browser/freetype/jump.o: libc/riscv/setjmp.S

.PHONY: newlib-exec-allocator test-newlib-allocator-host
NEWLIB_ADAPTER_SOURCES = $(wildcard libc/newlib/exec_*.c libc/newlib/exec_*.h) devices/platform.rtc/rtc.h devices/virtio.entropy/entropy.h libraries/dos_library.h filesystem/spice_fs.h
$(NEWLIB_EXEC_ARCHIVE): $(NEWLIB_ADAPTER_SOURCES) libc/newlib/exec_locks.c libc/newlib/exec_locks.h libc/newlib/exec_locks_backend.c tools/build_newlib_exec_allocator.py tools/probe_newlib_runtime.py libc/newlib/exec_alloc.c libc/newlib/exec_alloc_backend.c libc/newlib/exec_alloc.h libc/newlib/exec_context.c libc/newlib/exec_context.h exec/register_snapshot.h $(EXEC_H) proto/exec.h $(NEWLIB_PURECAP)/build/libc.a
	python3 tools/build_newlib_exec_allocator.py --sdk "$(CHERI)/.." --candidate $(NEWLIB_PURECAP)
newlib-exec-allocator: $(NEWLIB_EXEC_ARCHIVE)
test-newlib-allocator-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -fno-builtin -pthread -fsanitize=address,undefined -g -O1 -DSPICEOS_NEWLIB_ALLOC_HOST_TEST tools/test_newlib_exec_alloc_host.c libc/newlib/exec_alloc.c -o build/tests/test-newlib-exec-alloc
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-newlib-exec-alloc

build/tests/newlib-alloc-test.o: tools/test_newlib_alloc_kernel.c $(NEWLIB_PURECAP)/sysroot/usr/include/malloc.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -I$(NEWLIB_PURECAP)/sysroot/usr/include -fno-builtin -c $< -o $@

build/tests/newlib-context-test.o: tools/test_newlib_context_kernel.c libc/newlib/exec_context.h $(EXEC_H) $(NEWLIB_PURECAP)/sysroot/usr/include/sys/config.h
	mkdir -p $(@D)
	$(CC) $(filter-out -I .,$(CFLAGS)) -I$(NEWLIB_PURECAP)/sysroot/usr/include -I. -fno-builtin -c $< -o $@

.PHONY: test-newlib-locks-host
test-newlib-locks-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -g -O1 -DSPICEOS_NEWLIB_LOCK_HOST_TEST tools/test_newlib_locks_host.c libc/newlib/exec_locks.c -o build/tests/test-newlib-locks
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-newlib-locks

build/tests/newlib-locks-test.o: tools/test_newlib_locks_kernel.c $(NEWLIB_PURECAP)/sysroot/usr/include/sys/lock.h
	mkdir -p $(@D)
	$(CC) $(filter-out -I .,$(CFLAGS)) -I$(NEWLIB_PURECAP)/sysroot/usr/include -I. -fno-builtin -c $< -o $@

# An isolated loaded-image acceptance application; production apps keep their runtime.
NEWLIB_APP_FLAGS = $(filter-out -I . -fno-pic,$(CFLAGS)) -I$(NEWLIB_PURECAP)/sysroot/usr/include -I. -fPIC -fno-builtin -ffunction-sections -fdata-sections
build/tests/newlib-application-kernel.o: tools/test_newlib_application_kernel.c
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
build/tests/newlib-application.o: tools/test_newlib_application.c libc/newlib/exec_startup.h $(NEWLIB_EXEC_ARCHIVE)
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -c $< -o $@
build/tests/newlib-application-header.o: apps/common/program_header.S
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -c $< -o $@
build/tests/newlib-application.elf: build/tests/newlib-application.o build/tests/newlib-application-header.o $(NEWLIB_EXEC_ARCHIVE) apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(filter %.o %.a,$^) -o $@
build/tests/newlib-application.bin: build/tests/newlib-application.elf
	$(OBJCOPY) -O binary $< $@

# First isolated browser-dependency build against the experimental newlib runtime.
NEWLIB_BROTLI = $(NEWLIB_PURECAP)/brotli
NEWLIB_BROTLI_SOURCES = $(wildcard third_party/brotli/c/common/*.c third_party/brotli/c/common/*.h third_party/brotli/c/dec/*.c third_party/brotli/c/dec/*.h third_party/brotli/c/include/brotli/*.h)
.PHONY: newlib-brotli test-newlib-brotli
$(NEWLIB_BROTLI)/report.json: tools/build_newlib_brotli.py tools/probe_newlib_runtime.py apps/browser/sources.lock.json $(NEWLIB_BROTLI_SOURCES) $(NEWLIB_EXEC_ARCHIVE) | third_party/brotli
	python3 tools/build_newlib_brotli.py --sdk "$(CHERI)/.." --candidate $(NEWLIB_PURECAP)
newlib-brotli: $(NEWLIB_BROTLI)/report.json

build/tests/newlib-brotli-cases.o: tools/test_newlib_brotli.c tools/newlib_brotli_fixture.h $(NEWLIB_BROTLI)/report.json
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -c $< -o $@
build/tests/newlib-brotli-application.o: tools/test_newlib_application.c libc/newlib/exec_startup.h $(NEWLIB_BROTLI)/report.json
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -DSPICEOS_NEWLIB_BROTLI_TEST -c $< -o $@
build/tests/newlib-brotli-application.elf: build/tests/newlib-brotli-application.o build/tests/newlib-brotli-cases.o build/tests/newlib-application-header.o $(NEWLIB_BROTLI)/report.json apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(filter %.o,$^) $(NEWLIB_BROTLI)/libbrotlidec.a $(NEWLIB_BROTLI)/libbrotlicommon.a $(NEWLIB_EXEC_ARCHIVE) -o $@
build/tests/newlib-brotli-application.bin: build/tests/newlib-brotli-application.elf
	$(OBJCOPY) -O binary $< $@
test-newlib-brotli: kernel-newlib-test.elf workbench.bin build/tests/newlib-brotli-application.bin
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu $(QEMU_SYSTEM) --accel tcg,thread=single --fresh-disk --program build/tests/newlib-brotli-application.bin --require-marker 'newlib Brotli streaming, truncation and allocation-failure cleanup passed' --require-marker 'newlib loaded startup, constructors, exit callbacks and stream cleanup passed' --require-marker 'newlib task-local malloc, errno, strtok and task-exit cleanup passed' --require-marker 'newlib retargetable locks, recursive ownership and cross-task exclusion passed' --require-marker 'newlib capability-preserving qsort and qsort_r passed' $(if $(NEWLIB_BROTLI_TEST_OUTPUT),--output "$(NEWLIB_BROTLI_TEST_OUTPUT)")

# C++ foundation uses only the matching LLVM libc++ source headers and newlib.
NEWLIB_CXX = $(NEWLIB_PURECAP)/cxx
.PHONY: newlib-cxx test-newlib-cxx
$(NEWLIB_CXX)/report.json: tools/build_newlib_cxx.py tools/test_newlib_cxx.cpp libc/newlib/exec_cxx.cpp $(NEWLIB_EXEC_ARCHIVE)
	python3 tools/build_newlib_cxx.py --sdk "$(CHERI)/.." --candidate $(NEWLIB_PURECAP)
newlib-cxx: $(NEWLIB_CXX)/report.json

build/tests/newlib-cxx-application.o: tools/test_newlib_application.c libc/newlib/exec_startup.h $(NEWLIB_CXX)/report.json
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -DSPICEOS_NEWLIB_CXX_TEST -c $< -o $@
build/tests/newlib-cxx-application.elf: build/tests/newlib-cxx-application.o build/tests/newlib-application-header.o $(NEWLIB_CXX)/report.json apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(filter %.o,$^) $(NEWLIB_CXX)/acceptance.o $(NEWLIB_CXX)/libcxx-exec.a $(NEWLIB_EXEC_ARCHIVE) -o $@
build/tests/newlib-cxx-application.bin: build/tests/newlib-cxx-application.elf
	$(OBJCOPY) -O binary $< $@
test-newlib-cxx: kernel-newlib-test.elf workbench.bin build/tests/newlib-cxx-application.bin
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu $(QEMU_SYSTEM) --accel tcg,thread=single --fresh-disk --program build/tests/newlib-cxx-application.bin --require-marker 'newlib C++ containers, capability copies and aligned allocation passed' --require-marker 'newlib C++ global and local static destructors passed' --require-marker 'newlib loaded startup, constructors, exit callbacks and stream cleanup passed' --require-marker 'newlib task-local malloc, errno, strtok and task-exit cleanup passed' --require-marker 'newlib retargetable locks, recursive ownership and cross-task exclusion passed' --require-marker 'newlib capability-preserving qsort and qsort_r passed'

WEBKIT_SOURCE ?= WebKit
WEBKIT_CMAKE_OUTPUT ?= $(NEWLIB_PURECAP)/webkit-cmake
WEBKIT_PAL_OUTPUT ?= $(NEWLIB_PURECAP)/webkit-pal
WEBKIT_WEBCORE_OUTPUT ?= $(NEWLIB_PURECAP)/webkit-webcore
WEBKIT_JOBS ?= 2

.PHONY: probe-webkit-runtime
probe-webkit-runtime: $(NEWLIB_CXX)/report.json | $(WEBKIT_SOURCE)
	python3 tools/probe_webkit_runtime.py --candidate $(NEWLIB_PURECAP) --webkit "$(WEBKIT_SOURCE)"

NEWLIB_WTF = $(NEWLIB_PURECAP)/webkit-runtime
.PHONY: webkit-runtime test-webkit-runtime
$(NEWLIB_WTF)/report.json: tools/build_webkit_runtime.py apps/browser/webkit/port/SpiceOSBmalloc.cpp apps/browser/webkit/port/SpiceOSAtomicRef.h apps/browser/webkit/port/SpiceOSMetaAllocatorCapabilities.h apps/browser/webkit/port/SpiceOSStackBounds.h apps/browser/webkit/port/SpiceOSStackSnapshot.h apps/browser/webkit/port/SpiceOSRootCandidates.h apps/browser/webkit/port/SpiceOSHeapBlockLookup.h apps/browser/webkit/port/SpiceOSThreadingPrimitivesInlines.h apps/browser/webkit/port/SpiceOSWeakRefState.h apps/browser/webkit/port/SpiceOSThreadSafeWeakRefCounted.h tools/test_webkit_memory.cpp tools/test_webkit_values.cpp tools/test_webkit_jsvalue.cpp tools/test_webkit_registers.cpp tools/test_webkit_frames.cpp apps/browser/webkit/port/PurecapBytecodeOperand.h apps/browser/webkit/port/PurecapCLoopSlice.h apps/browser/webkit/port/PurecapFrameStack.h apps/browser/webkit/port/PurecapStackVisitor.h apps/browser/webkit/port/PurecapRegister.h apps/browser/webkit/port/PurecapCallFrameStorage.h apps/browser/webkit/port/PurecapJSValue.h apps/browser/webkit/port/PurecapEncodedJSValue.h apps/browser/webkit/port/PurecapValueProfileBucket.h apps/browser/webkit/port/HeapBlockSize.h apps/browser/webkit/port/RopeStringFibers.h $(wildcard apps/browser/webkit/patches/*.patch) $(NEWLIB_CXX)/report.json | $(WEBKIT_SOURCE)
	python3 tools/build_webkit_runtime.py --candidate $(NEWLIB_PURECAP) --webkit "$(WEBKIT_SOURCE)"
webkit-runtime: $(NEWLIB_WTF)/report.json
build/tests/webkit-runtime-application.o: tools/test_newlib_application.c libc/newlib/exec_startup.h $(NEWLIB_WTF)/report.json
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -DSPICEOS_NEWLIB_CXX_TEST -DSPICEOS_NEWLIB_WTF_TEST -DSPICEOS_NEWLIB_THREADS_TEST -c $< -o $@
build/tests/webkit-runtime-application.elf: build/tests/webkit-runtime-application.o build/tests/newlib-thread-keys-cases.o build/tests/newlib-thread-sync-cases.o build/tests/newlib-threads-cases.o build/tests/newlib-application-header.o $(NEWLIB_WTF)/report.json $(NEWLIB_PURECAP)/build/libm.a apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(filter %.o,$^) $(NEWLIB_WTF)/acceptance.o $(NEWLIB_WTF)/os-allocator.o $(NEWLIB_WTF)/page-block.o $(NEWLIB_WTF)/value-acceptance.o $(NEWLIB_WTF)/primitive-acceptance.o $(NEWLIB_WTF)/register-acceptance.o $(NEWLIB_WTF)/frame-acceptance.o $(NEWLIB_CXX)/acceptance.o $(NEWLIB_CXX)/libcxx-exec.a $(NEWLIB_PURECAP)/build/libm.a $(NEWLIB_EXEC_ARCHIVE) -o $@
build/tests/webkit-runtime-application.bin: build/tests/webkit-runtime-application.elf
	$(OBJCOPY) -O binary $< $@
WEBKIT_APPLICATION_CHECKS = --require-marker 'newlib WTF CompactVariant preserves capability storage and ownership' \
	--require-marker 'newlib JSC bytecode operands resolve typed frame slots' \
	--require-marker 'newlib JSC C-loop routes throws to typed catch slots' \
	--require-marker 'newlib JSC C-loop propagates thrown values across callee frames' \
	--require-marker 'newlib JSC nested bytecode calls share budgets and preserve roots' \
	--require-marker 'newlib JSC prepared calls preserve child opcode diagnostics' \
	--require-marker 'newlib JSC computed reads validate keys and preserve capabilities' \
	--require-marker 'newlib JSC computed writes validate operands before dispatch' \
	--require-marker 'newlib JSC computed literal keys use direct property definitions' \
	--require-marker 'newlib JSC array literals validate local ranges and preserve element order' \
	--require-marker 'newlib JSC buffered arrays require constant cell operands' \
	--require-marker 'newlib JSC spread preserves the buffer and checks source ranges' \
	--require-marker 'newlib JSC spread calls preserve receivers and argument capabilities' \
	--require-marker 'newlib JSC object literals validate destinations before allocation' \
	--require-marker 'newlib JSC function declarations and expressions preserve lexical scope capabilities' \
	--require-marker 'newlib JSC named accessors preserve receivers and setter arguments' \
	--require-marker 'newlib JSC computed accessors preserve keys and route setter arguments' \
	--require-marker 'newlib JSC membership and deletion validate operands and bypass accessors' \
	--require-marker 'newlib JSC property exceptions reach caller catch handlers' \
	--require-marker 'newlib JSC native calls and computed writes route pending exceptions' \
	--require-marker 'newlib JSC finally rethrows preserve the original exception payload' \
	--require-marker 'newlib JSC temporal dead zone checks distinguish Empty from undefined' \
	--require-marker 'newlib JSC linked typeof preserves cell and type string capabilities' \
	--require-marker 'newlib JSC non-callable targets and preparation exceptions reach the caller handler' \
	--require-marker 'newlib JSC cell type checks validate operands before linked dispatch' \
	--require-marker 'newlib JSC regexp literals validate constants and allocation results' \
	--require-marker 'newlib JSC linked strict equality handles cell results and branches' \
	--require-marker 'newlib JSC abstract equality dispatches cell and null comparisons' \
	--require-marker 'newlib JSC linked cell truthiness drives negation and conditional jumps' \
	--require-marker 'newlib JSC linked relational comparisons handle cell values, branches and exceptions' \
	--require-marker 'newlib JSC instanceof validates operands and catches linked exceptions' \
	--require-marker 'newlib JSC linked number conversion and addition route coercion exceptions' \
	--require-marker 'newlib JSC linked ToNumeric preserves VM-verified BigInt capabilities' \
	--require-marker 'newlib JSC linked binary arithmetic and bitwise operations validate numeric results' \
	--require-marker 'newlib JSC linked unary operations preserve locals across coercion exceptions' \
	--require-marker 'newlib JSC nested coercion shares caller frames and instruction budget' \
	--require-marker 'newlib JSC string and property key conversion preserve nested cell capabilities' \
	--require-marker 'newlib JSC C-loop host calls activate and release typed callee frames' \
	--require-marker 'newlib JSC native callees preserve capabilities without becoming GC roots' \
	--require-marker 'newlib JSC pending callee frames support commit discard and root tracing' \
	--require-marker 'newlib JSC varargs destinations preserve typed arguments' \
	--require-marker 'newlib JSC C-loop slice executes move and return bytecodes' \
	--require-marker 'newlib JSC C-loop initializes variables and executes numeric arithmetic' \
	--require-marker 'newlib JSC C-loop executes unary numeric arithmetic' \
	--require-marker 'newlib JSC C-loop executes unsigned Int32 comparisons and branches' \
	--require-marker 'newlib JSC C-loop classifies Boolean Number and Empty slots' \
	--require-marker 'newlib JSC C-loop executes nullish predicates and branches' \
	--require-marker 'newlib JSC C-loop executes primitive logical operations' \
	--require-marker 'newlib JSC C-loop executes bounded branches and validates targets' \
	--require-marker 'newlib JSC switch tables validate branch boundaries and share the instruction budget' \
	--require-marker 'newlib JSC C-loop stores numeric comparison results' \
	--require-marker 'newlib JSC C-loop executes numeric comparison branches and loop hints' \
	--require-marker 'newlib JSC C-loop resolves out-of-line branch targets' \
	--require-marker 'newlib JSC C-loop safepoints expose live capability roots' \
	--require-marker 'newlib JSC owned frames, managed walking and value-cell enumeration passed' \
	--require-marker 'newlib JSC register slots and typed frame metadata passed' \
	--require-marker 'newlib JSC code origins preserve inline frame capabilities' \
	--require-marker 'newlib JSC rope snapshots publish flat string capabilities' \
	--require-marker 'newlib JSC rope string secondary fibers preserve capabilities' \
	--require-marker 'newlib JSC value profile buckets publish complete capability records' \
	--require-marker 'newlib WTF compact pointer tuples preserve capabilities without packing' \
	--require-marker 'newlib JSC StrongBlock free-list links preserve capabilities' \
	--require-marker 'newlib JSC typed and value handle slots preserve capability and primitive representations' \
	--require-marker 'newlib JSValue primitive consumers, numeric boundaries and capability ABI passed' \
	--require-marker 'newlib JSC tagged value states, capability slots and tracing extraction passed' \
	--require-marker 'newlib current task CPU clock advances while scheduled and excludes sleep' \
	--require-marker 'newlib JSC stack snapshot preserves capability slots' \
	--require-marker 'newlib JSC native root candidates preserve capability metadata' \
	--require-marker 'newlib JSC heap lookup preserves registered block authority' \
	--require-marker 'newlib WTF page reservations and decommit passed' \
	--require-marker 'newlib WTF purecap classification and capability-preserving small copies passed' \
	--require-marker 'newlib C++ containers, capability copies and aligned allocation passed' \
	--require-marker 'newlib C++ global and local static destructors passed' \
	--require-marker 'newlib AddTask thread wrappers, join retirement, cleanup and capability results passed' \
	--require-marker 'newlib Exec pthread mutex ownership, contention and condition signal/broadcast passed' \
	--require-marker 'newlib Exec pthread keys, destructor iterations and once publication/retry passed'
WEBKIT_SYSTEM_CHECKS = --require-marker 'Exec cooperative park and resume preserve a stable snapshot' \
	--require-marker 'Exec task exit delivered through its ordinary message port' \
	--require-marker 'Exec retirement reclaims unread message credentials' \
	--require-marker 'Exec ordinary messages bypass the sender credential table' \
	--require-marker 'Exec saved-task root registers preserve capabilities' \
	--require-marker 'newlib loaded startup, constructors, exit callbacks and stream cleanup passed' \
	--require-marker 'newlib task-local malloc, errno, strtok and task-exit cleanup passed' \
	--require-marker 'newlib retargetable locks, recursive ownership and cross-task exclusion passed' \
	--require-marker 'newlib scheduler wait-word sleeping, bounded wake and race handoffs passed' \
	--require-marker 'newlib contended libc lock sleeps and resumes passed'
.PHONY: test-webkit-application
test-webkit-runtime test-webkit-application: kernel-newlib-test.elf workbench.bin build/tests/webkit-runtime-application.bin
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu $(QEMU_SYSTEM) --accel tcg,thread=single --timeout 300 --fresh-disk --program build/tests/webkit-runtime-application.bin $(WEBKIT_APPLICATION_CHECKS) $(if $(filter test-webkit-application,$@),--loaded-program-only --check-both-loads,$(WEBKIT_SYSTEM_CHECKS)) $(if $(WEBKIT_RUNTIME_TEST_OUTPUT),--output "$(WEBKIT_RUNTIME_TEST_OUTPUT)")

.PHONY: probe-webkit-purecap
probe-webkit-purecap: $(NEWLIB_WTF)/report.json
	python3 tools/probe_webkit_runtime.py --candidate $(NEWLIB_PURECAP) --patched

.PHONY: configure-webkit-spiceos
configure-webkit-spiceos: $(NEWLIB_WTF)/report.json
	python3 tools/configure_webkit_spiceos.py --candidate $(NEWLIB_PURECAP) --webkit "$(WEBKIT_SOURCE)" --output "$(WEBKIT_CMAKE_OUTPUT)" --jobs "$(WEBKIT_JOBS)"

.PHONY: build-javascriptcore-spiceos
build-javascriptcore-spiceos: $(NEWLIB_WTF)/report.json
	python3 tools/configure_webkit_spiceos.py --candidate $(NEWLIB_PURECAP) --webkit "$(WEBKIT_SOURCE)" --output "$(WEBKIT_CMAKE_OUTPUT)" --jobs "$(WEBKIT_JOBS)" --build-jsc

.PHONY: build-webcore-pal-spiceos
build-webcore-pal-spiceos: $(NEWLIB_WTF)/report.json
	python3 tools/configure_webkit_spiceos.py --candidate $(NEWLIB_PURECAP) --webkit "$(WEBKIT_SOURCE)" --output "$(WEBKIT_PAL_OUTPUT)" --jobs "$(WEBKIT_JOBS)" --build-pal

.PHONY: configure-webcore-spiceos
configure-webcore-spiceos: $(NEWLIB_WTF)/report.json
	python3 tools/configure_webkit_spiceos.py --candidate $(NEWLIB_PURECAP) --webkit "$(WEBKIT_SOURCE)" --output "$(WEBKIT_WEBCORE_OUTPUT)" --jobs "$(WEBKIT_JOBS)" --configure-webcore

.PHONY: build-webcore-spiceos
build-webcore-spiceos: $(NEWLIB_WTF)/report.json
	python3 tools/configure_webkit_spiceos.py --candidate $(NEWLIB_PURECAP) --webkit "$(WEBKIT_SOURCE)" --output "$(WEBKIT_WEBCORE_OUTPUT)" --jobs "$(WEBKIT_JOBS)" --build-webcore

.PHONY: build-webcore-freetype
build-webcore-freetype:
	python3 tools/build_webcore_freetype.py --sdk "$(CHERI)/.." --candidate "$(NEWLIB_PURECAP)" --jobs "$(WEBKIT_JOBS)"

JSC_SMOKE_OUTPUT = $(WEBKIT_CMAKE_OUTPUT)/smoke
.PHONY: build-javascriptcore-smoke test-javascriptcore-spiceos
build-javascriptcore-smoke: build-javascriptcore-spiceos build/tests/newlib-application-header.o
	python3 tools/link_javascriptcore_smoke.py --sdk "$(CHERI)" --candidate "$(NEWLIB_PURECAP)" --webkit-build "$(WEBKIT_CMAKE_OUTPUT)/build" --header build/tests/newlib-application-header.o --output "$(JSC_SMOKE_OUTPUT)"

test-javascriptcore-spiceos: kernel-newlib-test.elf workbench.bin build-javascriptcore-smoke
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu "$(QEMU_SYSTEM)" --timeout 600 --fresh-disk --loaded-program-only --program "$(JSC_SMOKE_OUTPUT)/jsc-smoke.bin" --require-marker 'JavaScriptCore completed a full collection and evaluated source again' $(if $(WEBKIT_RUNTIME_TEST_OUTPUT),--output "$(WEBKIT_RUNTIME_TEST_OUTPUT)")
BROWSER_OUTPUT = $(NEWLIB_PURECAP)/webkit-webcore/browser
.PHONY: build-browser-spiceos test-browser-spiceos
build-browser-spiceos:
	ninja -C "$(NEWLIB_PURECAP)/webkit-webcore/build" WebCoreJSBindings WebCoreDOMAndRendering WebCoreInspector JavaScriptCoreJIT JavaScriptCore WTF PAL bmalloc WebCore
	python3 tools/link_spiceos_browser.py --sdk "$(CHERI)" --candidate "$(NEWLIB_PURECAP)" --webkit-build "$(NEWLIB_PURECAP)/webkit-webcore/build" --header build/tests/newlib-application-header.o --output "$(BROWSER_OUTPUT)"
test-browser-spiceos: kernel-newlib-test.elf workbench.bin build-browser-spiceos
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu "$(QEMU_SYSTEM)" --timeout 900 --fresh-disk --loaded-program-only --program "$(NEWLIB_PURECAP)/webkit-webcore/browser/browser.bin" --require-marker 'browser self test passed' $(if $(WEBKIT_RUNTIME_TEST_OUTPUT),--output "$(WEBKIT_RUNTIME_TEST_OUTPUT)")

ICU_SOURCE_ARCHIVE ?= build/runtime/icu-source/icu4c-78.3-sources.tgz
.PHONY: newlib-icu-data
newlib-icu-data: $(NEWLIB_EXEC_ARCHIVE)
	python3 tools/build_newlib_icu_data.py --sdk "$(CHERI)/.." --candidate $(NEWLIB_PURECAP) --archive "$(ICU_SOURCE_ARCHIVE)"

.PHONY: probe-newlib-icu
probe-newlib-icu: $(NEWLIB_CXX)/report.json
	python3 tools/build_newlib_icu_data.py --sdk "$(CHERI)/.." --candidate $(NEWLIB_PURECAP) --archive "$(ICU_SOURCE_ARCHIVE)" --probe-sources

.PHONY: newlib-icu
newlib-icu: $(NEWLIB_CXX)/report.json newlib-icu-data
	python3 tools/build_newlib_icu.py --sdk "$(CHERI)/.." --candidate $(NEWLIB_PURECAP) --archive "$(ICU_SOURCE_ARCHIVE)"

# Sleeping synchronization acceptance shares the two-hart runtime workers.
build/tests/newlib-wait-word-test.o: tools/test_exec_wait_word_kernel.c $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: test-newlib-sleeping-locks
test-newlib-sleeping-locks: kernel-newlib-test.elf workbench.bin build/tests/newlib-application.bin
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu $(QEMU_SYSTEM) --accel tcg,thread=single --timeout 300 --fresh-disk --program build/tests/newlib-application.bin --require-marker 'newlib scheduler wait-word sleeping, bounded wake and race handoffs passed' --require-marker 'newlib contended libc lock sleeps and resumes passed' --require-marker 'newlib retargetable locks, recursive ownership and cross-task exclusion passed' --require-marker 'newlib task-local malloc, errno, strtok and task-exit cleanup passed' --require-marker 'newlib loaded startup, constructors, exit callbacks and stream cleanup passed' $(if $(NEWLIB_SLEEP_TEST_OUTPUT),--output "$(NEWLIB_SLEEP_TEST_OUTPUT)")

build/tests/newlib-threads-cases.o: tools/test_newlib_threads.c $(NEWLIB_EXEC_ARCHIVE)
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -c $< -o $@

build/tests/newlib-thread-sync-cases.o: tools/test_newlib_thread_sync.c $(NEWLIB_EXEC_ARCHIVE)
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -c $< -o $@

build/tests/newlib-thread-keys-cases.o: tools/test_newlib_thread_keys.c $(NEWLIB_EXEC_ARCHIVE)
	mkdir -p $(@D)
	$(CC) $(NEWLIB_APP_FLAGS) -c $< -o $@

# Isolated scheduler test: no device, desktop or service tasks can wake sleepers.
build/tests/exec-deadline-test.o: exec.c $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_DEADLINE_SELF_TEST -c $< -o $@
build/tests/exec-deadline-cases.o: tools/test_exec_deadline_kernel.c $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
kernel-deadline-test.elf: kernel.elf build/tests/exec-deadline-test.o build/tests/exec-deadline-cases.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o,$(KERNEL_OBJECTS)) $(filter %.o,$^) -o $@
.PHONY: test-exec-deadlines
test-exec-deadlines: kernel-deadline-test.elf
	python3 tools/test_exec_deadline_qemu.py --kernel $< --qemu $(QEMU_SYSTEM) $(if $(EXEC_DEADLINE_TEST_OUTPUT),--output "$(EXEC_DEADLINE_TEST_OUTPUT)")

.PHONY: test-mp3player-host test-mp3player
test-mp3player-host:
	python3 tools/test_mp3player.py
test-mp3player: kernel.elf workbench.bin modplayer.bin mp3player.bin
	python3 tools/test_lvgl_qemu.py --mp3player --accel tcg,thread=single --qemu $(QEMU_SYSTEM)

.PHONY: test-input-event-queue
test-input-event-queue:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -iquote . -fsanitize=address,undefined -g -O1 tools/test_input_event_queue.c -o build/tests/test-input-event-queue
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-input-event-queue

.PHONY: test-audio-drag
test-audio-drag: kernel.elf workbench.bin modplayer.bin mp3player.bin
	python3 tools/test_lvgl_qemu.py --audio-drag --display-size 1280x800 --accel tcg,thread=single --qemu $(QEMU_SYSTEM)

.PHONY: test-videoplayer-host test-videoplayer
test-videoplayer-host:
	python3 tools/test_videoplayer.py
test-videoplayer: kernel.elf workbench.bin videoplayer.bin
	python3 tools/test_lvgl_qemu.py --videoplayer --accel tcg,thread=single --qemu $(QEMU_SYSTEM)

.PHONY: test-spicefs-capacity
test-spicefs-capacity:
	python3 tools/test_spicefs_capacity.py

.PHONY: test-video-interaction test-gui-damage
test-video-interaction: kernel.elf workbench.bin videoplayer.bin
	python3 tools/test_lvgl_qemu.py --video-drag --display-size 1280x800 --accel tcg,thread=single --qemu $(QEMU_SYSTEM)
test-gui-damage:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -iquote . -fsanitize=address,undefined -g -O1 tools/test_dirty_rects.c -o build/tests/test-dirty-rects
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-dirty-rects

.PHONY: qemu-low-latency
qemu-low-latency:
	python3 tools/build_low_latency_qemu.py

# A high-priority DOS caller must sleep so a lower-priority owner can resume.
build/tests/dos-lock-entry.o: exec.c $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_DOS_LOCK_SELF_TEST -c $< -o $@
build/tests/dos-lock-library.o: libraries/dos_library.c libraries/dos_library.h exec/wait_word.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_DOS_LOCK_SELF_TEST -c $< -o $@
build/tests/dos-lock-cases.o: tools/test_dos_lock_kernel.c $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
kernel-dos-lock-test.elf: kernel.elf build/tests/dos-lock-entry.o build/tests/dos-lock-library.o build/tests/dos-lock-cases.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o build/libraries/dos_library.o,$(KERNEL_OBJECTS)) $(filter %.o,$^) -o $@
.PHONY: test-dos-lock
test-dos-lock: kernel-dos-lock-test.elf
	python3 tools/test_dos_lock_qemu.py --kernel $< --qemu $(QEMU_SYSTEM) $(if $(DOS_LOCK_TEST_OUTPUT),--output "$(DOS_LOCK_TEST_OUTPUT)")

build/tests/fs-scale-entry.o: exec.c $(EXEC_H) filesystem/spice_fs.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_FS_SCALE_SELF_TEST -c $< -o $@
build/tests/fs-scale-cases.o: tools/test_filesystem_scale_kernel.c libraries/dos_library.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
kernel-fs-scale-test.elf: kernel.elf build/tests/fs-scale-entry.o build/tests/fs-scale-cases.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o,$(KERNEL_OBJECTS)) $(filter %.o,$^) -o $@
.PHONY: test-file-associations-host test-filesystem-scale
test-file-associations-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -g -O1 -iquote . -Iworkbench/include -DWB_ASSOC_HOST_TEST -fsanitize=address,undefined tools/test_file_associations.c workbench/src/file_associations.c -o build/tests/test-file-associations
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-file-associations
test-filesystem-scale: kernel-fs-scale-test.elf workbench.bin
	python3 tools/test_filesystem_scale_qemu.py --qemu $(QEMU_SYSTEM)


build/libraries/location_library.o: libraries/location_library.c libraries/location_library.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
$(EXEC_BUILD)/InitExecLibrary.o: libraries/location_library.h

$(WORKBENCH_BUILD)/lvgl_desktop.o: workbench/src/desktop_settings.inc workbench/include/native_icon.h workbench/include/native_icon_assets.h libraries/location_library.h networking/settings.h


build/tests/desktop-settings-entry.o: exec.c $(EXEC_H)
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DEXEC_DESKTOP_SETTINGS_SELF_TEST -c $< -o $@
build/tests/desktop-settings-cases.o: tools/test_desktop_settings_kernel.c libraries/location_library.h networking/service.h devices/platform.audio/audio.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
kernel-desktop-settings-test.elf: kernel.elf build/tests/desktop-settings-entry.o build/tests/desktop-settings-cases.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o,$(KERNEL_OBJECTS)) $(filter %.o,$^) -o $@

exec.o build/tests/desktop-settings-entry.o: workbench/identity.h
$(NET_BUILD)/main.o: networking/settings.h workbench/identity.h
.PHONY: test-voice-preferences-host
test-voice-preferences-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -iquote . tools/test_voice_preferences_host.c -o build/tests/test-voice-preferences
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-voice-preferences
.PHONY: test-gesture-preferences-host
test-gesture-preferences-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -iquote . tools/test_gesture_preferences_host.c -o build/tests/test-gesture-preferences
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-gesture-preferences
.PHONY: test-legacy-compat-host
test-legacy-compat-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -iquote . tools/test_legacy_compat_host.c legacy/legacy_isa.c -o build/tests/test-legacy-compat
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-legacy-compat
.PHONY: test-legacy-dispatch-host
test-legacy-dispatch-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -iquote . tools/test_legacy_dispatch_host.c legacy/dispatch.c -o build/tests/test-legacy-dispatch
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-legacy-dispatch
.PHONY: test-legacy-compat
test-legacy-compat: test-legacy-compat-host test-legacy-dispatch-host
.PHONY: test-legacy-e2e-host
test-legacy-e2e-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -iquote . tools/test_legacy_e2e_host.c legacy/legacy_isa.c legacy/dispatch.c legacy/linux_syscall.c -o build/tests/test-legacy-e2e
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-legacy-e2e
.PHONY: test-legacy-e2e
test-legacy-e2e: test-legacy-e2e-host
.PHONY: test-linux-syscall-host
test-linux-syscall-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -iquote . tools/test_linux_syscall_host.c legacy/dispatch.c legacy/linux_syscall.c -o build/tests/test-linux-syscall
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-linux-syscall
.PHONY: test-legacy-compat
test-legacy-compat: test-legacy-compat-host test-legacy-dispatch-host test-linux-syscall-host

# Linux-personality sample: compile a raw RV32 Linux-syscall program to ELF32,
# then run it through the real ELF32 loader + RV32IM interpreter + Linux
# syscall dispatcher on the build host (no QEMU needed).
RV32_CC ?= $(CC)
RV32_LD ?= $(LD)
.PHONY: test-linux-sample
test-linux-sample: build/tests/linux-sample.elf build/tests/run-legacy-sample
	build/tests/run-legacy-sample build/tests/linux-sample.elf > build/tests/linux-sample.out
	cat build/tests/linux-sample.out
	grep -q 'linux-sample: abcdefgh' build/tests/linux-sample.out
	grep -q 'sysname=Linux' build/tests/linux-sample.out
	grep -q 'getpid ok' build/tests/linux-sample.out
	grep -q 'hello from a file read through the Linux personality' build/tests/linux-sample.out
	grep -q 'sample exited with status 42' build/tests/linux-sample.out
	@echo 'PASS: Linux-personality sample ran via ELF32 loader + RV32IM interpreter + Linux syscalls'

build/tests/linux-sample.o: tools/legacy_samples/linux_stack_sample.c tools/legacy_samples/linux_syscalls.h
	mkdir -p build/tests
	$(RV32_CC) --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 -ffreestanding -nostdlib -O2 -c $< -o $@

build/tests/linux-sample.elf: build/tests/linux-sample.o tools/legacy_samples/linux_sample.ld
	$(RV32_LD) -m elf32lriscv -T tools/legacy_samples/linux_sample.ld $< -o $@

build/tests/run-legacy-sample: tools/run_legacy_sample_host.c legacy/legacy_isa.c legacy/dispatch.c legacy/linux_syscall.c legacy/stack.h
	mkdir -p $(@D)
	$(HOST_CC) -std=c11 -Wall -Wextra -Werror -g -O1 -iquote . tools/run_legacy_sample_host.c legacy/legacy_isa.c legacy/dispatch.c legacy/linux_syscall.c -o $@

# A "chat app" Linux-personality sample: a real application shaped like a
# Slack-like CLI, using brk() heap, file reads and a transcript log.
.PHONY: test-linux-chat
test-linux-chat: build/tests/linux-chat.elf build/tests/run-legacy-sample
	rm -rf build/tests/linux-chat-scratch
	mkdir -p build/tests/linux-chat-scratch
	build/tests/run-legacy-sample build/tests/linux-chat.elf build/tests/linux-chat-scratch > build/tests/linux-chat.out
	cat build/tests/linux-chat.out
	grep -q 'chat: ada connected as pid 1' build/tests/linux-chat.out
	grep -q 'alice: Hi there! This runs inside a SpiceOS compartment.' build/tests/linux-chat.out
	grep -q 'sample exited with status 3' build/tests/linux-chat.out
	grep -q '\[1\] ada: Hello, this is a Linux-personality chat app.' build/tests/linux-chat-scratch/chat-outbox.log
	grep -q '\[2\] alice: Hi there! This runs inside a SpiceOS compartment.' build/tests/linux-chat-scratch/chat-outbox.log
	@echo 'PASS: Linux-personality chat app allocated via brk, read config, wrote transcript'

build/tests/linux-chat.o: tools/legacy_samples/linux_chat_sample.c tools/legacy_samples/linux_syscalls.h
	mkdir -p build/tests
	$(RV32_CC) --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 -ffreestanding -nostdlib -O2 -c $< -o $@

build/tests/linux-chat.elf: build/tests/linux-chat.o tools/legacy_samples/linux_sample.ld
	$(RV32_LD) -m elf32lriscv -T tools/legacy_samples/linux_sample.ld $< -o $@

# Linux mmap/munmap/mprotect sample: proves a mapping is a bounded capability
# and its protection is enforced without a page table (SASOS). The sample is
# expected to fault on a store to a PROT_READ mapping, so the runner exits 1.
.PHONY: test-linux-mmap
test-linux-mmap: build/tests/linux-mmap.elf build/tests/run-legacy-sample
	@build/tests/run-legacy-sample build/tests/linux-mmap.elf > build/tests/linux-mmap.out 2>&1; status=$$?; cat build/tests/linux-mmap.out; \
	test $$status -eq 1; \
	grep -q 'mmap: wrote and read back 4096 bytes' build/tests/linux-mmap.out; \
	grep -q 'mprotect: region is now read-only' build/tests/linux-mmap.out; \
	grep -q 'guest memory fault' build/tests/linux-mmap.out; \
	! grep -q 'ERROR: write to read-only mapping was allowed' build/tests/linux-mmap.out; \
	echo 'PASS: mmap/mprotect mapping is a bounded capability; store to read-only mapping faults'

build/tests/linux-mmap.o: tools/legacy_samples/linux_mmap_sample.c tools/legacy_samples/linux_syscalls.h
	mkdir -p build/tests
	$(RV32_CC) --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 -ffreestanding -nostdlib -O2 -c $< -o $@

build/tests/linux-mmap.elf: build/tests/linux-mmap.o tools/legacy_samples/linux_sample.ld
	$(RV32_LD) -m elf32lriscv -T tools/legacy_samples/linux_sample.ld $< -o $@

# A real static musl binary (built from the vendored third_party/musl) run
# through the real ELF32 loader + RV32IM interpreter + Linux syscall dispatcher.
# This exercises musl's own startup (auxv/AT_PHDR/PT_TLS, set_tid_address, ioctl,
# writev, exit), not just our freestanding samples.
SDK_BIN ?= $(dir $(shell command -v $(CC) 2>/dev/null || echo /usr/bin/cc))
MUSL_BUILTINS ?= /home/daleto/apricote/cheri.old/llvm-project/compiler-rt/lib/builtins
.PHONY: test-linux-musl
test-linux-musl: build/tests/run-legacy-sample
	SDK_BIN="$(SDK_BIN)" BUILTINS="$(MUSL_BUILTINS)" \
		sh third_party/musl-rv32/build.sh
	build/tests/run-legacy-sample build/musl-rv32/hello.elf > build/tests/linux-musl.out
	cat build/tests/linux-musl.out
	grep -q 'hello from musl on riscv32! len=7' build/tests/linux-musl.out
	grep -q 'sample exited with status 0' build/tests/linux-musl.out
	@echo 'PASS: real static musl rv32 binary ran to completion through the Linux personality'

# A tool-shaped static musl probe: mkdir, stat, opendir/readdir (ls), rmdir and
# fopen/fgets/strstr (grep) over the compartment's Linux syscall surface.
.PHONY: test-linux-tools
test-linux-tools: build/tests/run-legacy-sample
	SDK_BIN="$(SDK_BIN)" BUILTINS="$(MUSL_BUILTINS)" \
		TOOLS_SOURCE="$(CURDIR)/tools/legacy_samples/musl_tools_sample.c" \
		sh third_party/musl-rv32/build.sh
	build/tests/run-legacy-sample build/musl-rv32/tools.elf > build/tests/linux-tools.out
	cat build/tests/linux-tools.out
	grep -q 'tools probe: failures=0' build/tests/linux-tools.out
	grep -q 'sample exited with status 0' build/tests/linux-tools.out
	@echo 'PASS: static musl mkdir/stat/ls(opendir+readdir)/rmdir/grep work'

# Process-syscall probe: fork, pipe2, execve and wait4 through the Linux
# personality. execve targets /procsample.elf inside the scratch directory, so
# the probe is copied there before running.
.PHONY: test-linux-process
test-linux-process: build/tests/run-legacy-sample
	SDK_BIN="$(SDK_BIN)" BUILTINS="$(MUSL_BUILTINS)" \
		PROCESS_SOURCE="$(CURDIR)/tools/legacy_samples/musl_process_sample.c" \
		sh third_party/musl-rv32/build.sh
	rm -rf build/tests/linux-process-scratch
	mkdir -p build/tests/linux-process-scratch
	cp build/musl-rv32/process.elf build/tests/linux-process-scratch/procsample.elf
	build/tests/run-legacy-sample build/musl-rv32/process.elf build/tests/linux-process-scratch > build/tests/linux-process.out
	cat build/tests/linux-process.out
	grep -q 'process probe: failures=0' build/tests/linux-process.out
	grep -q 'execve child exited 7' build/tests/linux-process.out
	grep -q 'sample exited with status 0' build/tests/linux-process.out
	@echo 'PASS: fork, pipe2, execve and wait4 work with private per-process arenas'

.PHONY: test-desktop-settings-host test-desktop-settings
test-desktop-settings-host:
	mkdir -p build/tests
	$(HOST_CC) -std=c11 -Wall -Wextra -Wno-misleading-indentation -g -O1 -fsanitize=address,undefined -iquote . -Iworkbench/include tools/test_desktop_settings_host.c -o build/tests/test-desktop-settings
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-desktop-settings
test-desktop-settings: kernel-desktop-settings-test.elf workbench.bin
	python3 tools/test_desktop_settings_qemu.py --qemu $(QEMU_SYSTEM) $(if $(DESKTOP_SETTINGS_TEST_OUTPUT),--output "$(DESKTOP_SETTINGS_TEST_OUTPUT)")

workbench/include/native_icon_assets.h: tools/make_native_icons.py
	python3 tools/make_native_icons.py

$(WORKBENCH_BUILD)/lvgl_backend.o: workbench/src/lvgl_input_worker.inc

build/tests/fs-move-cases.o: tools/test_filesystem_move_kernel.c libraries/dos_library.h filesystem/spice_fs.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@
kernel-fs-scale-test.elf: build/tests/fs-move-cases.o
$(WORKBENCH_BUILD)/lvgl_desktop.o: workbench/src/file_operations.inc workbench/src/icon_drag.inc workbench/include/icon_layout.h

ESPEAK_HOST_BUILD = build/espeak-host

.PHONY: host-espeak-data
host-espeak-data: $(ESPEAK_HOST_BUILD)/espeak-ng-data/phontab

$(ESPEAK_HOST_BUILD)/espeak-ng-data/phontab: | $(ESPEAK_DIR)
	cmake -S $(ESPEAK_DIR) -B $(ESPEAK_HOST_BUILD) \
		-DBUILD_SHARED_LIBS=OFF \
		-DUSE_ASYNC=OFF \
		-DUSE_MBROLA=OFF \
		-DUSE_LIBSONIC=OFF \
		-DUSE_LIBPCAUDIO=OFF \
		-DUSE_SPEECHPLAYER=OFF
	cmake --build $(ESPEAK_HOST_BUILD) --target data

.PHONY: newlib-espeak
newlib-espeak: $(NEWLIB_EXEC_ARCHIVE) host-espeak-data
	rm -rf $(ESPEAK_BUILD)
	cmake -S $(ESPEAK_DIR) -B $(ESPEAK_BUILD) \
		-DCMAKE_SYSTEM_NAME=Generic \
		-DCMAKE_C_COMPILER="$(CC)" \
		-DCMAKE_AR="$(CHERI)/llvm-ar" \
		-DCMAKE_RANLIB="$(CHERI)/llvm-ranlib" \
		-DCMAKE_C_FLAGS="$(ESPEAK_CFLAGS)" \
		-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
		-DBUILD_SHARED_LIBS=OFF \
		-DUSE_ASYNC=OFF \
		-DUSE_MBROLA=OFF \
		-DUSE_LIBSONIC=OFF \
		-DUSE_LIBPCAUDIO=OFF \
		-DUSE_KLATT=ON \
		-DUSE_SPEECHPLAYER=OFF \
		-DCOMPILE_INTONATIONS=OFF
	cmake --build $(ESPEAK_BUILD) --target espeak-ng



$(WORKBENCH_BUILD)/gesture.o: services/gesture.c services/gesture.h devices/platform.camera/camera.h
	mkdir -p $(@D)
	$(CC) $(WB_CFLAGS) -O2 -c $< -o $@

exec.o build/services/notification.o build/libraries/dos_library.o $(WORKBENCH_BUILD)/lvgl_desktop.o: services/notification.h
$(WORKBENCH_BUILD)/lvgl_desktop.o: workbench/src/consent_prompt.inc

# The dedicated test desktop auto-opens SpiceNet using the ordinary kernel.
SPICENET_BROWSER_OBJECTS = $(filter-out build/browser/view.o,$(BROWSER_OBJECTS)) $(SPICENET_DIR)/view.o
-include $(SPICENET_DIR)/view.d

$(SPICENET_DIR)/view.o: apps/browser/view.c | build/browser/libcss-native-patches.stamp
	mkdir -p $(@D)
	$(CC) $(BROWSER_INCLUDES) $(WB_CFLAGS) -DSPICEOS_WEBKIT_BROWSER -O2 -fno-builtin -c $< -o $@

$(SPICENET_DIR)/workbench.elf: $(WORKBENCH_OBJECTS) $(LVGL_OBJECTS) $(BROWSER_ENGINE_OBJECTS) $(SPICENET_BROWSER_OBJECTS) $(WAMR_LIB) workbench/user.ld
	$(CC) $(CFLAGS) -fuse-ld=lld -T workbench/user.ld -Wl,--build-id=none -Wl,--gc-sections $(WORKBENCH_OBJECTS) $(LVGL_OBJECTS) $(BROWSER_ENGINE_OBJECTS) $(SPICENET_BROWSER_OBJECTS) $(WAMR_LIB) -o $@

$(SPICENET_DIR)/workbench.bin: $(SPICENET_DIR)/workbench.elf
	$(OBJCOPY) -O binary $< $@

$(SPICENET_DIR)/kernel.elf: kernel.elf
	mkdir -p $(@D)
	cp $< $@

SPICENET_RENDERER ?= $(SPICENET_DIR)/$(if $(filter 1,$(SPICENET_PROFILE)),profile,renderer)/webcore.bin
.PHONY: build-spicenet-webkit test-spicenet-webkit run-spicenet-webkit
build-spicenet-webkit: $(SPICENET_DIR)/kernel.elf $(SPICENET_DIR)/workbench.bin $(SPICENET_RENDERER)

$(SPICENET_DIR)/renderer/webcore.bin $(SPICENET_DIR)/profile/webcore.bin: build-webcore-spiceos build/tests/newlib-application-header.o
	python3 tools/link_webcore_document_smoke.py --renderer $(if $(filter $(SPICENET_DIR)/profile/webcore.bin,$@),--profile) --sdk "$(CHERI)/.." --candidate "$(NEWLIB_PURECAP)" --webkit-build "$(WEBKIT_WEBCORE_OUTPUT)/build" --header build/tests/newlib-application-header.o --output "$(@D)"

# Full desktop, ordinary kernel and Workbench. Keep the 16 MiB user disk intact.
.PHONY: build-desktop-webkit run-desktop-webkit test-desktop-webkit
build-desktop-webkit: $(SPICENET_RENDERER)
	mkdir -p "$(dir $(WEBKIT_DESKTOP_DISK))"
	$(MAKE) all DISK_IMAGE="$(WEBKIT_DESKTOP_DISK)" DISK_IMAGE_SIZE=256M DESKTOP_WEBCORE="$(SPICENET_RENDERER)"

run-desktop-webkit: build-desktop-webkit
	$(MAKE) run-installed DISK_IMAGE="$(WEBKIT_DESKTOP_DISK)"

test-desktop-webkit: build-desktop-webkit
	python3 tools/test_spicenet_webkit.py --qemu "$(QEMU_SYSTEM)" --desktop . --installed "$(WEBKIT_DESKTOP_DISK)" --output "$(or $(WEBKIT_RUNTIME_TEST_OUTPUT),$(SPICENET_DIR)/desktop-$$(date +%s))"

.PHONY: test-spicenet-builtin
test-spicenet-builtin: $(SPICENET_DIR)/kernel.elf workbench.bin
	python3 tools/test_spicenet_webkit.py --qemu "$(QEMU_SYSTEM)" --desktop "$(SPICENET_DIR)" --builtin workbench.bin --output "$(or $(WEBKIT_RUNTIME_TEST_OUTPUT),$(SPICENET_DIR)/builtin-$$(date +%s))"

test-spicenet-webkit run-spicenet-webkit: build-spicenet-webkit
	python3 tools/test_spicenet_webkit.py $(if $(filter run-spicenet-webkit,$@),--interactive) --qemu "$(QEMU_SYSTEM)" --desktop "$(SPICENET_DIR)" --renderer "$(SPICENET_RENDERER)" --output "$(or $(WEBKIT_RUNTIME_TEST_OUTPUT),$(SPICENET_DIR)/run-$$(date +%s))"

# Isolate the large WebCore probe from the normal program loader.
build/tests/webcore-program.o: libraries/program_library.c libraries/program_library.h libraries/program_image.h exec/memory_capability.h
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -DSPICEOS_WEBCORE_SMOKE -fno-builtin -MMD -MP -c $< -o $@

build/tests/kernel-webcore.elf: kernel-newlib-test.elf build/tests/webcore-program.o
	$(CC) $(CFLAGS) $(LDFLAGS) $(filter-out exec.o trap.o build/libraries/program_library.o,$(KERNEL_OBJECTS)) build/tests/webcore-program.o build/tests/exec-memory-test.o build/tests/trap-memory-test.o $(NEWLIB_TEST_OBJECTS) $(NEWLIB_EXEC_ARCHIVE) -Wl,--gc-sections -o $@

WEBCORE_SMOKE_OUTPUT = $(WEBKIT_WEBCORE_OUTPUT)/document-smoke
.PHONY: build-webcore-document-smoke test-webcore-document-spiceos
build-webcore-document-smoke: build-webcore-spiceos build/tests/newlib-application-header.o
	python3 tools/link_webcore_document_smoke.py --sdk "$(CHERI)/.." --candidate "$(NEWLIB_PURECAP)" --webkit-build "$(WEBKIT_WEBCORE_OUTPUT)/build" --header build/tests/newlib-application-header.o --output "$(WEBCORE_SMOKE_OUTPUT)"

test-webcore-document-spiceos: build/tests/kernel-webcore.elf workbench.bin build-webcore-document-smoke
	python3 tools/test_exec_memory_qemu.py --kernel build/tests/kernel-webcore.elf --qemu "$(QEMU_SYSTEM)" --timeout 600 --fresh-disk --webcore-preview --loaded-program-only --program "$(WEBCORE_SMOKE_OUTPUT)/webcore-document.bin" --require-marker 'purecap WebCore parsed markup into a DOM document' --require-marker 'WebCore CSS layout passed' --require-marker 'WebCore Cairo software paint passed' $(if $(WEBKIT_RUNTIME_TEST_OUTPUT),--output "$(WEBKIT_RUNTIME_TEST_OUTPUT)")

.PHONY: test-webcore-http-spiceos
test-webcore-http-spiceos: build/tests/kernel-webcore.elf workbench.bin build-webcore-document-smoke
	python3 tools/test_exec_memory_qemu.py --kernel build/tests/kernel-webcore.elf --qemu "$(QEMU_SYSTEM)" --timeout 600 --fresh-disk --webcore-http --loaded-program-only --program "$(WEBCORE_SMOKE_OUTPUT)/webcore-document.bin" $(if $(WEBKIT_RUNTIME_TEST_OUTPUT),--output "$(WEBKIT_RUNTIME_TEST_OUTPUT)")

.PHONY: test-navigation-budget
test-navigation-budget:
	mkdir -p build/tests
	$(HOST_CC) -ffunction-sections -fsanitize=address,undefined -c apps/browser/webkit/port/resources/SpiceOSHttp.c -o build/tests/navigation-http.o
	$(CXX) -std=c++17 -pthread -fsanitize=address,undefined -Wl,--gc-sections tools/test_navigation_budget.cpp build/tests/navigation-http.o -o build/tests/test-navigation-budget
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 build/tests/test-navigation-budget

# Isolated Ladybird AK trial, no dependency from the desktop build.
LADYBIRD_DIR = build/ladybird
LADYBIRD_SOURCE = $(LADYBIRD_DIR)/source
LADYBIRD_REV = 01cec9edb9e510a82bfd7bf0256796bd31515215
.PHONY: test-ladybird-ak
test-ladybird-ak: kernel-newlib-test.elf workbench.bin build/tests/newlib-application-header.o $(NEWLIB_CXX)/report.json
	test "$$(git -C $(LADYBIRD_SOURCE) rev-parse HEAD)" = "$(LADYBIRD_REV)"
	clang++ -O2 -std=c++23 -I$(LADYBIRD_SOURCE) apps/browser/ladybird/ak_bench.cpp -o $(LADYBIRD_DIR)/host
	$(LADYBIRD_DIR)/host
	$(CHERI)/clang++ --target=riscv64-unknown-elf -march=rv64gxcheri -mabi=l64pc128 -ffreestanding -O2 -std=c++23 -fPIC -fno-exceptions -fno-rtti -nostdinc -I$(NEWLIB_CXX)/include -isystem $(CHERI)/../../../llvm-project/libcxx/include -isystem $(NEWLIB_PURECAP)/sysroot/usr/include -isystem $$($(CHERI)/clang -print-resource-dir)/include -include spiceos/exec_pthread.h -D_GNU_SOURCE -I$(LADYBIRD_SOURCE) -c apps/browser/ladybird/ak_bench.cpp -o $(LADYBIRD_DIR)/ak.o
	$(CC) $(NEWLIB_APP_FLAGS) -DSPICEOS_LADYBIRD_TEST -c tools/test_newlib_application.c -o $(LADYBIRD_DIR)/app.o
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none,--gc-sections $(LADYBIRD_DIR)/app.o build/tests/newlib-application-header.o $(LADYBIRD_DIR)/ak.o $(NEWLIB_EXEC_ARCHIVE) -o $(LADYBIRD_DIR)/ak.elf
	$(OBJCOPY) -O binary $(LADYBIRD_DIR)/ak.elf $(LADYBIRD_DIR)/ak.bin
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu "$(QEMU_SYSTEM)" --fresh-disk --loaded-program-only --check-both-loads --program $(LADYBIRD_DIR)/ak.bin --require-marker 'Ladybird AK 2000000 hashes' --output $(LADYBIRD_DIR)/run-$$(date +%s)

LADYBIRD_CPP = $(LADYBIRD_DIR)/cpp
LADYBIRD_TOKEN = $(LADYBIRD_DIR)/tokenizer
LADYBIRD_AK_UNITS = ByteString DeprecatedFlyString FlyString String StringBase StringBuilder StringImpl StringUtils StringView Utf8View
LADYBIRD_TOKEN_FLAGS = --target=riscv64-unknown-elf -march=rv64gxcheri -mabi=l64pc128 -ffreestanding -O2 -std=c++23 -fPIC -fno-exceptions -fno-rtti \
	-ffunction-sections -fdata-sections -nostdinc -I$(NEWLIB_CXX)/include -isystem $(CHERI)/../../../llvm-project/libcxx/include \
	-isystem $(NEWLIB_PURECAP)/sysroot/usr/include -isystem $$($(CHERI)/clang -print-resource-dir)/include \
	-include spiceos/exec_pthread.h -D_GNU_SOURCE -I$(LADYBIRD_TOKEN) -I$(LADYBIRD_CPP)/Userland/Libraries

$(LADYBIRD_TOKEN)/prepared: apps/browser/ladybird/standalone.patch $(NEWLIB_CXX)/report.json
	test "$$(git -C $(LADYBIRD_CPP) rev-parse HEAD)" = "2cc2646f5585e4a1f617ac809806bf05e8e515a4"
	mkdir -p $(@D)
	git -C $(LADYBIRD_CPP) diff --quiet HEAD -- AK Userland/Libraries
	cp -R $(LADYBIRD_CPP)/AK $(@D)/
	mkdir -p $(@D)/Userland/Libraries/LibWeb/HTML/Parser
	cp $(LADYBIRD_CPP)/Userland/Libraries/LibWeb/HTML/Parser/HTMLTokenizer.cpp $(@D)/Userland/Libraries/LibWeb/HTML/Parser/
	patch --batch --fuzz=0 -p1 -d $(@D) < $<
	touch $@

$(LADYBIRD_TOKEN)/%.o: $(LADYBIRD_TOKEN)/prepared
	$(CHERI)/clang++ $(LADYBIRD_TOKEN_FLAGS) -c $(@D)/AK/$*.cpp -o $@
$(LADYBIRD_TOKEN)/html.o: $(LADYBIRD_TOKEN)/prepared
	$(CHERI)/clang++ $(LADYBIRD_TOKEN_FLAGS) -c $(@D)/Userland/Libraries/LibWeb/HTML/Parser/HTMLTokenizer.cpp -o $@
$(LADYBIRD_TOKEN)/fixture.o: apps/browser/ladybird/token_test.cpp $(LADYBIRD_TOKEN)/prepared
	$(CHERI)/clang++ $(LADYBIRD_TOKEN_FLAGS) -c $< -o $@
$(LADYBIRD_TOKEN)/app.o: tools/test_newlib_application.c $(LADYBIRD_TOKEN)/prepared
	$(CC) $(NEWLIB_APP_FLAGS) -DSPICEOS_LADYBIRD_TOKEN_TEST -c $< -o $@
$(LADYBIRD_TOKEN)/html.bin: $(addprefix $(LADYBIRD_TOKEN)/,$(addsuffix .o,$(LADYBIRD_AK_UNITS) html fixture app)) build/tests/newlib-application-header.o $(NEWLIB_EXEC_ARCHIVE) apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none,--gc-sections $(filter %.o,$^) $(NEWLIB_CXX)/libcxx-exec.a $(NEWLIB_EXEC_ARCHIVE) -o $(@D)/html.elf
	$(OBJCOPY) -O binary $(@D)/html.elf $@
.PHONY: test-ladybird-tokenizer
test-ladybird-tokenizer: kernel-newlib-test.elf workbench.bin $(LADYBIRD_TOKEN)/html.bin
	python3 tools/test_exec_memory_qemu.py --kernel kernel-newlib-test.elf --qemu "$(QEMU_SYSTEM)" --fresh-disk --loaded-program-only --check-both-loads --program $(LADYBIRD_TOKEN)/html.bin --require-marker 'Ladybird HTML tokenizer passed' --output $(LADYBIRD_DIR)/html-$$(date +%s)
