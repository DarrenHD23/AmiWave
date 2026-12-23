/*
 * AmiWave - libmad's Layer III decoder, stopped after the requantised
 * frequency lines of the first granule (see AW_L3_SPECTRUM in layer3.c).
 * Built as a separate copy so the real decoder is untouched.
 */
#define HAVE_CONFIG_H 1
#if !defined(FPM_DEFAULT) && !defined(FPM_64BIT) && !defined(FPM_INTEL) && !defined(FPM_PPC)
#  if defined(__mc68000__)
#    define FPM_DEFAULT
#  else
#    define FPM_64BIT
#  endif
#endif
#define AW_L3_SPECTRUM 1
#define mad_layer_III aw_l3_spectrum_layer

#include "config.h"
#include "fixed.h"
void aw_l3_spectrum_hook(mad_fixed_t (*xr)[576], unsigned int nch, unsigned int samplerate);

#include "layer3.c"
