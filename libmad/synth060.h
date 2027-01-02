/* AmiWave: see synth060.c */
# ifndef AW_SYNTH060_H
# define AW_SYNTH060_H

struct AWSynth {
  mad_fixed_t hist[2][768];	/* [ch]: x[2][16][8], y[2][16][16] (tools/gensynth060.py) */
  unsigned int phase;
  int twin;			/* both channels have hist[0] */
};

void aw_synth_init(struct AWSynth *);
void aw_synth_frame(struct AWSynth *, struct mad_frame const *, short *);

# endif
