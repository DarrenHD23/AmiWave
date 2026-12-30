/*
 * AmiWave - LED spectrum analyser state (portable C, no Amiga headers)
 */
#ifndef AW_VIS_H
#define AW_VIS_H

#define VIS_SAMPLES   256
#define VIS_MAX_BARS  64

struct VisState {
    int nbars;
    int nrows;
    int edge[VIS_MAX_BARS + 1];   /* FFT bin range of each bar           */
    long level[VIS_MAX_BARS];     /* current height, rows << 8            */
    long peak[VIS_MAX_BARS];      /* peak cap position, rows << 8         */
    int hold[VIS_MAX_BARS];       /* frames before the peak cap falls     */
    unsigned long frame;
};

/* (Re)configure for a grid of nbars x nrows LEDs */
void vis_setup(struct VisState *v, int nbars, int nrows);

/* Feed VIS_SAMPLES signed 16-bit mono samples */
void vis_update_spectrum(struct VisState *v, const short *samples);
/* nonzero: the FFT only every other picture (set by main.c) */
extern int vis_half_fft;
/* pictures a second the bars move at: 25 (default) or 50 */
extern int vis_rate;

/* Band levels computed elsewhere (the DSP): log2(magnitude) * 8, on the
   same scale vis_update_spectrum uses internally */
void vis_update_levels(struct VisState *v, const long *lg8);

/* the same from 128 ready-made bins of log magnitudes (mp3spec.c) */
void vis_update_bins(struct VisState *v, const unsigned char *lg8bins);

/* Gentle idle wave, used while nothing is playing */
void vis_update_idle(struct VisState *v);

/* Let everything fall back down (paused) */
void vis_update_fall(struct VisState *v);

/* Lit rows of a bar (0..nrows) and its peak row (0 = none) */
int vis_bar_rows(const struct VisState *v, int bar);
int vis_peak_row(const struct VisState *v, int bar);

#endif
