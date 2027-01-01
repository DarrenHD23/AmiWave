#!/usr/bin/env python3
"""
AmiWave - DSP Fractal's DSP3210 program (DSPFractal.dsp)

  gendspjulia.py [--sim]     writes the assembly source to stdout

Fractals, a grid of points at a time. The 68k gives a job (which formula, the
size, c, where the first point is, the steps from point to point and from line
to line) and triggers interrupt 1; the DSP works it out line by line in its
on-chip RAM and hands every line to the 68k as it is done. Each formula can be
worked out with c fixed (a Julia set) or with c the point itself (its
Mandelbrot set).

z*z + c is written out by hand: two steps in 12 instructions with one test,
the pipeline full all the time. The others are given as plain operations in
KERNELS, and schedule() finds an order that keeps the DSP's rules: an
accumulator can be multiplied 3 instructions after it is set (added at once,
but the second of two numbers added counts as multiplied by 1),
memory read 4 after it is written, and a conditional branch tests the DA
instruction 4 before it. dsp/juliatest.py checks them all in the simulator.

As everywhere in AmiWave, code in on-chip RAM never touches host memory: the
routines that do live in host memory (dsp/hostcheck.py checks it).
"""
import sys

SIM = "--sim" in sys.argv
BASE = 0x0000e000 if SIM else 0x5003e000
RAM0 = BASE + 0x1000
JOB = RAM0                      # the job, as the 68k wrote it
MAGS = RAM0 + 0x100             # a line: |z|^2 where it left (IEEE floats), up to 160
COUNTS = RAM0 + 0x400           # and how many turns were left (shorts); negative: never left
NJOB = 14
# the sums' constants and the current point: in the other bank of on-chip RAM
# than the code, so reading them never holds up the next instruction
CONSTS = [("k_sixteen", "16.0"), ("k_two", "2.0"), ("k_third", "0.33333333"), ("k_eps", "0.001"), ("k_one", "1.0"),
          ("k_minus", "-1.0"), ("k_zero", "0.0"), ("k_big", "1.2676506e30"), ("k_small", "7.8886091e-31"),
          ("k_half", "0.4")]
FLOATS = {n: "0x%08x" % (RAM0 + 0x80 + 4 * i) for i, n in enumerate(
    ["k_cx", "k_cy", "k_x", "k_y", "k_dxx", "k_dxy", "k_dyx", "k_dyy", "p_x", "p_y", "t_1", "t_2"] + [c[0] for c in CONSTS])}

# ---- the formulas -----------------------------------------------------
# a0 = x, a1 = y. An operation: (what it sets, its text, the accumulators it
# adds, those it multiplies). M marks the one whose sign ends the point.
# CX CY: c; S: r7; A B: r9 r12 (constants); T U: r13 r14 (memory)
import re
PTR = {"CX": "*r5", "CY": "*r6", "S": "*r7", "A": "*r9", "B": "*r12", "T": "*r13", "U": "*r14"}


def op(text):
    """parses "T = a3 = a0", "a2 = a2 + a1 . a1", "a3 = -a0 | a0 = ifagt(a3)" (glued: the second tests the first) """
    parts = []
    for t in text.split("|"):
        t = t.strip()
        mark = t.startswith("!")
        t = t.lstrip("! ")
        sides = [q.strip() for q in t.split("=")]
        rhs = sides[-1]
        wm = [q for q in sides[:-1] if q in ("T", "U")]
        wa = [q for q in sides[:-1] if q[0] == "a"][0]
        mul, add = [], rhs
        m = re.search(r"([\w]+) \. ([\w]+)", rhs)
        if m:
            mul = [m.group(1), m.group(2)]
            add = rhs[:m.start()] + rhs[m.end():]
        else:               # Y + X is Y + 1.0 * X: the second goes through the multiplier
            m = re.match(r"-?(\w+) [+-] (\w+)$", rhs)
            if m:
                add = m.group(1)
                mul = [m.group(2)]
        add = re.findall(r"\b(a[0-3]|T|U)\b", add)
        if "ifa" in rhs: add.append(wa)                # it may keep the old one
        txt = re.sub(r"\b(CX|CY|S|A|B|T|U)\b", lambda q: PTR[q.group(1)], t.replace(" . ", " * "))
        parts.append(dict(w=[wa] + wm, add=add, mul=mul, txt=txt, mark=mark))
    return parts


def schedule(ops, cond):
    """ops in program order -> lines of a loop: label "turn", exit to "gone" """
    ops = [op(o) for o in ops]
    mark = [i for i, o in enumerate(ops) if o[0]["mark"]][0]
    n = len(ops)

    def need(p, c):
        """how many slots after p's start c's may start; None: they don't touch"""
        best = None
        for i, a in enumerate(p):
            for j, b in enumerate(c):
                for w in a["w"]:
                    lat = None
                    if w in b["mul"]: lat = 4 if w in "TU" else 3
                    elif w in b["add"]: lat = 4 if w in "TU" else 1
                    elif w in b["w"]: lat = 1
                    if lat is not None: best = max(best or -9, lat + i - j)
                if any(r in b["w"] for r in a["mul"] + a["add"]): best = max(best or -9, 1 + i - j)
        return best
    prio = [0] * n
    for i in reversed(range(n)):
        for j in range(i + 1, n):
            d = need(ops[i], ops[j])
            if d is not None: prio[i] = max(prio[i], prio[j] + max(d, 1))
    best = None
    for tweak in range(400):
        import random
        rnd = random.Random(tweak)
        pr = [q + (rnd.random() * 4 if tweak else 0) for q in prio]
        slot, at, left = {}, {}, set(range(n))
        t = 0
        while left and t < 200:
            if t in slot: t += 1; continue
            ready = []
            for j in left:
                if any(i in left and need(ops[i], ops[j]) is not None for i in range(j)): continue
                if any(need(ops[i], ops[j]) is not None and at[i] + need(ops[i], ops[j]) > t for i in range(j) if i in at): continue
                if any(t + k in slot for k in range(len(ops[j]))): continue
                # the marked result stays until the branch has gone (and its delay slot)
                if j > mark and "a2" in [w for q in ops[j] for w in q["w"]] and (mark not in at or t <= at[mark] + 5): continue
                if len(ops[j]) > 1 and mark in at and at[mark] + 4 in (t, t + 1): continue
                ready.append(j)
            if ready:
                j = max(ready, key=lambda q: pr[q])
                if j == mark and t + 4 in slot: t += 1; continue
                at[j] = t
                left.discard(j)
                for k, q in enumerate(ops[j]): slot[t + k] = q["txt"]
                if j == mark: slot[t + 4] = "if(%s) pcgoto gone" % cond
            t += 1
        assert not left
        L = max(slot) + 1
        # round the loop: everything the next turn uses must have come through
        for i in range(n):
            for j in range(n):
                d = need(ops[i], ops[j])
                if d is not None: L = max(L, at[i] + d - at[j])
        L = max(L, at[mark] + 7)
        while L - 2 in slot or (L - 3 in slot and "pcgoto" in slot[L - 3]):
            # the loop's own branch goes one before the last; what is there moves behind it if it may
            L += 1
        if best is None or L < best[0]: best = (L, dict(slot))
    L, slot = best
    slot[L - 2] = "if(r11-- >= 0) pcgoto turn"
    return [slot.get(t, "nop") for t in range(L)]


SQUARE = ["a2 = -S + a0 . a0", "! a2 = a2 + a1 . a1"]
RE = ["a0 = CX + a0 . a0", "a0 = a0 - a1 . a1"]                 # x*x - y*y + cx (before y changes)
ABSX, ABSY = "a3 = -a0 | a0 = ifagt(a3)", "a3 = -a1 | a1 = ifagt(a3)"
KERNELS = [      # name, operations, r7 r9 r12 r13 r14, how a point ends
    ("quad", None, "k_sixteen", None),
    ("tricorn", SQUARE + ["a3 = a0 . a1"] + RE + ["a3 = a3 + a3", "a1 = CY - a3"], "k_sixteen", None),
    ("ship", SQUARE + ["a3 = a0 . a1"] + RE + ["a1 = a3 + a3", ABSY, "a1 = a1 + CY"], "k_sixteen", None),
    ("celtic", SQUARE + ["a3 = a0 . a1", "a0 = a0 . a0", "a0 = a0 - a1 . a1", "a1 = a3 + a3", "a1 = a1 + CY", ABSX,
                         "a0 = a0 + CX"], "k_sixteen", None),
    ("buffalo", SQUARE + ["a3 = a0 . a1", "a0 = a0 . a0", "a0 = a0 - a1 . a1", "a1 = a3 + a3", ABSY, "a1 = a1 + CY", ABSX,
                          "a0 = a0 + CX"], "k_sixteen", None),
    ("heart", [ABSX] + SQUARE + ["a3 = a0 . a1"] + RE + ["a3 = a3 + a3", "a1 = CY - a3"], "k_sixteen", None),
    ("perpship", [ABSY] + SQUARE + ["a3 = a0 . a1"] + RE + ["a3 = a3 + a3", "a1 = CY - a3"], "k_sixteen", None),
    # x*x - 3*y*y = m - (2*y)^2 = u and 3*x*x - y*y = u + 2*m, with m = |z|^2
    ("cubic", SQUARE + ["a3 = a1 + a1", "a2 = a2 + S", "a3 = a2 - a3 . a3", "a2 = a2 + a2", "a2 = a2 + a3",
                        "a0 = CX + a0 . a3", "a1 = CY + a1 . a2"], "k_sixteen", None),
    ("quartic", SQUARE + ["a3 = a0 . a1", "a0 = a0 . a0", "a0 = a0 - a1 . a1", "a1 = a3 + a3", "a3 = a0 . a1"] + RE +
     ["a3 = a3 + a3", "a1 = a3 + CY"], "k_sixteen", None),
    ("quintic", SQUARE + ["T = a3 = a0", "U = a3 = a1", "a3 = a0 . a1", "a0 = a0 . a0", "a0 = a0 - a1 . a1", "a1 = a3 + a3",
                          "a3 = a0 . a1", "a0 = a0 . a0", "a0 = a0 - a1 . a1", "a1 = a3 + a3", "a3 = a0 . T", "a3 = a3 - a1 . U",
                          "a1 = a1 . T", "a1 = a1 + a0 . U", "a0 = a3 + CX", "a1 = a1 + CY"], "k_sixteen", None),
    # z*z + cx + cy * (the z before)
    ("phoenix", SQUARE + ["a3 = a0 . a1", "a3 = a3 + a3", "a3 = a3 + CY . U", "a2 = CX + a0 . a0", "a2 = a2 - a1 . a1",
                          "a2 = a2 + CY . T", "T = a0 = a0", "U = a1 = a1", "a0 = a2", "a1 = a3"], "k_sixteen", "zero"),
    # (z - 1) * c, or (z + 1) * c where x < 0
    ("barnsley1", SQUARE + ["a3 = A", "a0 = a0 | a3 = ifalt(B)", "a0 = a0 - a3", "a3 = CX . a0", "a3 = a3 - CY . a1", "a1 = CX . a1",
                            "a1 = a1 + CY . a0", "a0 = a3"], "k_sixteen k_one k_minus", None),
    # ... or where x*cy + y*cx < 0
    ("barnsley2", SQUARE + ["a3 = A", "a2 = CY . a0", "a2 = a2 + CX . a1 | a3 = ifalt(B)", "a0 = a0 - a3", "a3 = CX . a0",
                            "a3 = a3 - CY . a1", "a1 = CX . a1", "a1 = a1 + CY . a0", "a0 = a3"], "k_sixteen k_one k_minus", None),
    # Newton's way to the roots of z*z*z = 1, c added each step:
    # z + ((1/(z*z) - z) / 3 + c); it ends when the step is short
    ("newton", ["T = a3 = a0", "U = a3 = a1", "a2 = a0 . a0", "a2 = a2 + a1 . a1", "a1 = a0 . a1", "a3 = seed(a2)"] +
     ["a0 = A - a2 . a3", "a3 = a3 . a0"] * 3 +
     ["a3 = a3 . a3", "a1 = a1 + a1", "a1 = -a1 . a3", "a0 = T . T", "a0 = a0 - U . U", "a0 = a0 . a3", "a0 = a0 - T",
      "a1 = a1 - U", "a0 = CX + a0 . B", "a1 = CY + a1 . B", "a2 = -S + a0 . a0", "! a2 = a2 + a1 . a1", "a0 = a0 + T",
      "a1 = a1 + U"], "k_eps k_two k_third", "root"),
]


def kernel(k):
    name, ops, consts, end = KERNELS[k]
    o = ["go_%s:" % name]
    for r, c in zip(("r7", "r9", "r12"), consts.split()): o.append("        %s = %s" % (r, FLOATS[c]))
    o += ["        r13 = %s" % FLOATS["t_1"], "        r14 = %s" % FLOATS["t_2"],
          "        r17 = AddressPR(turn_%s)" % name, "        pcgoto line", "        nop"]
    if ops is None:
        o.append("""
turn_quad:      // two steps a turn; a0 = x, a1 = y
        a2 = -*r7 + a0 * a0             // 4
quad_2:
        a3 = a1 + a1                    // 5  2y
        a2 = a2 + a1 * a1               // 6  |z|^2 - 16
        a0 = *r5 + a0 * a0              // 7  cx + x*x
        a1 = *r6 + a0 * a3              // 8  y' = cy + x*2y        (a0: still x)
        a0 = a0 - a1 * a1               // 9  x' = cx + x*x - y*y   (a1: still y)
        if(age) pcgoto gone_quad        // 10 slot 6's sign
        a3 = a1 + a1                    // 11 2y'
        a0 = *r5 + a0 * a0              // 0
        a0 = a0 - a1 * a1               // 1  x''
        a1 = *r6 + a0 * a3              // 2  y''                   (a0: still x')
        if(r11-- >= 0) pcgoto quad_2    // 3
        a2 = -*r7 + a0 * a0             // 4  x''*x'' - 16""")
        n = 12
    else:
        body = schedule(ops, "alt" if end == "root" else "age")
        n = len(body)
        o.append("turn_%s:" % name)
        o += ["        " + b.replace("pcgoto turn", "pcgoto turn_" + name).replace("pcgoto gone", "pcgoto gone_" + name) for b in body]
    o += ["        // never left: r11 is negative now", "gone_%s:" % name, "        a2 = a2 + *r7                   // |z|^2"]
    if end == "root":       # which root it is by y: |step|^2 times 1, 2^100 or 2^-100
        o += ["        r9 = %s" % FLOATS["k_half"], "        r12 = %s" % FLOATS["k_big"], "        nop",
              "        a0 = a2 * *r12", "        a3 = a1 - *r9", "        a2 = ifagt(a0)",
              "        r12 = %s" % FLOATS["k_small"], "        nop", "        a0 = a2 * *r12", "        a3 = -a1 - *r9",
              "        a2 = ifagt(a0)",
              "        r9 = %s" % FLOATS["k_two"], "        r12 = %s" % FLOATS["k_third"]]
    if end == "zero":
        o += ["        r9 = %s" % FLOATS["k_zero"], "        nop", "        *r13 = a3 = *r9", "        *r14 = a3 = *r9"]
    o += ["        *r1 = a0 = *r1 + *r3            // the next point", "        *r2 = a1 = *r2 + *r4",
          "        *r10++ = a2 = ieee(a2)", "        nop", "        *r8++ = (short)r11",
          "        if(r19-- >= 0) pcgoto turn_%s" % name, "        r11 = r16", "        pcgoto line_done", "        nop"]
    return n, "\n".join(o)


CODE = [kernel(k) for k in range(len(KERNELS))]
if "--sizes" in sys.argv:
    print(" ".join("%s:%d" % (k[0], c[0]) for k, c in zip(KERNELS, CODE)))
    sys.exit(0)

print("""/* AmiWave DSP Fractal - generated by tools/gendspjulia.py */
/* Do not edit: change the generator instead. */

#define AddressPR(LAB) pc + LAB - (.+8);

#define ST_BOOTED 0x00000001
#define ST_BUSY   0x00000002
#define ST_DONE   0x00000003
#define ST_DEAD   0x80000000

.align 4
.rsect "AMIWAVEVIS",TEXT

.global juliamain
juliamain:
        r3 = 0x%(BASE)08x                 // destination: on-chip RAM1
        sp = r3 + (stack - copy_start)
        r5 = r3 + (juliastart - copy_start)
        r2 = AddressPR(copy_start)
        r4 = AddressPR(copy_end)
        r4 = r4 - r2
        r4 = r4 >> 2
        r4 = r4 - 1
        r1 = copy_longs
        call r1 (r18)
        nop
        r22 = AddressPR(Vec_tab)
        goto r5
        nop

//*********************************************************************
// Routines that touch host memory. They stay in host memory (Chip RAM)
// and are called from the on-chip code.
//*********************************************************************

copy_longs:     // r2 = source, r3 = destination, r4 = count - 1
        do 0,r4
                a0 = (*r3++ = *r2++) * a0
        nop
        goto r18
        nop

write_status:   // r4 = status
        r3 = status
        *r3 = r4
        goto r18
        nop

write_seq:      // r4 = the job's number
        r3 = out_seq
        *r3 = r4
        goto r18
        nop

fetch_job:
        r1 = data_input
        r2 = 0x%(JOB)08x
        do 0,%(NJOBm1)d
                a0 = (*r2++ = *r1++) * a0
        3*nop
        goto r18
        nop

store_line:     // the line's |z|^2 (r4 + 1 longs) and counts (half as many) to
                // where out_ptr says, which moves on
        r3 = out_ptr
        r2 = *r3
        r1 = 0x%(MAGS)08x
        nop
        do 0,r4
                a0 = (*r2++ = *r1++) * a0
        r1 = 0x%(COUNTS)08x
        r4 = r4 >> 1
        nop
        do 0,r4
                a0 = (*r2++ = *r1++) * a0
        3*nop
        *r3 = r2
        goto r18
        nop

//*********************************************************************
// CPU <-> DSP exchange area (host memory)
//*********************************************************************

.global data_input
.global data_output
data_input:
in_seq:     long 0
in_points:  long 0      // points a line - 2
in_lines:   long 0      // lines - 2
in_turns:   long 0      // turns of the loop (2 steps each) - 2
in_cx:      long 0      // c (IEEE floats from here on)
in_cy:      long 0
in_x:       long 0      // the point before the first line's first one
in_y:       long 0
in_dxx:     long 0      // from point to point
in_dxy:     long 0
in_dyx:     long 0      // from line to line
in_dyy:     long 0
in_longs:   long 0      // points a line - 1
in_kind:    long 0      // which formula * 2, + 1: c is the point itself
out_ptr:    long 0      // where the lines go
data_output:
status:     long 0
out_seq:    long 0

Vec_tab:""" % dict(BASE=BASE, JOB=JOB, MAGS=MAGS, COUNTS=COUNTS, NJOBm1=NJOB - 1))
for i, what in enumerate(["reset", "bus err", "illegal instr", "reserved", "addr err", "DAU over/underflow", "NaN",
                          "reserved", "int 0", "timer", "reserved", "boot rom", "reserved", "reserved", "reserved", "int 1"]):
    print("        if(true) pcgoto %s  // %s\n        nop" % ("trap_int" if what.startswith("int") else "trap_unhandled", what))
print("""
trap_unhandled:
        r4 = (long)ST_DEAD
        r1 = write_status
        call r1 (r18)
        nop
        waiti
        pcgoto .
        nop

trap_int:       // int0 / int1: only wakes the base level from waiti
        3*nop
        ireturn
        nop

//#####################################################################
copy_start:     // from here on everything runs in on-chip RAM

juliastart:
        r1 = AddressPR(consts)
        r2 = %(k_sixteen)s
        nop
        do 0,%(NCONSTm1)d
                *r2++ = a0 = *r1++
        r4 = (ushort24)0x8000
        emr = (short)r4                 // enable DSP interrupt 1
        3*nop
        r4 = (long)ST_BOOTED
        r1 = write_status
        call r1 (r18)
        nop

frame:
        %(WAIT)s
        nop
        r1 = fetch_job
        call r1 (r18)
        nop
        r4 = (long)ST_BUSY
        r1 = write_status
        call r1 (r18)
        nop

        // the job's floats into the DSP's own format: cx cy x y dxx dxy dyx dyy
        r1 = 0x%(JOB)08x + 16
        r2 = %(k_cx)s
        nop
        do 0,7
                *r2++ = a0 = dsp(*r1++)
        3*nop
        r15 = 0x%(JOB)08x + 8
        nop
        r1 = 0x%(JOB)08x + 8
        r15 = *r1                       // lines - 2
        r1 = 0x%(JOB)08x + 12
        r16 = *r1                       // turns - 2
        r5 = %(k_cx)s
        r6 = %(k_cy)s
        r1 = 0x%(JOB)08x + 52
        r1 = *r1                        // the formula
        nop
        r2 = r1
        r2 = r2 & 1
        if(eq) pcgoto julia
        nop
        r5 = %(p_x)s             // c: the point
        r6 = %(p_y)s
julia:
        r1 = r1 >> 1
        r1 = r1 << 2
        r2 = AddressPR(entries)
        r1 = r1 + r2
        r1 = *r1
        r2 = AddressPR(copy_start)
        nop
        r1 = r1 + r2
        goto r1
        nop

line:
        r1 = 0x%(JOB)08x + 4
        r19 = *r1                       // points - 2
        r1 = %(k_x)s             // where the line starts; the next one's is put there
        r2 = %(k_y)s
        r3 = %(k_dyx)s
        r4 = %(k_dyy)s
        r8 = %(p_x)s
        r10 = %(p_y)s
        nop
        *r8 = a0 = *r1                  // (this line's)
        *r10 = a1 = *r2
        *r1 = a2 = *r1 + *r3
        *r2 = a3 = *r2 + *r4
        r1 = r8
        r2 = r10
        r3 = %(k_zero)s
        nop
        *r13 = a3 = *r3
        *r14 = a3 = *r3
        r3 = %(k_dxx)s
        r4 = %(k_dxy)s
        r10 = 0x%(MAGS)08x
        r8 = 0x%(COUNTS)08x
        r11 = r16
        *r1 = a0 = *r1 + *r3            // the first point
        *r2 = a1 = *r2 + *r4
        nop
        goto r17
        nop

line_done:
        r4 = 0x%(JOB)08x + 48
        r4 = *r4                        // points - 1
        3*nop
        r1 = store_line
        call r1 (r18)
        nop
        if(r15-- >= 0) pcgoto next_line
        nop

        r4 = 0x%(JOB)08x
        r4 = *r4
        r1 = write_seq
        call r1 (r18)
        nop
        r4 = (long)ST_DONE
        r1 = write_status
        call r1 (r18)
        nop
        pcgoto frame
        nop

next_line:      // with an accumulator's worth of time for the pointers
        pcgoto line
        nop

%(CODE)s

entries:
%(ENTRIES)s
consts:
%(CONSTS)s
stack_end:  31*long 0
stack:      long 0
copy_end:""" % dict(FLOATS, JOB=JOB, MAGS=MAGS, COUNTS=COUNTS, NCONSTm1=len(CONSTS) - 1,
                    CODE="\n\n".join(k[1] for k in CODE),
                    ENTRIES="\n".join("        long go_%s - copy_start" % k[0] for k in KERNELS),
                    CONSTS="\n".join("        float %s" % c[1] for c in CONSTS),
                    WAIT="nop                             // (simulator: no waiting)" if SIM
                    else "waiti                           // the 68k wakes us with int 1"))
