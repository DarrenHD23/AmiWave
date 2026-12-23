/*
 * AmiWave - which system and CPU this build is for
 *
 *   classic  m68k AmigaOS 3.x, 68020-68060, with the WarpOS PPC decoder
 *            and the DSP3210 visualiser
 *   vampire  m68k for the Apollo 68080 (AW_VAMPIRE)
 *   emu68    m68k tuned for Emu68 on the Raspberry Pi (AW_EMU68)
 *   os4      AmigaOS 4 (native PowerPC)
 *   morphos  MorphOS (native PowerPC)
 *   aros     AROS (native x86)
 */
#ifndef AW_PLATFORM_H
#define AW_PLATFORM_H

#include <stdint.h>

#if defined(__amigaos4__)
#  define AW_SYSTEM "AmigaOS 4"
#  define AW_CPU    "PPC"
#  define AW_NATIVE 1
#elif defined(__MORPHOS__)
#  define AW_SYSTEM "MorphOS"
#  define AW_CPU    "PPC"
#  define AW_NATIVE 1
#elif defined(__AROS__)
#  define AW_SYSTEM "AROS"
#  if defined(__x86_64__)
#    define AW_CPU  "x86-64"
#  elif defined(__i386__)
#    define AW_CPU  "x86"
#  elif defined(__arm__) || defined(__aarch64__)
#    define AW_CPU  "ARM"
#  else
#    define AW_CPU  "native"
#  endif
#  define AW_NATIVE 1
#elif defined(AW_VAMPIRE)
#  define AW_SYSTEM "AmigaOS 3 (Vampire)"
#  define AW_CPU    "080"
#elif defined(AW_EMU68)
#  define AW_SYSTEM "AmigaOS 3 (Emu68)"
#  define AW_CPU    "Emu68"
#else
#  define AW_SYSTEM "AmigaOS 3"
#  define AW_CPU    "68k"
#endif

/* the WarpOS decoder and the DSP3210 only exist on classic 68k machines */
#if defined(AW_NATIVE) || defined(AW_VAMPIRE) || defined(AW_EMU68)
#  ifndef AW_NO_PPC
#    define AW_NO_PPC 1
#  endif
#  ifndef AW_NO_DSP
#    define AW_NO_DSP 1
#  endif
#endif

/* an integer as wide as a pointer, for tag lists and alignment */
typedef uintptr_t aw_uptr;
#define AWT (aw_uptr)      /* cast for a tag value */

#endif
