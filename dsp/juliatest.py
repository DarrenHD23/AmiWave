#!/usr/bin/env python3
"""Runs DSP Fractal's DSP program in d32sim and compares every point with the
same sum done in Python; also counts its instructions a frame.
Usage: juliatest.py <workdir> "<vamos command>" """
import math, os, re, struct, subprocess, sys

os.chdir(sys.argv[1])
V = sys.argv[2].split()
nm = subprocess.run(V + ["dsp:bin/d32nm", "juliasim.x"], capture_output=True, text=True).stdout
sym = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"^(\w+)\s*\|0x([0-9a-f]+)\|", nm, re.M)}
DI, DO, OUT = sym["data_input"], sym["data_output"], 0x120000
W, H, TURNS = 32, 6, 24
f2i = lambda f: struct.unpack(">I", struct.pack(">f", f))[0]
i2f = lambda i: struct.unpack(">f", struct.pack(">I", i))[0]
f32 = lambda f: i2f(f2i(f))

cx, cy, d, a = -0.7269, 0.1889, 0.085, 0.3
dxx, dxy, dyx, dyy = d * math.cos(a), d * math.sin(a), -d * math.sin(a), d * math.cos(a)
x0 = -(W - 1) / 2 * dxx - (2 * H - 1) / 2 * dyx - dxx
y0 = -(W - 1) / 2 * dxy - (2 * H - 1) / 2 * dyy - dxy
job = [9, W - 2, H - 2, TURNS - 2] + [f2i(v) for v in (cx, cy, x0, y0, dxx, dxy, dyx, dyy)] + [W - 1, OUT]


def point(i, j):
    x, y = x0 + (i + 1) * dxx + j * dyx, y0 + (i + 1) * dxy + j * dyy
    for k in range(TURNS):
        m = x * x + y * y
        if m >= 16: return k, m
        for _ in range(2): x, y = x * x - y * y + cx, 2 * x * y + cy
    return -1, 0


cmds = ["mem[0x%x] = 0x%x" % (DI + 4 * i, v) for i, v in enumerate(job)]
steps = 60000
cmds.append("step %d" % steps)
n = H * (W + W // 2)
cmds += ["mem[0x%x]" % (DO + 4 * k) for k in range(2)] + ["mem[0x%x]" % (OUT + 4 * k) for k in range(n)] + ["quit"]
r = subprocess.run(V + ["dsp:bin/d32sim", "-r", "juliasim.x"], input="\n".join(cmds) + "\n", capture_output=True, text=True,
                   timeout=1200)
mem = {int(m.group(1), 16): int(m.group(2), 16)
       for m in re.finditer(r"mem\[0x([0-9a-f]+) ?\] = 0x([0-9a-f]+)", r.stdout)}
bad, inside, work = 0, 0, 0
for j in range(H):
    base = OUT + j * (W + W // 2) * 4
    for i in range(W):
        m = mem.get(base + 4 * i, 0)
        c = mem.get(base + 4 * W + (i // 2) * 4, 0)
        c = (c >> 16 if i % 2 == 0 else c) & 0xffff
        k, want = point(i, j)
        work += 8 + 12 * (k if k >= 0 else TURNS) + 7
        got = -1 if c & 0x8000 else TURNS - 2 - c
        if k < 0:
            inside += 1
            ok = got == -1
        else:
            ok = got == k and abs(i2f(m) - want) <= 0.02 * want
        if not ok:
            bad += 1
            if bad < 8: print("point %d,%d: DSP turn %d |z|^2 %.4g, should be %d %.4g" % (i, j, got, i2f(m), k, want))
print("DSP Fractal: %d points, %d inside, %d wrong; status %s job %s" % (W * H, inside, bad, mem.get(DO), mem.get(DO + 4)))
if mem.get(DO) is None: print(r.stdout[-1500:], r.stderr[-500:])
sys.exit(1 if bad or inside == 0 or inside == W * H else 0)
