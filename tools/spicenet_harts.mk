# Build an isolated guest kernel for browser timing experiments.
# Keep the normal Workbench and service binaries and their build flags.
include Makefile
.DEFAULT_GOAL := hart-kernel
HARTS ?= 4
ifneq ($(HARTS),2)
ifneq ($(HARTS),4)
$(error HARTS must be 2 or 4)
endif
endif

HART_DIR := $(SPICENET_DIR)/harts-$(HARTS)
HART_OBJECTS := $(addprefix $(HART_DIR)/,$(patsubst build/%,%,$(KERNEL_OBJECTS)))
HART_FLAGS := $(CFLAGS) -DMAX_HARTS=$(HARTS) -MMD -MP
HART_RULES := Makefile tools/spicenet_harts.mk

$(HART_DIR)/%.o: %.c $(HART_RULES)
	@mkdir -p $(@D)
	$(CC) $(HART_FLAGS) -fno-builtin -c $< -o $@

$(HART_DIR)/%.o: %.S $(HART_RULES)
	@mkdir -p $(@D)
	$(CC) $(HART_FLAGS) -c $< -o $@

$(HART_DIR)/boot.o: filesystem_service.bin networking_service.bin

$(HART_DIR)/kernel.elf: $(HART_OBJECTS) kernel.ld
	$(CC) $(CFLAGS) $(LDFLAGS) $(HART_OBJECTS) -o $@

.PHONY: hart-kernel run-harts
hart-kernel: $(HART_DIR)/kernel.elf
run-harts: hart-kernel
	$(MAKE) run-installed QEMU_SMP=$(HARTS) QEMU_BOOT_FILES=$(HART_DIR)/kernel.elf QEMU_BOOT_ARGS="-bios none -kernel $(HART_DIR)/kernel.elf"

-include $(HART_OBJECTS:.o=.d)
