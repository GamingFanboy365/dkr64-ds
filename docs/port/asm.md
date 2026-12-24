# Replacements for the handwritten assembly

`port/common/asm_replacements/` replaces everything in `game/src/hasm` and `game/src/get_stack_pointer.c`; neither is
compiled in the port. `port/include/fastmath.h` has the integer float helpers and the hooks for the DS divider and
square root unit (used if `__NDS__` and `ARM9` are defined, otherwise portable C).

| File | Contents |
|---|---|
| `math_util.c`, `math_tables.c` | `math_util.s`: matrices, sines, RNG, atan, roots, level lighting |
| `collision.c` | `collision.s` |
| `obj_animate.c`, `obj_shade_fast.c` | vertex animation, vertex lighting |
| `gzip_asm.c` | inflate, on top of `game/src/gzip.c`; works in place, may read 3 bytes past the input |
| `stack_pointer.c` | stub |

## Two builds

Without `DKR_FAST_MATH` every function returns the bits the N64 returns. With it, some matrix functions work on 30-bit
integers with a common exponent. Largest difference from the N64 found by the test:

| Function | Difference | Relative to |
|---|---|---|
| `mtxf_mul` | 1.6e-7 | largest element of mat1 times largest of mat2 |
| `mtxf_transform_point`, `mtxf_transform_dir` | 2.1e-7, 1.8e-7 | largest possible term |
| `mtxf_from_transform` | 1.2e-7 | scale |
| `mtxf_from_inverse_transform` | 6e-8, 1.6e-7 | 1 for the rotation, largest coordinate for the position |
| `vec3f_rotate`, `vec3f_rotate_ypr` | 2.0e-7, 2.2e-7 | largest coordinate |

One unit in the last place of a float is 6e-8 to 1.2e-7. Zero vectors stay exactly zero, but a result that cancels out
can be off by this much where the N64 gives 0. The lighting with a camera matrix uses `mtxf_transform_dir` and
truncates afterwards, so a colour could change by a step; the test has not seen it. Collision stays bit-identical: the
fixed point planes only sort out triangles that are clearly not touched. They are computed in
`generate_collision_candidates`, so call that after changing planes.

NaN, infinite inputs and denormals are not handled like on an IEEE FPU (denormals are 0), and conversions to integers saturate.

## Test

`tests/port/test_asm_replacements.py` runs the original code from the PAL 1.1 ROM in Unicorn and compares it with the C as an
x86 program and, if the compiler is there, as ARM code. It skips if `unicorn`, the ROM or `gcc -m32` is missing.
`--bench` prints the errors (as a part of the tolerance) and the table below. Not compared with the ROM:
`interrupts_disable/enable` beyond their return value, `set_breakpoint` and `stack_pointer.c`, which do nothing here.

## Speed

ARM instructions and estimated ARM9 cycles per call. The estimate counts issue cycles, load delays and taken branches,
and assumes that everything is in the caches or the TCMs and that the divider answers at once, so the real numbers are higher.

| Function | Exact, instr. / cycles | `DKR_FAST_MATH` | Factor |
|---|---|---|---|
| `mtxf_mul`, mat2 affine | 3461 / 4305 | 1322 / 1730 | 2.5 |
| `mtxf_mul`, any | 3818 / 4669 | 1648 / 2180 | 2.1 |
| `mtxf_transform_point` | 706 / 857 | 400 / 511 | 1.7 |
| `mtxf_transform_dir` | 573 / 698 | 300 / 383 | 1.8 |
| `mtxf_from_transform` | 1054 / 1309 | 590 / 780 | 1.7 |
| `mtxf_from_inverse_transform` | 1339 / 1645 | 538 / 686 | 2.4 |
| `vec3f_rotate` | 836 / 1037 | 301 / 394 | 2.6 |
| `port_sqrtf` (hardware unit) | 646 / 762 | 41 / 58 | 13 |
| `area_triangle_2d` (hardware unit) | 3606 / 4308 | 1184 / 1495 | 2.9 |
| `generate_collision_candidates`, 4 points | 2783 / 3853 | 4471 / 5863 | 0.7 |
| `resolve_collisions`, 4 points | 66496 / 84794 | 16187 / 21599 | 3.9 |

Integer code in both builds: `mtxf_to_mtx` 531 cycles, `sins_f` 40, `arctan2_f` 232, `obj_animate` about 50 per vertex,
`obj_shade_fast` 30 per vertex, `gzip_inflate` 24 per byte.

## Things to know about the original

* The candidate list tags segments and triangles with bit 31 of the pointer. No DS pointer has that bit, so here segments
  have bit 0 set: use `COLLISION_IS_SEGMENT` and `COLLISION_SEGMENT` from `fastmath.h`.
* The original runs over the end of the candidate list if entry 500 is a segment; the C stops there.
* Batches without a texture do count for collision, with surface type 0. An empty batch still tests one triangle.
* `mtxf_to_mtx` and `arctan2_f` round to nearest, `mtxf_to_mtxs` and the lighting truncate.
* `vec3s_reflect` subtracts x from the reflected z. `AVOID_UB`, which the port defines, corrects that.
* `obj_animate` accepts a model index equal to the number of models.
* `mtxf_mul` is called in place with the output on mat1.
* The old C in `game/src/hasm` has mistakes: pitch and yaw swapped in `vec3f_rotate_py`, rounding in `atan2s`, precedence in
  `mtxf_transform_dir`, collision as described above.
