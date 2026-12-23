/* libmad configuration for AmigaOS 3.x / m68k (hand written, no autoconf) */
#ifndef AW_MAD_CONFIG_H
#define AW_MAD_CONFIG_H
#define HAVE_ASSERT_H 1
#define HAVE_LIMITS_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define STDC_HEADERS 1
#define NDEBUG 1
#define SIZEOF_INT 4
#ifdef __SIZEOF_LONG__
#define SIZEOF_LONG __SIZEOF_LONG__
#else
#define SIZEOF_LONG 4
#endif
#define SIZEOF_LONG_LONG 8
#define PACKAGE "libmad"
#define VERSION "0.15.1b"
/* Memory comes from exec's AllocVec so the decoder is safe to run in its
   own process (see src/madalloc.c). */
#include <stddef.h>
void *aw_mad_malloc(size_t n);
void *aw_mad_calloc(size_t n, size_t s);
void  aw_mad_free(void *p);
#define malloc aw_mad_malloc
#define calloc aw_mad_calloc
#define free   aw_mad_free
#endif
