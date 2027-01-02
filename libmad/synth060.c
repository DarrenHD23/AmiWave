/*
 * AmiWave: libmad's subband synthesis by synth_a060.S, straight to 16 bit
 * stereo. Bit for bit what mad_synth_frame() and player.c's scale() make.
 * Classic 68k builds only.
 */
# ifdef HAVE_CONFIG_H
#  include "config.h"
# endif
# include <string.h>
# include "mad.h"
# include "synth060.h"

extern void aw_synth060(mad_fixed_t *hist, mad_fixed_t const *in, short *out,
			unsigned int phase, unsigned int slots, int right);

void aw_synth_init(struct AWSynth *s)
{
  memset(s, 0, sizeof(*s));
  s->twin = 1;
}

/* the same on both channels? (Most pairs differ at once, so this costs
   nothing where it doesn't help) */
static int same(mad_fixed_t const *a, mad_fixed_t const *b, unsigned int n)
{
  for (; n; n--) if (*a++ != *b++) return 0;
  return 1;
}

/* out: 32 * MAD_NSBSAMPLES() stereo samples */
void aw_synth_frame(struct AWSynth *s, struct mad_frame const *frame, short *out)
{
  unsigned int ns = MAD_NSBSAMPLES(&frame->header);
  int mono = MAD_NCHANNELS(&frame->header) == 1;
  int alike = mono || same(frame->sbsample[0][0], frame->sbsample[1][0], ns * 32);

  /* s->twin: the right channel's history is the left one's (and isn't kept) */
  if (!alike && s->twin) {
    memcpy(s->hist[1], s->hist[0], sizeof(s->hist[0]));
    s->twin = 0;
  }
  aw_synth060(s->hist[0], frame->sbsample[0][0], out, s->phase, ns, 0);
  if (alike && (s->twin || mono)) {
    unsigned int n;
    unsigned long *p = (unsigned long *) out;
    for (n = ns * 32; n; n--, p++) *p = (*p & 0xffff0000UL) | *p >> 16;
    s->twin = 1;
  }
  else {
    aw_synth060(s->hist[1], frame->sbsample[1][0], out + 1, s->phase, ns, 1);
    if (alike && ns >= 16) s->twin = 1;		/* 16 alike: all of the history */
  }
  s->phase = (s->phase + ns) % 16;
}
