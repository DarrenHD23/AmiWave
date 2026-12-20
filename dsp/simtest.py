#!/usr/bin/env python3
"""Runs the simulator build of the DSP analyser in d32sim and compares the
band powers with numpy. Usage: simtest.py <workdir> "<vamos command>" """
import subprocess, math, struct, re, os, sys
import numpy as np

os.chdir(sys.argv[1])
V = sys.argv[2].split()
nm = subprocess.run(V + ["dsp:bin/d32nm", "vissim.x"], capture_output=True, text=True).stdout
sym = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"^(\w+)\s*\|0x([0-9a-f]+)\|", nm, re.M)}
DI, DO = sym["data_input"], sym["data_output"]
N, DATA = 256, 0xE000 + 0x1800

rng = np.random.default_rng(1)
samples = [int(9000 * math.sin(2 * math.pi * 20 * i / N) + 3000 * math.cos(2 * math.pi * 50.5 * i / N)
               + rng.integers(-300, 300)) for i in range(N)]
edges = [1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 80, 100]
nb = len(edges) - 1

cmds = []
def setm(a, v):
    cmds.append("mem[0x%x] = 0x%x" % (a, v & 0xffffffff))
setm(DI, 7)
setm(DI + 4, nb)
for b in range(nb):
    setm(DI + 8 + b * 8, DATA + edges[b] * 8)
    setm(DI + 12 + b * 8, edges[b + 1] - edges[b] - 1)
for i, s in enumerate(samples):
    setm(DI + 8 + 64 * 8 + i * 4, s)
cmds.append("step 40000")
cmds += ["mem[0x%x]" % (DO + 4 * k) for k in range(2 + nb)]
cmds.append("quit")
r = subprocess.run(V + ["dsp:bin/d32sim", "-r", "vissim.x"], input="\n".join(cmds) + "\n",
                   capture_output=True, text=True, timeout=1200)
d = {int(m.group(1), 16): int(m.group(2), 16)
     for m in re.finditer(r"mem\[0x([0-9a-f]+) ?\] = 0x([0-9a-f]+)", r.stdout)}

w = 0.5 * (1 - np.cos(2 * np.pi * np.arange(N) / (N - 1)))
p = np.abs(np.fft.fft(np.array(samples) * w)) ** 2
ok = d.get(DO) == 3 and d.get(DO + 4) == 7
for b in range(nb):
    ref = p[edges[b]:edges[b + 1]].sum()
    got = struct.unpack(">f", struct.pack(">I", d.get(DO + 8 + 4 * b, 0)))[0]
    ratio = got / ref
    print("band %2d bins %3d-%3d  dsp %.5g  numpy %.5g  ratio %.4f" % (b, edges[b], edges[b + 1] - 1, got, ref, ratio))
    if not 0.98 < ratio < 1.02:
        ok = False
print("status %s seq %s" % (hex(d.get(DO, 0)), d.get(DO + 4)))
sys.exit(0 if ok else 1)
