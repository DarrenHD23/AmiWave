/*
 * How busy dsp3210mpeg.device keeps the DSP, by its own counter.
 *
 * When the device starts its DSP program (at the first track after it was
 * opened, and never again while it stays open) it looks for a task called
 * "DSPmeter" and has the DSP count in the longword at that task's tc_UserData
 * while it waits: one more every 2048 or so instructions. So the task must be
 * there before the device starts: AmiWave sees to that before it opens
 * mhimdev, DSP Monitor when it is opened.
 *
 * The counter is never freed, as the DSP may count into it after all of us
 * have gone; it is found again under a public semaphore, so that whoever
 * comes later reads (and offers) the same one.
 */
#ifndef AW_DSPIDLE_H
#define AW_DSPIDLE_H

#ifndef AW_IDLETEST
#include <exec/types.h>
#endif

/* ---- the sums (checked on the build machine: dsp/idletest.c) ---- */

/* the DSP does nothing else: 2054 instructions of 4 clocks and a few clocks on
   the bus each time, at 50 MHz. A faster DSP shows itself by counting faster */
#define DSPIDLE_50MHZ 6050UL
#define DSPIDLE_MOST  13000UL           /* more than a 100 MHz DSP would: not a count */

struct DspIdle {
    ULONG last, max;
    int started, seen, quiet, pct;      /* seen: it counts; quiet: readings since it last moved */
};

/* a new reading, ms after the one before: how busy in %, -1 if it isn't known */
static int dspidle_read(struct DspIdle *d, ULONG count, ULONG ms)
{
    ULONG n = count - d->last, rate;
    int back = count < d->last, first = !d->started;
    d->last = count;
    d->started = 1;
    if (d->max < DSPIDLE_50MHZ || d->max > DSPIDLE_MOST) d->max = DSPIDLE_50MHZ;
    if (first) return -1;
    if (n) { d->seen = 1; d->quiet = 0; }
    else if (d->quiet < 1000) d->quiet++;
    if (!d->seen) return -1;
    if (back || !ms || ms > 60000) return d->pct;       /* (the device started the DSP afresh: from 0) */
    if (n > DSPIDLE_MOST * 60) return d->pct;
    rate = n * 1000 / ms;
    if (rate > DSPIDLE_MOST) return d->pct;
    if (rate > d->max) d->max = rate;
    d->pct = 100 - (int)(rate * 100 / d->max);
    return d->pct;
}

/* ---- the counter and its task ---- */
#ifdef __mc68000__
#include <exec/memory.h>
#include <exec/execbase.h>
#include <exec/semaphores.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>

#define DSPIDLE_NAME "AmiWave DSP idle count"

struct DspIdleShare {
    struct SignalSemaphore sem;
    volatile ULONG *count;
    char name[32];                      /* (it outlives the program) */
};

static struct Task *volatile dspidle_task;
static volatile int dspidle_quit;

static void dspidle_entry(void)
{
    while (!dspidle_quit) Wait(SIGBREAKF_CTRL_C);
    Forbid();
    dspidle_task = NULL;                /* (Forbid holds until it is gone) */
}

static volatile ULONG *dspidle_counter(int make)
{
    struct DspIdleShare *s;
    volatile ULONG *c = NULL;
    Forbid();
    s = (struct DspIdleShare *)FindSemaphore((STRPTR)DSPIDLE_NAME);
    if (!s && make && (s = AllocMem(sizeof(*s), MEMF_PUBLIC | MEMF_CLEAR)) != NULL) {
        s->count = AllocMem(8, MEMF_CHIP | MEMF_PUBLIC | MEMF_CLEAR);
        if (!s->count) { FreeMem(s, sizeof(*s)); s = NULL; }
        else {
            strcpy(s->name, DSPIDLE_NAME);
            InitSemaphore(&s->sem);
            s->sem.ss_Link.ln_Name = s->name;
            AddSemaphore(&s->sem);
        }
    }
    if (s) c = s->count;
    Permit();
    return c;
}

/* offers the counter to the device, unless somebody does already */
static void dspidle_offer(void)
{
    struct Process *p;
    volatile ULONG *c;
    if (dspidle_task || FindTask((STRPTR)"DSPmeter")) return;
    c = dspidle_counter(1);
    if (!c) return;
    dspidle_quit = 0;
    Forbid();
    p = CreateNewProcTags(NP_Entry, (ULONG)dspidle_entry, NP_Name, (ULONG)"DSPmeter",
                          NP_Priority, -1, NP_StackSize, 4096, TAG_DONE);
    if (p) {
        p->pr_Task.tc_UserData = (APTR)c;
        dspidle_task = &p->pr_Task;
    }
    Permit();
}

static void dspidle_withdraw(void)
{
    if (!dspidle_task) return;
    dspidle_quit = 1;
    Forbid();
    if (dspidle_task) Signal(dspidle_task, SIGBREAKF_CTRL_C);
    Permit();
    while (dspidle_task) Delay(1);
}
#endif
#endif
