/* 68k Fractal's formulas with the FPU: a file of its own, built with FPU
   instructions. Only called when the Amiga has one. */
#include <exec/types.h>
#include <string.h>
#define AW_FRACTAL_SUMS_ONLY
#include "fractal.h"
#define FC_NAME calc_floats
#define FC_FLOAT
#include "fractalcalc.h"

void calc_fpu(const struct FJob *j, int line, ULONG *out);
void calc_fpu(const struct FJob *j, int line, ULONG *out) { calc_floats(j, line, out); }
