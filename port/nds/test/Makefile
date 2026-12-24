# Hardware test program: make -f port/nds/test/Makefile (from the root of the repository)
NDS_NAME := ndstest
NDS_OUT := build/port/nds-test
NDS_TITLE := DKR64 DS platform test;DSi mode only
ARM9_SRC := port/nds/arm9/platform_nds.c port/nds/arm9/coro_nds.c port/nds/test/main.c
ARM7_SRC := port/nds/arm7/main.c port/nds/test/tone7.c
NDS_ASSETS ?= build/port/assets.bin
include port/nds/build.mk

# The program prints the checksum it computes; this prints the one it should be
.PHONY: checksum
checksum:
	python3 -c "import zlib; print('crc32 %08x' % zlib.crc32(open('$(NDS_ASSETS)','rb').read()))"
