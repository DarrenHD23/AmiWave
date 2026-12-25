#!/usr/bin/env python3
"""Runs the simulator build of the DSP MP3 synthesis in d32sim on two
jobs (two channels x 36 slots, then the first 18 slots again, so the
history has to carry over between jobs) and compares the 16-bit output with
the synthesis model measured from libmad (tools/synthwin.txt).
Usage: mp3test.py <workdir> "<vamos command>" <root>"""
import subprocess, math, re, os, sys
import numpy as np

os.chdir(sys.argv[1])
V = sys.argv[2].split()
ROOT = sys.argv[3]
nm = subprocess.run(V + ["dsp:bin/d32nm", "mp3sim.x"], capture_output=True, text=True).stdout
sym = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"^(\w+)\s*\|0x([0-9a-f]+)\|", nm, re.M)}
JOB, DO, SIN, SOUT, SH = sym["job"], sym["status"], sym["sim_in"], sym["sim_out"], sym["sim_hist"]

W = np.loadtxt(os.path.join(ROOT, "tools", "synthwin.txt"))
NS, NCH = 36, 2
rng = np.random.default_rng(3)
# a loud, music-like mix: low subbands strong, some clipping on purpose in ch 1
S = np.zeros((NCH, NS, 32), dtype=np.int64)
for ch in range(NCH):
    amp = (1 << 26) * (1.6 if ch else 0.5)
    for k in range(32):
        S[ch, :, k] = (amp / (1 + k) * np.sin(0.37 * np.arange(NS) * (k + 1) + ch) + rng.normal(0, amp / 200, NS)).astype(np.int64)

C = np.array([[math.cos((2 * k + 1) * i * math.pi / 64) for k in range(32)] for i in range(32)])
def idx(s, j):
    if s % 2: return abs(j - 16)
    return 16 + j if j < 16 else (None if j == 16 else 48 - j)
NS2 = 18                        # the second job
NT = NS + NS2
ref = np.zeros((NCH, NT * 32))
for ch in range(NCH):
    X = [C @ (S[ch, t % NS] / 2.0 ** 28) for t in range(NT)]
    for t in range(NT):
        for j in range(32):
            acc = 0.0
            for s in range(16):
                if t - s < 0: continue
                m = idx(s, j)
                if m is not None: acc += W[j, s] * X[t - s][m]
            ref[ch, t * 32 + j] = acc * 32768
ref = np.clip(np.round(ref), -32768, 32767)

cmds = []
def setm(a, v): cmds.append("mem[0x%x] = 0x%x" % (a, int(v) & 0xffffffff))
OUT2 = SOUT + 36 * 32 * 2 * 2
for i, v in enumerate([2, 0, SH, NCH, NS, SIN, SOUT, NCH, NS2, SIN, OUT2]): setm(JOB + 4 * i, v)
for ch in range(NCH):
    for t in range(NS):
        for k in range(32): setm(SIN + ((ch * 36 + t) * 32 + k) * 4, S[ch, t, k])
cmds.append("step 900000")
cmds += ["mem[0x%x]" % (JOB + 4 * k) for k in range(2)] + ["mem[0x%x]" % DO]
cmds += ["mem[0x%x]" % (SOUT + 4 * k) for k in range(2 * NCH * 36 * 16)]
cmds.append("quit")
r = subprocess.run(V + ["dsp:bin/d32sim", "-r", "mp3sim.x"], input="\n".join(cmds) + "\n",
                   capture_output=True, text=True, timeout=3000)
d = {int(m.group(1), 16): int(m.group(2), 16) for m in re.finditer(r"mem\[0x([0-9a-f]+) ?\] = 0x([0-9a-f]+)", r.stdout)}
got = np.zeros((NCH, NT * 32))
for job, (base, ns, t0) in enumerate(((SOUT, NS, 0), (OUT2, NS2, NS))):
    for ch in range(NCH):
        for n in range(ns * 16):
            w = d.get(base + (ch * 36 * 16 + n) * 4, 0)
            for h, v in enumerate((w >> 16, w & 0xffff)):
                got[ch, t0 * 32 + n * 2 + h] = v - 65536 if v & 0x8000 else v
diff = np.abs(got - ref)
print("jobs done %s, status %#x" % (d.get(JOB + 4), d.get(DO, 0)))
print("max |dsp - model| %d, mean %.4f, clipped samples %d, peak %d" %
      (diff.max(), diff.mean(), int((np.abs(ref) >= 32767).sum()), int(np.abs(ref).max())))
print("nonzero samples %d of %d; ch1 slot 20:" % (int((got != 0).sum()), got.size), got[1, 640:646].astype(int), ref[1, 640:646].astype(int))
print("second job, ch0 slot 40:", got[0, 1280:1286].astype(int), ref[0, 1280:1286].astype(int))
ok = d.get(JOB + 4) == 2 and d.get(DO) != 0x80000000 and diff.max() <= 1
sys.exit(0 if ok else 1)
