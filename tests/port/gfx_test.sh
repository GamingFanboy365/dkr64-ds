#!/bin/sh
# Builds and runs gfx_test.c; pictures land in build/port/test/. Needs baseroms/pal_v80.z64 and a 32-bit gcc.
set -e
cd "$(dirname "$0")/../.."
B=build/port/test
mkdir -p $B
[ -f $B/level5.bin ] || python3 tests/port/gfx_extract.py
ABI="-m32 -std=gnu99 -malign-double -funsigned-char -fno-strict-aliasing -fwrapv -g ${OPT:--O1}"
INC="-Igame/include -Igame/include/PR -Igame/include/PRinternal -Igame/src -Igame -Iport/include -I."
DEF="-DNON_MATCHING=1 -DAVOID_UB=1 -DDKR_PORT -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI -DVERSION_pal_v80
	-DCIC_ID=6103 -DBUILD_VERSION=VERSION_G -D_MIPS_SZLONG=32 -D_LANGUAGE_C"
for f in rcp_dkr textures_sprites; do gcc $ABI $INC -Igame/include/libc $DEF -w -ffreestanding -c game/src/$f.c -o $B/$f.o; done
gcc $ABI -Wall -Wextra -Iport/include $SAN -c port/common/gfx_dkr.c -o $B/gfx_dkr.o
gcc $ABI -Wall -Wextra -Iport/include $SAN -c port/common/gfx_tex.c -o $B/gfx_tex.o
gcc $ABI -Wall -Iport/include $SAN -c port/host/gx_soft.c -o $B/gx_soft.o
gcc $ABI $INC $DEF -D_ISOC11_SOURCE -D_XOPEN_SOURCE=500 -U_DEFAULT_SOURCE -w -c tests/port/gfx_test.c -o $B/gfx_test.o
gcc -m32 -no-pie $SAN -o $B/gfx_test $B/gfx_test.o $B/gfx_dkr.o $B/gfx_tex.o $B/gx_soft.o $B/rcp_dkr.o \
	$B/textures_sprites.o -Wl,--unresolved-symbols=ignore-all -lm
$B/gfx_test
