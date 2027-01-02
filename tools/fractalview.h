/*
 * The Fractals - the window's view, where it flies, and the jobs for it. Part of
 * fractals.c, in a file of its own so that fractalcheck.c can run it as the
 * Amiga's compiler made it. Before it: fractal.h, settle(), set_...
 */
/* what a grid shows: needed again when it comes back */
struct Work {
    const struct FType *t;
    struct FView v;
    int gw, gh, turns, sym;
};
static struct Work job_w, pic_w;        /* the one being worked out, the one shown */
static struct FJob job;
static ULONG seq, t_job, t_new, step = 1000;    /* when the job began, when the newest grid came, how long they take */
static int pending, frames;
static int asp_x = 1, asp_y = 1;        /* a pixel's width and height */
#ifndef AW_FRACTALSYS_H
static int pw, ph;                      /* the window's inside */
#endif
static LONG points = 5000;              /* how many it does in time */
static int have_picture;
static const struct FType *tables_for;

static void tables(const struct FType *t)
{
    if (t != tables_for) { make_tables(t); tables_for = t; }
}

/* the grid's size: as many points as can be done in time, in the window's shape */
static void choose_grid(struct Work *w)
{
    static int lw, lh;
    LONG wx = (LONG)pw * asp_x, hy = (LONG)ph * asp_y, x = GW_MAX, y, p = points, most = (LONG)GW_MAX * GH_MAX;
#ifdef FRACTAL_DSP
    /* (the DSP's buffer holds half of the largest grid: all a symmetric one needs) */
    if (!w->sym) most = DSPBUF_LONGS * 2 / 3;
    if (p > most) p = most;
#endif
    if (wx < 1) wx = 1;
    if (hy < 1) hy = 1;
    while (wx > 4000 || hy > 4000) { wx = (wx >> 1) + 1; hy = (hy >> 1) + 1; }
#ifdef FRACTAL_WHOLE
    if (x > pw) x = (pw + 1) & ~1;
#endif
    while (x > GW_MIN && (x * (x * hy / wx) > p || x * hy / wx > GH_MAX)) x -= 2;
    if (x < GW_MIN) x = GW_MIN;
    y = (x * hy / wx) & ~1;
    if (y < 32) y = 32;
    if (y > GH_MAX) y = GH_MAX;
    /* a little more or less isn't worth the jump */
    if (lw && x <= lw + 8 && x >= lw - 8 && (LONG)lh * x <= y * lw + 2 * lw && (LONG)lh * x >= y * lw - 2 * lw &&
        (LONG)lw * lh <= p + p / 4 && (LONG)lw * lh <= most) { x = lw; y = lh; }
    w->gw = lw = x;
    w->gh = lh = y;
}

/* ---- where the view goes ---- */

static ULONG rnd = 1;
static ULONG dice(ULONG n) { rnd = rnd * 1103515245UL + 12345UL; return (rnd >> 8) % n; }

static struct FView home, view;         /* the type's own view; the one shown */
static LONG lz;                         /* how far in, octaves * 65536 */
static LONG aim_x, aim_y, aim_lz;       /* F_POINT: where it flies to */
static int flying;                      /* 0 in, 1 staying, 2 out */
static ULONG stay, age, th, wander;     /* how long there, how long this type: 1/10 ms; the wandering's angles */
static int fade = 256, next_type = -1;  /* to the next one through the dark */
static LONG max_lz = 13L << 16;         /* as far as the sums reach */

static void new_spot(const struct FType *t)
{
    const struct FSpot *s = &t->spot[dice(SPOTS(t))];
    aim_x = s->x;
    aim_y = s->y;
    aim_lz = (LONG)s->deep << 12;
    if (aim_lz > max_lz) aim_lz = max_lz;
    flying = 0;
}

static void new_type(int n)
{
    const struct FType *t = &ftype[n];
    set_type = n;
    home.x = t->flags & F_POINT ? t->cx : 0;
    home.y = t->flags & F_POINT ? t->cy : 0;
    home.h = t->h;
    home.rot = 0;
    view = home;
    lz = 0;
    age = 0;
    th = dice(65536) << 8;
    wander = dice(65536) << 8;
    if (t->flags & F_POINT) new_spot(t);
}

/* dt later (1/10 ms) */
static void fly(ULONG dt, const struct Beat *b)
{
    const struct FType *t = &ftype[set_type];
    LONG f, d = (LONG)dt, push = set_beat == 2 ? b->pulse * 2 : set_beat ? b->pulse : b->pulse / 2;
    age += dt;
    if (!set_auto) return;              /* (manual: it stands still, so that what is pointed at stays there) */
    if (t->flags & F_TURN) view.rot = (view.rot + ((dt * (16 + push / 4)) >> 2)) & 0xffffff;
    if (t->flags & F_POINT) {
        /* in at a third of an octave a second, faster on the beat; then out */
        if (flying == 0) { lz += d * (20 + push / 12) / 10; if (lz >= aim_lz) { lz = aim_lz; flying = 1; stay = 0; } }
        else if (flying == 1) { stay += dt; if (stay > 40000) flying = 2; }
        else { lz -= d * 6; if (lz <= 0) { lz = 0; new_spot(t); } }
        /* towards the spot twice as fast as in, so it is in the middle soon */
        f = zoomed(1L << 28, lz * 2);
        if (flying == 2 || lz) {
            view.x = aim_x + (LONG)(((long long)(home.x - aim_x) * f) >> 28);
            view.y = aim_y + (LONG)(((long long)(home.y - aim_y) * f) >> 28);
        }
    } else {
        /* in and out within a minute, round the middle */
        LONG most = (LONG)t->deep << 12, off;
        wander += dt * 4;
        if (most > max_lz) most = max_lz;
        lz = (LONG)(((long long)(32767 - fcos(wander * 5 >> 10)) * most) >> 16);
        off = (home.h >> 2) - (zoomed(home.h, lz) >> 2);
        view.x = home.x + (LONG)(((long long)off * fcos(wander >> 8)) >> 15) * 6 / 5;
        view.y = home.y + (LONG)(((long long)off * fsin(wander >> 8)) >> 15);
    }
    view.h = zoomed(home.h, lz);
}

/* the user's hand on it: no longer by itself */
static void by_hand(struct Window *w)
{
    if (set_auto) { set_auto = 0; settle(w, 1); }
}

/* closer by z (octaves * 65536), what is at mx, my staying there */
static void zoom_at(struct Window *w, LONG z, int mx, int my)
{
    LONG h0 = view.h, h1, nz = lz + z, ox, oy;
    by_hand(w);
    if (nz < -(1L << 14)) nz = -(1L << 14);
    if (nz > max_lz) nz = max_lz;
    h1 = nz < 0 ? home.h + (LONG)(((long long)(home.h >> 1) * -nz) >> 15) : zoomed(home.h, nz);
    lz = nz;
    if (ph > 0) {
        LONG d = (h0 - h1) / ph;
        turned((LONG)(mx - pw / 2) * d / asp_y * asp_x, (LONG)(my - ph / 2) * d, view.rot, &ox, &oy);
        view.x += ox;
        view.y += oy;
    }
    view.h = h1;
}

static void move_by(struct Window *w, int dx, int dy)
{
    LONG d = ph > 0 ? view.h / ph : 0, ox, oy, lim = Q28(2);
    by_hand(w);
    turned((LONG)dx * d / asp_y * asp_x, (LONG)dy * d, view.rot, &ox, &oy);
    view.x += ox;
    view.y += oy;
    if (view.x > lim) view.x = lim;
    if (view.x < -lim) view.x = -lim;
    if (view.y > lim) view.y = lim;
    if (view.y < -lim) view.y = -lim;
}

/* the next job: for where the view will be when it shows, and a little more
   than the window shows, for the time until the one after */
static void make_work(const struct Beat *b)
{
    const struct FType *t = &ftype[set_type];
    static LONG level;                  /* the bass: manual keeps the shape as it was */
    LONG cx = t->cx, cy = t->cy, r;
    int turns;
    if (set_auto) level = b->level;
    job_w.t = t;
    job_w.v = view;
#ifndef FRACTAL_WHOLE
    if (set_auto && t->flags & F_POINT && flying == 2) job_w.v.h += job_w.v.h / 8 * 3;     /* (going out) */
    else job_w.v.h += job_w.v.h / 24;
#endif
    job_w.sym = t->flags & F_SYM && !(t->flags & F_POINT) && !view.x && !view.y;
    choose_grid(&job_w);
    turns = t->turns;
    if (lz > 0) turns += (int)(lz >> 13) * (t->kernel == K_QUAD ? 5 : 7) / 8;     /* more steps the closer */
    if (turns > TURNS_MAX) turns = TURNS_MAX;
    job_w.turns = turns;
    if (t->flags & F_HEART) {
        LONG push = 4096 + 140 + level;                  /* 4096: on the edge itself */
        cx = ((fcos(th >> 8) / 2 - fcos((th >> 8) * 2) / 4) * push) * 2;
        cy = ((fsin(th >> 8) / 2 - fsin((th >> 8) * 2) / 4) * push) * 2;
    } else if (t->r) {
        r = t->r / 2 + (LONG)(((long long)t->r * level) >> 8);
        cx += (LONG)(((long long)r * fcos(th >> 8)) >> 15);
        cy += (LONG)(((long long)r * fsin(th >> 8)) >> 15);
    }
    make_job(&job, t, job_w.gw, job_w.gh, &job_w.v, cx, cy, turns, job_w.sym);
}

