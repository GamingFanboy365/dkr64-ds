# The game's audio alone on the DSi: make -f tests/port/audio_nds_test.mk [SONG=22] [EFFECTS=1], from the root of the
# repository, after python3 tests/port/test_audio_port.py, which converts the samples.
SONG ?= 22
NDS_NAME := audio
NDS_OUT := build/port/nds-audio
NDS_TITLE := DKR64 DS audio test;DSi mode only
A := game/libultra/src/audio
ARM9_SRC := tests/port/audio_nds_test.c port/common/audio_synth.c port/nds/arm9/platform_nds.c port/nds/arm9/coro_nds.c \
	port/nds/arm9/audio_nds.c game/src/audio.c game/src/audiomgr.c game/src/audiosfx.c \
	$(addprefix $(A)/,$(addsuffix .c,bnkf cents2ratio copy cseq cspgetchlvol cspgetstate cspgettempo cspplay cspsetbank \
	cspsetchlvol cspsetpan cspsetseq cspsettempo cspsetvol cspstop event heapalloc heapinit seqpgetfxmix sl synaddplayer \
	syndelete synsetpriority mips1/cspgetfadein mips1/csplayer mips1/cspsetfadein mips1/seqchannel mips1/seqplayer \
	mips1/unknown_064690))
ARM7_SRC := port/nds/arm7/main.c port/nds/arm7/audio7.c
ARM9_CFLAGS := -w -Igame/include -Igame/include/PR -Igame/include/PRinternal -Igame/include/libc -Igame/src -Igame \
	-I$(A) -Iport/include -DNON_MATCHING=1 -DAVOID_UB=1 -DDKR_PORT -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI \
	-DVERSION_pal_v80 -DCIC_ID=6103 -DBUILD_VERSION=VERSION_G -D_MIPS_SZLONG=32 -D_LANGUAGE_C -DSONG=$(SONG) \
	$(if $(EFFECTS),-DEFFECTS)
NDS_ASSETS := build/port/test/audio/audio_test.bin
include port/nds/build.mk

$(NDS_ASSETS): build/port/test/audio/audio_table.bin build/port/test/audio/audio.bin
	cat $^ > $@
