/*
 * AmiWave - the smooth renderer on the ZZ9000's ARM (see awarm.h)
 */
#ifndef AW_ARMGFX_H
#define AW_ARMGFX_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include "hqrender.h"

struct ARMGfx;

/* starts PROGDIR:AmiWave.arm on the card; NULL with a reason in err */
struct ARMGfx *armgfx_open(char *err, int errsize);
/* ... or another app that speaks the same way */
struct ARMGfx *armgfx_open_app(const char *file, char *err, int errsize);
void armgfx_close(struct ARMGfx *g);

/* Is the window on a screen of this card, in a format the card can copy
   into? Call when the screen changes. */
BOOL armgfx_screen_ok(struct ARMGfx *g, struct Window *win);

/* hands a frame over (returns at once) */
BOOL armgfx_start(struct ARMGfx *g, const struct HQState *st);
BOOL armgfx_start_data(struct ARMGfx *g, const void *data, ULONG bytes, ULONG w, ULONG h);
BOOL armgfx_busy(struct ARMGfx *g);
/* waits for it and copies the changed rectangles into the window.
   FALSE if the card failed (then stop using it). */
BOOL armgfx_finish(struct ARMGfx *g, struct Window *win, int cx0, int cy0);

#endif
