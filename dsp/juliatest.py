#!/usr/bin/env python3
"""Runs DSP Fractal's DSP program in d32sim, every formula with c fixed and
with c the point, and compares each point with the same sum done in Python.
Usage: juliatest.py <workdir> "<vamos command>" """
import math, os, re, struct, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
os.chdir(sys.argv[1])
V = sys.argv[2].split()
nm = subprocess.run(V + ["dsp:bin/d32nm", "juliasim.x"], capture_output=True, text=True).stdout
sym = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"^(\w+)\s*\|0x([0-9a-f]+)\|", nm, re.M)}
DI, DO, OUT = sym["data_input"], sym["data_output"], 0x120000
W, H, TURNS = 24, 5, 24
KINDS = "quad tricorn ship celtic buffalo heart perpship cubic quartic quintic phoenix barnsley1 barnsley2 newton".split()
f2i = lambda f: struct.unpack(">I", struct.pack(">f", f))[0]
i2f = lambda i: struct.unpack(">f", struct.pack(">I", i))[0]
ROOTS = [1, complex(-.5, math.sqrt(.75)), complex(-.5, -math.sqrt(.75))]


def step(kind, z, c, zp):
    x, y = z.real, z.imag
    if kind == "tricorn": return z.conjugate() ** 2 + c
    if kind == "ship": return complex(x * x - y * y, abs(2 * x * y)) + c
    if kind == "celtic": return complex(abs(x * x - y * y), 2 * x * y) + c
    if kind == "buffalo": return complex(abs(x * x - y * y), abs(2 * x * y)) + c
    if kind == "heart": return complex(x * x - y * y, -2 * abs(x) * y) + c
    if kind == "perpship": return complex(x * x - y * y, -2 * x * abs(y)) + c
    if kind == "cubic": return z * z * z + c
    if kind == "quartic": return z ** 4 + c
    if kind == "quintic": return z ** 5 + c
    if kind == "phoenix": return z * z + c.real + c.imag * zp
    if kind == "barnsley1": return (z - 1 if x >= 0 else z + 1) * c
    if kind == "barnsley2": return (z - 1 if x * c.imag + y * c.real >= 0 else z + 1) * c


def point(kind, z, c):
    """turns until it left (-1: never) and |z|^2; near: a hair would change that"""
    zp, near = 0, False
    for k in range(TURNS):
        if kind == "newton":
            if abs(z) < 1e-9: return -1, 0, True
            d = (1 / (z * z) - z) / 3 + c
            z += d
            m = abs(d) ** 2
            near |= abs(m / 0.001 - 1) < 0.05
            if m < 0.001: return k, m * (2.0 ** 100 if z.imag > .4 else 2.0 ** -100 if z.imag < -.4 else 1), near
            continue
        m = abs(z) ** 2
        near |= abs(m / 16 - 1) < 0.002
        if m >= 16: return k, m, near
        if kind == "quad": z = (z * z + c) ** 2 + c
        else: z, zp = step(kind, z, c, zp), z
        if kind[0] == "b": near |= abs(z.real) < 1e-4 or abs(z.real * c.imag + z.imag * c.real) < 1e-4
    return -1, 0, near


C = dict(quad=(-0.7269, 0.1889), tricorn=(0.4, 0.5), ship=(-0.6, -0.5), celtic=(-0.6, 0.5), buffalo=(-0.5, 0.4), heart=(-0.6, 0.5),
         perpship=(-0.8, 0.3), cubic=(0.45, 0.55), quartic=(0.55, 0.5), quintic=(0.6, 0.45), phoenix=(0.5667, -0.5),
         barnsley1=(-1.08, -0.21), barnsley2=(1.02, 1.18), newton=(0.02, 0.01))
total = wrong = 0
for n, kind in enumerate(KINDS):
    for mode in (0, 1):
        if mode and kind in ("phoenix", "newton"): continue
        cx, cy = C[kind]
        d, a = 0.11, 0.3
        dxx, dxy, dyx, dyy = [i2f(f2i(v)) for v in (d * math.cos(a), d * math.sin(a), -d * 1.7 * math.sin(a), d * 1.7 * math.cos(a))]
        x0 = i2f(f2i(-(W + 1) / 2 * dxx - (H - 1) / 2 * dyx - 0.13))
        y0 = i2f(f2i(-(W + 1) / 2 * dxy - (H - 1) / 2 * dyy + 0.09))
        job = [9, W - 2, H - 2, TURNS - 2] + [f2i(v) for v in (cx, cy, x0, y0, dxx, dxy, dyx, dyy)] + [W - 1, n * 2 + mode, OUT]
        cmds = ["mem[0x%x] = 0x%x" % (DI + 4 * i, v) for i, v in enumerate(job)] + ["step 140000"]
        size = H * (W + W // 2)
        cmds += ["mem[0x%x]" % (DO + 4 * k) for k in range(2)] + ["mem[0x%x]" % (OUT + 4 * k) for k in range(size)] + ["quit"]
        r = subprocess.run(V + ["dsp:bin/d32sim", "-r", "juliasim.x"], input="\n".join(cmds) + "\n", capture_output=True, text=True,
                           timeout=1200)
        mem = {int(m.group(1), 16): int(m.group(2), 16) for m in re.finditer(r"mem\[0x([0-9a-f]+) ?\] = 0x([0-9a-f]+)", r.stdout)}
        bad = inside = skipped = 0
        for j in range(H):
            base = OUT + j * (W + W // 2) * 4
            for i in range(W):
                m = mem.get(base + 4 * i, 0)
                c = mem.get(base + 4 * W + (i // 2) * 4, 0)
                c = (c >> 16 if i % 2 == 0 else c) & 0xffff
                z = complex(x0 + (i + 1) * dxx + j * dyx, y0 + (i + 1) * dxy + j * dyy)
                k, want, near = point(kind, z, z if mode else complex(cx, cy))
                if k == TURNS - 1: k = -1           # out with the last turn: the count says "never"
                got = -1 if c & 0x8000 else TURNS - 2 - c
                inside += k < 0
                ok = got == k and (k < 0 or abs(i2f(m) - want) <= (0.03 if k < 5 else 0.1) * abs(want) or
                                   (kind == "newton" and abs(math.log2(max(i2f(m), 1e-45) / want)) < 12))
                if not ok and (near or (k > 14 and got > 10)): skipped += 1; continue    # chaos: rounding decides
                if not ok:
                    bad += 1
                    if bad < 4: print("  %s %d: point %d,%d: DSP turn %d, %.4g, should be %d, %.4g" % (kind, mode, i, j, got, i2f(m), k, want))
        done = mem.get(DO + 4) == 9
        bad += not done or skipped > 12
        print("%-10s %s: %d points, %d inside, %d wrong, %d at the edge%s" % (kind, "c = point" if mode else "c fixed  ", W * H, inside, bad,
              skipped, "" if done else "  NOT DONE"), flush=True)
        total += W * H
        wrong += bad
print("DSP Fractal: %d points, %d wrong" % (total, wrong))
sys.exit(1 if wrong else 0)
