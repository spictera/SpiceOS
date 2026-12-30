VIDEOPLAYER_BUILD = build/videoplayer
VIDEOPLAYER_FLAGS = $(filter-out -fno-pic,$(WB_CFLAGS)) -fPIC -Iapps/common -fno-builtin -DVIDEOPLAYER_NATIVE -O2
VIDEOPLAYER_OBJECTS = $(VIDEOPLAYER_BUILD)/main.o $(VIDEOPLAYER_BUILD)/player.o $(VIDEOPLAYER_BUILD)/decoder.o $(VIDEOPLAYER_BUILD)/mp3.o $(VIDEOPLAYER_BUILD)/runtime.o $(VIDEOPLAYER_BUILD)/header.o
# The decoder must sustain real-time audio alongside desktop compositing.
$(VIDEOPLAYER_BUILD)/decoder.o: VIDEOPLAYER_FLAGS += -O2
$(VIDEOPLAYER_BUILD)/mp3.o: VIDEOPLAYER_FLAGS += -O2
$(VIDEOPLAYER_BUILD)/%.o: apps/videoplayer/%.c apps/videoplayer/videoplayer.mk apps/common/application.h
	mkdir -p $(@D)
	$(CC) $(VIDEOPLAYER_FLAGS) -c $< -o $@
$(VIDEOPLAYER_BUILD)/runtime.o: libc/string.c string.h
	mkdir -p $(@D)
	$(CC) $(VIDEOPLAYER_FLAGS) -c $< -o $@
$(VIDEOPLAYER_BUILD)/header.o: apps/common/program_header.S apps/common/program.ld
	mkdir -p $(@D)
	$(CC) $(VIDEOPLAYER_FLAGS) -c $< -o $@
videoplayer.elf: $(VIDEOPLAYER_OBJECTS) apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(VIDEOPLAYER_OBJECTS) -o $@
videoplayer.bin: videoplayer.elf
	$(OBJCOPY) -O binary $< $@
-include $(VIDEOPLAYER_OBJECTS:.o=.d)

# Compiler settings in the parent makefile also affect these objects.
$(VIDEOPLAYER_OBJECTS): Makefile
