MODPLAYER_BUILD = build/modplayer
MODPLAYER_FLAGS = $(filter-out -fno-pic,$(WB_CFLAGS)) -fPIC -fno-builtin -DMODPLAYER_NATIVE
MODPLAYER_OBJECTS = $(MODPLAYER_BUILD)/main.o $(MODPLAYER_BUILD)/player.o $(MODPLAYER_BUILD)/decoder.o $(MODPLAYER_BUILD)/runtime.o $(MODPLAYER_BUILD)/header.o
$(MODPLAYER_BUILD)/%.o: apps/modplayer/%.c apps/modplayer/modplayer.mk apps/common/application.h
	mkdir -p $(@D)
	$(CC) $(MODPLAYER_FLAGS) -c $< -o $@
$(MODPLAYER_BUILD)/runtime.o: libc/string.c string.h
	mkdir -p $(@D)
	$(CC) $(MODPLAYER_FLAGS) -c $< -o $@
$(MODPLAYER_BUILD)/header.o: apps/common/program_header.S apps/common/program.ld
	mkdir -p $(@D)
	$(CC) $(MODPLAYER_FLAGS) -c $< -o $@
modplayer.elf: $(MODPLAYER_OBJECTS) apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(MODPLAYER_OBJECTS) -o $@
modplayer.bin: modplayer.elf
	$(OBJCOPY) -O binary $< $@
-include $(MODPLAYER_OBJECTS:.o=.d)

# Compiler settings in the parent makefile also affect these objects.
$(MODPLAYER_OBJECTS): Makefile
