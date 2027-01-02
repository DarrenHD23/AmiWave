#!/usr/bin/env python3
"""Runs DSP Galaxy's DSP program in d32sim and compares every star, where it
goes and where it is in the window, with the same step done in Python.
Usage: galaxytest.py <workdir> "<vamos command>" """
import math, os, random, re, struct, subprocess, sys

os.chdir(sys.argv[1])
V = sys.argv[2].split()
nm = subprocess.run(V + ["dsp:bin/d32nm", "galaxysim.x"], capture_output=True, text=True).stdout
sym = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"^(\w+)\s*\|0x([0-9a-f]+)\|", nm, re.M)}
DI, DO, STATE, MASS, OUT = sym["data_input"], sym["data_output"], 0x120000, 0x128000, 0x130000
f2i = lambda f: struct.unpack(">I", struct.pack(">f", f))[0]
i2f = lambda i: struct.unpack(">f", struct.pack(">I", i))[0]
s16 = lambda v: v - 65536 if v & 0x8000 else v
clip = lambda v: max(-32768, min(32767, v))
bad = total = 0


def same(what, got, want, tol):
    global bad, total
    total += 1
    if not abs(got - want) <= tol:
        bad += 1
        if bad < 12: print("  %s: %.7g, should be %.7g" % (what, got, want))


worst = 0
# sources in a batch, batches, blocks of 16 stars
for n, nb, blocks in ((2, 1, 1), (4, 1, 2), (6, 3, 1), (48, 1, 1), (48, 4, 1)):
    rnd = random.Random(n * 100 + nb)
    S, N = n * nb, blocks * 16
    count = max(S, N)
    star = [[i2f(f2i(rnd.uniform(-1.5, 1.5) * (.02 if i % 5 == 3 and k < 3 else 1))) for k in range(6)] for i in range(count)]
    mass = [i2f(f2i(rnd.choice([0, .0003, .01, .05]) * rnd.random())) for i in range(S)]
    eps2, dt, foc, cx, cy, vk = [i2f(f2i(v)) for v in (.0025, .02, 2000.0, 1152.0, 800.0, 900.0)]
    a, b = .7, .4
    mat = [i2f(f2i(v)) for v in (math.cos(a), math.sin(a), 0, .1, -math.sin(a) * math.cos(b), math.cos(a) * math.cos(b), math.sin(b), -.05,
                                 math.sin(a) * math.sin(b), -math.cos(a) * math.sin(b), math.cos(b), 3.5)]
    job = [7, n, nb - 2, blocks - 2, STATE, OUT, STATE, MASS] + [f2i(v) for v in [eps2, dt] + mat + [foc, cx, cy, vk]]
    cmds = ["mem[0x%x] = 0x%x" % (DI + 4 * i, v & 0xffffffff) for i, v in enumerate(job)]
    cmds += ["mem[0x%x] = 0x%x" % (STATE + 24 * i + 4 * k, f2i(star[i][k])) for i in range(count) for k in range(6)]
    cmds += ["mem[0x%x] = 0x%x" % (MASS + 4 * i, f2i(m)) for i, m in enumerate(mass)]
    cmds += ["step %d" % (3000 + 8 * count + N * (400 + nb * (120 + 21 * n)))]
    cmds += ["mem[0x%x]" % (DO + 4 * k) for k in range(2)] + ["mem[0x%x]" % (DI + 4 * k) for k in (4, 5)]
    cmds += ["mem[0x%x]" % (STATE + 4 * k) for k in range(6 * N)] + ["mem[0x%x]" % (OUT + 4 * k) for k in range(2 * N)] + ["quit"]
    r = subprocess.run(V + ["dsp:bin/d32sim", "-r", "galaxysim.x"], input="\n".join(cmds) + "\n", capture_output=True, text=True, timeout=1200)
    mem = {int(m.group(1), 16): int(m.group(2), 16) for m in re.finditer(r"mem\[0x([0-9a-f]+) ?\] = 0x([0-9a-f]+)", r.stdout)}
    before = bad
    if (mem.get(DO), mem.get(DO + 4)) != (3, 7) or mem.get(DI + 16) != STATE + 24 * N or mem.get(DI + 20) != OUT + 8 * N:
        print("  not done: status %s, job %s, %s %s" % tuple(mem.get(q) for q in (DO, DO + 4, DI + 16, DI + 20)))
        bad += 1
    for i in range(N):
        x, v = star[i][:3], star[i][3:]
        pull, size = [0, 0, 0], 0
        for j in range(S):
            d = [star[j][k] - x[k] for k in range(3)]
            r2 = eps2 + sum(q * q for q in d)
            f = mass[j] / 1.5 / r2 ** 1.5
            pull = [pull[k] + f * d[k] for k in range(3)]
            size += f * math.sqrt(r2)
        got = [i2f(mem.get(STATE + 24 * i + 4 * k, 0)) for k in range(6)]
        for k in range(3):
            w = v[k] + pull[k]
            same("star %d speed %d" % (i, k), got[3 + k], w, .0105 * size + 2e-6)
            if size: worst = max(worst, abs(got[3 + k] - w) / size)
            same("star %d place %d" % (i, k), got[k], x[k] + got[3 + k] * dt, 1e-6)
        p = [sum(mat[4 * r + k] * got[k] for k in range(3)) + mat[4 * r + 3] for r in range(3)]
        w = foc / p[2]
        o = [mem.get(OUT + 8 * i, 0), mem.get(OUT + 8 * i + 4, 0)]
        same("star %d across" % i, s16(o[0] >> 16), clip(cx + p[0] * w), .6)
        same("star %d down" % i, s16(o[0] & 65535), clip(cy + p[1] * w), .6)
        same("star %d near" % i, s16(o[1] >> 16), clip(w), .6)
        same("star %d fast" % i, s16(o[1] & 65535), clip(vk * sum(q * q for q in got[3:])), .7)
    print("%d x %d sources, %d stars: %d wrong" % (nb, n, N, bad - before), flush=True)
print("DSP Galaxy: %d numbers, %d wrong; the pull is right within %.2f %%" % (total, bad, worst * 100))
sys.exit(1 if bad else 0)
