# Builds a DSi .nds from lists of sources. Included by port/nds/Makefile (the game) and port/nds/test/Makefile.
# Paths are relative to the root of the repository, from which make must run.
#
#   NDS_NAME        name of the outputs: $(NDS_OUT)/$(NDS_NAME).{nds,elf,arm7.elf,map}
#   NDS_OUT         output directory
#   ARM9_SRC        C and assembly sources for the ARM9
#   ARM7_SRC        the same for the ARM7
#   ARM9_CFLAGS     extra flags for ARM9 sources outside port/nds/, that is, for the game; ARM9_CFLAGS_<path> adds
#                   flags for one source
#   ARM9_LDFLAGS    extra linker flags
#   ARM9_EXTRA      extra object files and libraries
#   NDS_ASSETS      file that becomes nitro:/assets.bin
#   NDS_TITLE       text under the icon, lines separated by ;
#
# File names decide where code and data go: *.itcm.c is placed in ITCM (32 KB, no cache misses), *.dtcm.c in DTCM.
# For single functions and variables use ITCM_CODE, DTCM_DATA and DTCM_BSS from nds/ndstypes.h.

BLOCKSDS ?= /opt/wonderful/thirdparty/blocksds/core
WONDERFUL_TOOLCHAIN ?= /opt/wonderful
export BLOCKSDS
export PATH := $(WONDERFUL_TOOLCHAIN)/bin:$(PATH)
ARM_PREFIX := $(WONDERFUL_TOOLCHAIN)/toolchain/gcc-arm-none-eabi/bin/arm-none-eabi-
NDS_CC := $(ARM_PREFIX)gcc
NDSTOOL := $(BLOCKSDS)/tools/ndstool/ndstool

NDS_TITLE ?= Diddy Kong Racing 64 DS;DSi mode only
NDS_ICON ?= $(BLOCKSDS)/sys/icon.gif
# Header, see docs/port/dsi.md: DSi only, "####" marks homebrew
NDS_HEADER ?= -uc 3 -u 00030004 -g "\#\#\#\#" 00 DKR64DS 0

# ARM or Thumb code for the ARM9: ARM is faster per instruction, Thumb needs half the instruction cache
ARM9_MODE ?= -marm
ARM9_OPT ?= -O2
ARM7_OPT ?= -Os
# Bytes of DTCM for DTCM_DATA/DTCM_BSS; the rest is the stack of the main thread
DTCM_DATA_SIZE ?= 4096

ARM9_BASE := -mcpu=arm946e-s+nofp $(ARM9_MODE) $(ARM9_OPT) -g -ffunction-sections -fdata-sections \
	-funsigned-char -D__NDS__ -D__BLOCKSDS__ -DARM9 -DTARGET_NDS -specs=$(BLOCKSDS)/sys/crts/dsi_arm9.specs
# Sources in port/nds/ see libnds and use its ABI. All others are game code or shared with the host: they do not
# include libnds (except nds/ndstypes.h) and do not have its short enums. An enum must therefore not be part of a struct that both kinds of source use.
ARM9_NDS_CFLAGS := -std=gnu11 -Wall -isystem $(BLOCKSDS)/libs/libnds/include -Iport/include -Iport/nds/arm9
ARM9_GAME_CFLAGS = -std=gnu11 -fno-short-enums -fno-strict-aliasing -fwrapv $(ARM9_CFLAGS) \
	-idirafter $(BLOCKSDS)/libs/libnds/include
arm9_flags = $(if $(filter port/nds/%,$(1)),$(ARM9_NDS_CFLAGS),$(ARM9_GAME_CFLAGS)) $(ARM9_CFLAGS_$(1))
ARM7_BASE := -mcpu=arm7tdmi -mthumb -std=gnu11 $(ARM7_OPT) -g -ffunction-sections -fdata-sections -Wall \
	-D__NDS__ -D__BLOCKSDS__ -DARM7 -DTARGET_NDS \
	-isystem $(BLOCKSDS)/libs/libnds/include -Iport/include -specs=$(BLOCKSDS)/sys/crts/ds_arm7.specs

# Functions of the game that run from ITCM as well, by name, and members of libgcc (floating point, division)
ITCM_LIST ?=
ITCM_RENAME := $(foreach f,$(if $(ITCM_LIST),$(shell cat $(ITCM_LIST))),--rename-section .text.$(f)=.itcm.$(f))
ITCM_LIBGCC ?=
ITCM_LIBGCC_OBJ := $(addprefix $(NDS_OUT)/libgcc/,$(ITCM_LIBGCC))

ARM9_OBJ := $(addprefix $(NDS_OUT)/obj9/,$(addsuffix .o,$(ARM9_SRC)))
ARM7_OBJ := $(addprefix $(NDS_OUT)/obj7/,$(addsuffix .o,$(ARM7_SRC)))
NDS_ROM := $(NDS_OUT)/$(NDS_NAME).nds
NDS_ELF9 := $(NDS_OUT)/$(NDS_NAME).elf
NDS_ELF7 := $(NDS_OUT)/$(NDS_NAME).arm7.elf
NDS_FS := $(NDS_OUT)/nitrofs

.PHONY: nds
nds: $(NDS_ROM)

$(NDS_ROM): $(NDS_ELF9) $(NDS_ELF7) $(NDS_ASSETS) $(NDS_ICON)
	@rm -rf $(NDS_FS) && mkdir -p $(NDS_FS)
	@ln -f $(NDS_ASSETS) $(NDS_FS)/assets.bin 2>/dev/null || cp $(NDS_ASSETS) $(NDS_FS)/assets.bin
	$(NDSTOOL) -c $@ -9 $(NDS_ELF9) -7 $(NDS_ELF7) -d $(NDS_FS) -b $(NDS_ICON) "$(NDS_TITLE)" $(NDS_HEADER)

$(ARM9_OBJ): $(ITCM_LIST)

$(NDS_OUT)/libgcc/%.o:
	@mkdir -p $(@D)
	@cd $(@D) && $(ARM_PREFIX)ar x $$($(NDS_CC) -mcpu=arm946e-s+nofp $(ARM9_MODE) -print-libgcc-file-name) $(@F)
	@$(ARM_PREFIX)objcopy --rename-section .text=.itcm.libgcc $@

$(NDS_ELF9): $(ARM9_OBJ) $(ITCM_LIBGCC_OBJ)
	$(NDS_CC) -mcpu=arm946e-s+nofp $(ARM9_MODE) -specs=$(BLOCKSDS)/sys/crts/dsi_arm9.specs -o $@ $^ $(ARM9_EXTRA) \
		-L$(BLOCKSDS)/libs/libnds/lib -Wl,--start-group -lnds9 -lc -lm -Wl,--end-group \
		-Wl,-Map,$(NDS_OUT)/$(NDS_NAME).map -Wl,--no-enum-size-warning \
		-Wl,--defsym,__dtcm_data_size=$(DTCM_DATA_SIZE) $(ARM9_LDFLAGS)
	@$(ARM_PREFIX)size $@
	@# Loaders read the ARM9i part to 0x02400000 or, if static data reaches further, behind it: outside the official area
	@end=$$($(ARM_PREFIX)nm $@ | sed -n 's/^\([0-9a-f]*\) . __end__$$/\1/p'); if [ $$((0x$$end)) -gt $$((0x02400000)) ]; then \
		echo "error: static data ends at 0x$$end, above 0x02400000. Use malloc or TWL_BSS, see docs/port/dsi.md"; rm $@; exit 1; fi

$(NDS_ELF7): $(ARM7_OBJ)
	$(NDS_CC) -mcpu=arm7tdmi -mthumb -specs=$(BLOCKSDS)/sys/crts/ds_arm7.specs -o $@ $^ \
		-L$(BLOCKSDS)/libs/libnds/lib -Wl,--start-group -lnds7 -lc -Wl,--end-group -Wl,-Map,$(NDS_OUT)/$(NDS_NAME).arm7.map

$(NDS_OUT)/obj9/%.o: %
	@mkdir -p $(@D)
	$(NDS_CC) $(if $(filter %.s %.S,$<),-x assembler-with-cpp) $(ARM9_BASE) $(call arm9_flags,$<) -MMD -MP -c -o $@ $<
	$(if $(ITCM_RENAME),@$(ARM_PREFIX)objcopy $(ITCM_RENAME) $@)

$(NDS_OUT)/obj7/%.o: %
	@mkdir -p $(@D)
	$(NDS_CC) $(if $(filter %.s %.S,$<),-x assembler-with-cpp) $(ARM7_BASE) $(ARM7_CFLAGS) -MMD -MP -c -o $@ $<

-include $(ARM9_OBJ:.o=.d) $(ARM7_OBJ:.o=.d)
