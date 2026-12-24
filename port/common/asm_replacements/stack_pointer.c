/* Replaces game/src/get_stack_pointer.c, which is MIPS assembly for every compiler. Leave that file out of the build. */
#include "memory.h"

/** Official Name: diCpuTraceCurrentStack */
StackInfo *stack_pointer(void) {
    return __builtin_frame_address(0);
}
