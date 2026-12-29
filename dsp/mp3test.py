#!/usr/bin/env python3
"""Runs the simulator build of the DSP MP3 synthesis in d32sim on three
jobs (two channels x 36 slots split over two buffers, the first 18 slots again, then
channel 0 alone, so the
history has to carry over between jobs) and compares the 16-bit output with
the synthesis model measured from libmad (tools/synthwin.txt).
Usage: mp3test.py <workdir> "<vamos command>" <root>"""
import subprocess, math, re, os, sys
import numpy as np

os.chdir(sys.argv[1])
V = sys.argv[2].split()
ROOT = sys.argv[3]
HALF = os.environ.get("AW_HALF") == "1"     # AmiWaveMP3h.dsp: the even outputs only
SPS = 16 if HALF else 32
SIMX = "mp3simh.x" if HALF else "mp3sim.x"
nm = subprocess.run(V + ["dsp:bin/d32nm", SIMX], capture_output=True, text=True).stdout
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

if HALF: S[:, :, 16:] = 0         # the half module reads subbands 0-15 only
C = np.array([[math.cos((2 * k + 1) * i * math.pi / 64) for k in range(32)] for i in range(32)])
def idx(s, j):
    if s % 2: return abs(j - 16)
    return 16 + j if j < 16 else (None if j == 16 else 48 - j)
NS2 = 18                        # the second job (stereo), then a third (mono, channel 0)
NT = NS + NS2
NT0 = NT + NS2
ref = np.zeros((NCH, NT0 * 32))
for ch in range(NCH):
    nt = NT0 if ch == 0 else NT
    X = [C @ (S[ch, (t % NS) if t < NT else t - NT] / 2.0 ** 28) for t in range(nt)]
    for t in range(nt):
        for j in range(32):
            acc = 0.0
            for s in range(16):
                if t - s < 0: continue
                m = idx(s, j)
                if m is not None: acc += W[j, s] * X[t - s][m]
            ref[ch, t * 32 + j] = acc * 32768
ref = np.clip(np.round(ref), -32768, 32767)
if HALF: ref = ref[:, ::2]

cmds = []
def setm(a, v): cmds.append("mem[0x%x] = 0x%x" % (a, int(v) & 0xffffffff))
N1 = 20                         # job 1 splits: slots 20.. go to out2
O1, O1B, O2, O3 = SOUT, SOUT + 0x2000, SOUT + 0x4000, SOUT + 0x6000
jobs = [[NCH, NS, SIN, O1, N1, O1B, 0, 0], [NCH, NS2, SIN, O2, NS2, 0, 0, 0], [1, NS2, SIN, O3, NS2, 0, 0, 0]]
for i, v in enumerate([3, 0, SH] + sum(jobs, [])): setm(JOB + 4 * i, v)
for ch in range(NCH):
    for t in range(NS):
        for k in range(32): setm(SIN + ((ch * 36 + t) * 32 + k) * 4, S[ch, t, k])
cmds.append("step %d" % int(os.environ.get("AW_STEP", "1500000")))
cmds += ["mem[0x%x]" % (JOB + 4 * k) for k in range(2)] + ["mem[0x%x]" % DO]
# (frame index t*32.., address) for every output frame
where = []
for f in range(NS * SPS): where.append((f, (O1 + 4 * f) if f < N1 * SPS else (O1B + 4 * (f - N1 * SPS)), False))
for f in range(NS2 * SPS): where.append((NS * SPS + f, O2 + 4 * f, False))
for f in range(NS2 * SPS): where.append((NT * SPS + f, O3 + 4 * f, True))
cmds += ["mem[0x%x]" % a for _, a, _ in where]
cmds.append("quit")
r = subprocess.run(V + ["dsp:bin/d32sim", "-r", SIMX], input="\n".join(cmds) + "\n",
                   capture_output=True, text=True, timeout=3000)
d = {int(m.group(1), 16): int(m.group(2), 16) for m in re.finditer(r"mem\[0x([0-9a-f]+) ?\] = 0x([0-9a-f]+)", r.stdout)}
sx = lambda v: v - 65536 if v & 0x8000 else v
got = np.zeros((NCH, NT0 * SPS)); mono = []
for f, a, m in where:
    w = d.get(a, 0)
    got[0, f] = sx(w >> 16)
    if m: mono.append(sx(w & 0xffff) == sx(w >> 16))
    else: got[1, f] = sx(w & 0xffff)
ref[1, NT * SPS:] = 0
diff = np.abs(got - ref)
dd = np.argwhere(diff > 1); print("bad", len(dd), dd[:5].tolist(), dd[-3:].tolist())
print("mono L == R: %s" % all(mono))
print("jobs done %s, status %#x" % (d.get(JOB + 4), d.get(DO, 0)))
print("max |dsp - model| %d, mean %.4f, clipped samples %d, peak %d" %
      (diff.max(), diff.mean(), int((np.abs(ref) >= 32767).sum()), int(np.abs(ref).max())))
q = 20 * SPS; q2 = 40 * SPS
print("%snonzero samples %d of %d; ch1 slot 20:" % ("half: " if HALF else "", int((got != 0).sum()), got.size), got[1, q:q + 6].astype(int), ref[1, q:q + 6].astype(int))
print("second job, ch0 slot 40:", got[0, q2:q2 + 6].astype(int), ref[0, q2:q2 + 6].astype(int))
ok = all(mono) and d.get(JOB + 4) == 3 and d.get(DO) != 0x80000000 and diff.max() <= 1
sys.exit(0 if ok else 1)
