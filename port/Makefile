# Host build of the port: make -f port/Makefile (from the repository root)
B := build/port/host
CC := gcc
VERSION_DEFS := -DVERSION_pal_v80 -DCIC_ID=6103 -DBUILD_VERSION=VERSION_G
GAME_DEFS := -DNON_MATCHING=1 -DAVOID_UB=1 -DDKR_PORT -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI $(VERSION_DEFS) \
	-D_MIPS_SZLONG=32 -D_LANGUAGE_C
GAME_INC := -Igame/include -Igame/include/PR -Igame/include/PRinternal -Igame/include/libc -Igame/src -Igame \
	-Igame/libultra/src/audio -Iport/include
ABI := -m32 -std=gnu99 -malign-double -funsigned-char -fno-strict-aliasing -fwrapv
OPT ?= -O1 -g

GAME_SRC := $(filter-out $(SKIP),$(wildcard game/src/*.c game/libultra/src/audio/*.c game/libultra/src/audio/mips1/*.c \
	game/libultra/src/gu/*.c))
COMMON_SRC := $(wildcard port/common/*.c port/common/asm_replacements/*.c)
HOST_SRC := $(wildcard port/host/*.c)
OBJ := $(patsubst %.c,$(B)/%.o,$(GAME_SRC) $(COMMON_SRC) $(HOST_SRC))

# The game reads two words of the cartridge header to detect copies, and takes the asset table's position from the
# linker. The asset image starts with the table.
ASSETS_LUT_SIZE ?= $(shell $(PYTHON) tools/port/lut_size.py build/port/assets.bin)
PYTHON ?= python3

$(B)/dkr: $(OBJ)
	$(CC) -m32 -no-pie -rdynamic -o $@ $^ -lm -Wl,--defsym=__ASSETS_LUT_START=0 \
		-Wl,--defsym=__ASSETS_LUT_END=$(ASSETS_LUT_SIZE) -Wl,--defsym=__ROM_END=0x1000

$(B)/game/%.o: game/%.c
	@mkdir -p $(@D)
	$(CC) $(ABI) $(OPT) $(GAME_DEFS) $(GAME_INC) -w -ffreestanding -MMD -c -o $@ $<

$(B)/port/%.o: port/%.c
	@mkdir -p $(@D)
	$(CC) $(ABI) $(OPT) $(if $(filter port/host/%,$<),-Iport/include,$(GAME_DEFS) $(GAME_INC)) -Wall -Wno-unknown-pragmas -MMD -c -o $@ $<

-include $(OBJ:.o=.d)
