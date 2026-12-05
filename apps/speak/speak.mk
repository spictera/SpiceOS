SPEAK_BUILD = build/speak
SPEAK_FLAGS = $(NEWLIB_APP_FLAGS) -I$(ESPEAK_DIR)/src/include
SPEAK_OBJECTS = $(SPEAK_BUILD)/main.o $(SPEAK_BUILD)/header.o
ESPEAK_LIB = $(ESPEAK_BUILD)/src/libespeak-ng/libespeak-ng.a
ESPEAK_UCD_LIB = $(ESPEAK_BUILD)/src/ucd-tools/libucd.a

$(ESPEAK_LIB) $(ESPEAK_UCD_LIB) &: newlib-espeak
	test -f "$@"

$(SPEAK_BUILD)/main.o: apps/speak/main.c devices/narrator.h $(ESPEAK_LIB)
	mkdir -p $(@D)
	$(CC) $(SPEAK_FLAGS) -c $< -o $@

$(SPEAK_BUILD)/header.o: apps/common/program_header.S apps/common/program.ld
	mkdir -p $(@D)
	$(CC) $(SPEAK_FLAGS) -c $< -o $@

narrator.elf: $(SPEAK_OBJECTS) $(ESPEAK_LIB) $(ESPEAK_UCD_LIB) $(NEWLIB_PURECAP)/build/libm.a $(NEWLIB_EXEC_ARCHIVE) apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(SPEAK_OBJECTS) $(ESPEAK_LIB) $(ESPEAK_UCD_LIB) $(NEWLIB_PURECAP)/build/libm.a $(NEWLIB_EXEC_ARCHIVE) -o $@

narrator.bin: narrator.elf
	$(OBJCOPY) -O binary $< $@

