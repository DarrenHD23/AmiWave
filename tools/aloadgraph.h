/*
 * ALoadColour's graph: the recent past, its scale and its picture. Kept
 * apart from the Amiga side so it can be drawn and checked anywhere.
 */
#ifndef ALOADGRAPH_H
#define ALOADGRAPH_H

#define HIST  2048              /* samples kept: wider than any window */
#define ONE   256               /* load average 1.0 */
#define FULL  1000              /* CPU usage 100 % */
#define VMAX  65535

static unsigned short hist[2][HIST];    /* the load average, the CPU usage */
static int hpos, hcount;                /* the next one's place; how many there are */

static int opt_scroll = 1;      /* columns the graph moves on when it is full; 0: half */
static int opt_scale = 1;       /* load average: at least this many divisions */
static int opt_step = 1;        /* a line at every opt_step'th */
static int opt_cpu;             /* 0 load average, 1 CPU usage */

static int used;                /* columns filled, from the left */

static void add_sample(int load, int cpu, int w)
{
    if (load < 0) load = 0;
    if (cpu < 0) cpu = 0;
    hist[0][hpos] = (unsigned short)(load > VMAX ? VMAX : load);
    hist[1][hpos] = (unsigned short)(cpu > FULL ? FULL : cpu);
    hpos = (hpos + 1) % HIST;
    if (hcount < HIST) hcount++;
    if (w > HIST) w = HIST;
    if (used >= w && w > 0) {
        int by = opt_scroll ? opt_scroll : w / 2;
        if (by < 1) by = 1;
        if (by > w) by = w;
        used = w - by;
    }
    used++;
}

/* column x of a graph w wide: its sample, or -1 where there is none yet */
static int column(int x)
{
    return x < used ? hist[opt_cpu][(hpos - used + x + HIST * 4) % HIST] : -1;
}

/* a graph w wide: what its top stands for, and how many divisions it has.
   The load average has one for every 1.0 (or opt_step): one more as soon as
   the highest column reaches the top, as ALoad has it */
static int graph_top(int w, int *divs)
{
    int x, high = 0, n;
    if (used > hcount) used = hcount;
    if (used > w) used = w;
    if (opt_cpu) { *divs = 4; return FULL; }
    for (x = 0; x < used; x++) if (column(x) > high) high = column(x);
    n = high / ONE + 1;
    if (n < opt_scale) n = opt_scale;
    n = (n + opt_step - 1) / opt_step;
    *divs = n;
    return n * opt_step * ONE;
}

/* rows from the bottom a value fills in a graph h high: something if it is
   anything */
static int rows(int v, int top, int h)
{
    int r;
    if (v <= 0) return 0;
    r = (v * h + top / 2) / top;
    return r < 1 ? 1 : r > h ? h : r;
}

/* the lines: every n'th division, so they are never closer than 4 rows */
static int line_every(int divs, int h)
{
    int n = 1;
    while (h * n / divs < 4 && n < divs) n++;
    return n;
}
static int line_row(int d, int divs, int h) { return h - 1 - d * h / divs; }

/* 0xRRGGBB on the ramp, t = 0..4096: green, yellow, orange, red */
static unsigned long ramp_rgb(int t)
{
    static const unsigned char key[4][3] = {
        { 0x30, 0xd0, 0x40 }, { 0xff, 0xe0, 0x20 }, { 0xff, 0x90, 0x10 }, { 0xff, 0x28, 0x20 } };
    int u = t * 3, seg = u >> 12, f;
    if (seg > 2) seg = 2;
    f = u - (seg << 12);
    return (unsigned long)(key[seg][0] + (key[seg + 1][0] - key[seg][0]) * f / 4096) << 16 |
           (unsigned long)(key[seg][1] + (key[seg + 1][1] - key[seg][1]) * f / 4096) << 8 |
           (unsigned long)(key[seg][2] + (key[seg + 1][2] - key[seg][2]) * f / 4096);
}

static unsigned long lighter(unsigned long c)
{
    return c + (((0xffffff - c) >> 1) & 0x7f7f7f);
}

#define GRID_RGB 0x344270UL

/* the whole graph as 32-bit pixels */
static void graph_pixels(ULONG *pix, int w, int h)
{
    static short high[HIST];            /* each column's rows: worked out once, not for every pixel */
    int x, y, d, divs, every, top = graph_top(w, &divs);
    for (x = 0; x < w && x < HIST; x++) high[x] = (short)rows(column(x), top, h);
    for (y = 0; y < h; y++) {           /* the ground: dark navy, a little lighter at the bottom */
        ULONG c = 0x0c1020 + (ULONG)(y * 0x0c / h) * 0x010101, *p = pix + y * w;
        for (x = 0; x < w; x++) p[x] = c;
    }
    for (y = h - 1; y >= 0; y--) {      /* row by row: a row has one colour */
        ULONG c = ramp_rgb((h - 1 - y) * 4096 / (h > 1 ? h - 1 : 1)), l = lighter(c), *p = pix + y * w;
        int r = h - y, any = 0;
        for (x = 0; x < used; x++) {
            int n = high[x];
            if (n >= r) { p[x] = n == r ? l : c; any = 1; }
        }
        if (!any) break;
    }
    every = line_every(divs, h);
    for (d = every; d < divs; d += every) {     /* the lines, darker where they cross the graph */
        int row = line_row(d, divs, h);
        ULONG *p = pix + row * w;
        for (x = 0; x < w; x++) {
            p[x] = x < HIST && high[x] > 0 && high[x] >= h - row ? (p[x] >> 1) & 0x7f7f7f : GRID_RGB;
        }
    }
}

#endif
