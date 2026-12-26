# The game for the DSi: make -f port/nds/Makefile (from the root of the repository) -> build/port/nds/dkr64ds.nds
NDS_NAME := dkr64ds
NDS_OUT := build/port/nds
NDS_ASSETS := build/port/assets.bin
NDS_ICON := build/port/icon.bmp
PYTHON ?= python3

# The same definitions as port/Makefile
VERSION_DEFS := -DVERSION_pal_v80 -DCIC_ID=6103 -DBUILD_VERSION=VERSION_G
GAME_DEFS := -DNON_MATCHING=1 -DAVOID_UB=1 -DDKR_PORT -DDKR_FAST_MATH -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI $(VERSION_DEFS) \
	-D_MIPS_SZLONG=32 -D_LANGUAGE_C
GAME_INC := -Igame/include -Igame/include/PR -Igame/include/PRinternal -Igame/include/libc -Igame/src -Igame \
	-Igame/libultra/src/audio -I. -Iport/include
# Thumb for the game's code, which is too large for the instruction cache; the renderer and the maths are ARM code
GAME_MODE ?= -mthumb
ARM9_CFLAGS = $(GAME_DEFS) $(GAME_INC) $(if $(filter game/%,$<),$(GAME_MODE) -w -ffreestanding,-Wall -Wno-unknown-pragmas) \
	-Wno-error=implicit-function-declaration

# Keep this list the same as in port/Makefile, which explains it
A := game/libultra/src/audio
SKIP := game/src/get_stack_pointer.c game/libultra/src/gu/sinf.c game/libultra/src/gu/cosf.c $(A)/env.c $(A)/filter.c \
	$(A)/initfx.c $(A)/load.c $(A)/mainbus.c $(A)/resample.c $(A)/save.c $(A)/synallocvoice.c $(A)/synfreevoice.c \
	$(A)/synsetfxmix.c $(A)/synsetpitch.c $(A)/synsetvol.c $(A)/synstartvoice.c $(A)/synstopvoice.c \
	$(A)/mips1/syn%.c $(A)/mips1/auxbus.c $(A)/mips1/drvrnew.c $(A)/mips1/reverb.c

ARM9_SRC := $(filter-out $(SKIP),$(wildcard game/src/*.c game/libultra/src/audio/*.c game/libultra/src/audio/mips1/*.c \
	game/libultra/src/gu/*.c port/common/*.c port/common/asm_replacements/*.c port/nds/arm9/*.c port/nds/arm9/*.s))
ARM7_SRC := $(wildcard port/nds/arm7/*.c port/nds/arm7/*.s)

ASSETS_LUT_SIZE = $(shell $(PYTHON) tools/port/lut_size.py $(NDS_ASSETS))
ARM9_LDFLAGS = -Wl,--defsym=__ASSETS_LUT_START=0 -Wl,--defsym=__ASSETS_LUT_END=$(ASSETS_LUT_SIZE) \
	-Wl,--defsym=__ROM_END=0x1000

ITCM_LIST ?= port/nds/itcm.txt
ITCM_LIBGCC ?= _arm_addsubsf3.o _arm_muldivsf3.o _arm_cmpsf2.o _arm_fixsfsi.o _arm_addsubdf3.o _arm_muldivdf3.o

# For tests: make -f port/nds/Makefile DEBUG_SCRIPT='4000:bot:1' builds build/port/nds-debug/dkr64ds.nds with
# port/host/debug_hook.c, which describes the script. Remove debug_hook.o to change the script.
ifdef DEBUG_SCRIPT
NDS_OUT := build/port/nds-debug
ARM9_SRC += port/host/debug_hook.c
ARM9_CFLAGS += -DDKR_DEBUG_SCRIPT='"$(DEBUG_SCRIPT)"'
ARM9_LDFLAGS += -Wl,--wrap=plat_pad
endif

include port/nds/build.mk

$(NDS_ICON): $(NDS_ASSETS) tools/port/make_icon.py
	$(PYTHON) tools/port/make_icon.py
