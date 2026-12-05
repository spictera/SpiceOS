MP3PLAYER_BUILD = build/mp3player
MP3PLAYER_FLAGS = $(filter-out -fno-pic,$(WB_CFLAGS)) -fPIC -Iapps/common -fno-builtin -DMP3PLAYER_NATIVE
MP3PLAYER_OBJECTS = $(MP3PLAYER_BUILD)/main.o $(MP3PLAYER_BUILD)/player.o $(MP3PLAYER_BUILD)/decoder.o $(MP3PLAYER_BUILD)/runtime.o $(MP3PLAYER_BUILD)/header.o
# The decoder must sustain real-time audio alongside desktop compositing.
$(MP3PLAYER_BUILD)/decoder.o: MP3PLAYER_FLAGS += -O2
$(MP3PLAYER_BUILD)/%.o: apps/mp3player/%.c apps/mp3player/mp3player.mk apps/common/application.h
	mkdir -p $(@D)
	$(CC) $(MP3PLAYER_FLAGS) -c $< -o $@
$(MP3PLAYER_BUILD)/runtime.o: libc/string.c string.h
	mkdir -p $(@D)
	$(CC) $(MP3PLAYER_FLAGS) -c $< -o $@
$(MP3PLAYER_BUILD)/header.o: apps/common/program_header.S apps/common/program.ld
	mkdir -p $(@D)
	$(CC) $(MP3PLAYER_FLAGS) -c $< -o $@
mp3player.elf: $(MP3PLAYER_OBJECTS) apps/common/program.ld
	$(CC) $(filter-out -fno-pic,$(CFLAGS)) -fPIC -fuse-ld=lld -T apps/common/program.ld -Wl,--build-id=none -Wl,--gc-sections $(MP3PLAYER_OBJECTS) -o $@
mp3player.bin: mp3player.elf
	$(OBJCOPY) -O binary $< $@
-include $(MP3PLAYER_OBJECTS:.o=.d)

# Compiler settings in the parent makefile also affect these objects.
$(MP3PLAYER_OBJECTS): Makefile
