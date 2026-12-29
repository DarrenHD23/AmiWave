#!/usr/bin/env python3
"""Runs phase A of the DSP MP3 module (alias reduction, IMDCT, overlap,
frequency inversion) followed by its synthesis in d32sim, on four frames
of requantized lines with long, start, short, stop and mixed blocks, and
compares the 16-bit output with a model: libmad's steps in floating point
(checked against libmad itself to within 1e-6) and the synthesis model
measured from libmad (tools/synthwin.txt).
Usage: mp3atest.py <workdir> "<vamos command>" <root> [dump]
With a dump from the libmad harness (xr and subband samples of real
frames), its first four frames are used instead, and the model's subband
samples are checked against libmad's too."""
import subprocess, math, re, os, sys, struct
import numpy as np

os.chdir(sys.argv[1])
V = sys.argv[2].split()
ROOT = sys.argv[3]
HALF = os.environ.get("AW_HALF") == "1"     # AmiWaveMP3h.dsp: subbands 0-15, even outputs
SPS = 16 if HALF else 32
SIMX = "mp3simh.x" if HALF else "mp3sim.x"
nm = subprocess.run(V + ["dsp:bin/d32nm", SIMX], capture_output=True, text=True).stdout
sym = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"^(\w+)\s*\|0x([0-9a-f]+)\|", nm, re.M)}
JOB, DO, SIN, SOUT, SXR, SOV = sym["job"], sym["status"], sym["sim_in"], sym["sim_out"], sym["sim_xr"], sym["sim_ov"]

# ---- the frames: (nch, ngr, [(g, c, bl, bh, alias, sblimit, xr[576])])
NF = int(os.environ.get("AW_NF", "4"))
SCALE_BITS = int(os.environ.get("AW_XR_BITS", "22"))
rng = np.random.default_rng(7)
frames = []
lib_sb = None
if len(sys.argv) > 4:
    d = open(sys.argv[4], 'rb').read(); p = 0; cur = []; lib_sb = []
    while p < len(d) and len(frames) < NF:
        tag = d[p:p+4]; p += 4
        if tag == b'GRCH':
            h = struct.unpack('<6i', d[p:p+24]); p += 24
            x = np.frombuffer(d[p:p+2304], dtype='<i4').astype(np.int64); p += 2304
            cur.append(tuple(h) + (x,))
        else:
            nch, ns = struct.unpack('<2i', d[p:p+8]); p += 8
            lib_sb.append(np.frombuffer(d[p:p+9216], dtype='<i4').reshape(2, 36, 32).astype(np.float64)); p += 9216
            frames.append((nch, ns // 18, cur)); cur = []
else:
    kinds = [[(0, 0), (1, 1)], [(2, 2), (0, 2)], [(3, 3), (2, 2)], [(0, 0), (0, 0)]]   # per frame: (bl, bh) of granule 0, 1
    for f in range(NF):
        recs = []
        for g in range(2):
            bl, bh = kinds[f][g]
            for c in range(2):
                sl = int(rng.integers(8, 32)); al = 0 if bh == 2 and bl == 2 else (2 if bh == 2 else sl)
                x = np.zeros(576, dtype=np.int64)
                n = sl * 18
                x[:n] = (rng.normal(0, 1, n) * (1 << SCALE_BITS) / (1 + np.arange(n) / 40)).astype(np.int64)
                recs.append((g, c, bl, bh, al, sl, x))
        frames.append((2, 2, recs))
    if os.environ.get("AW_CRAFT"):
        frames = []
        for f in range(NF):
            recs = []
            for g in range(2):
                for c in range(2):
                    x = np.zeros(576, dtype=np.int64)
                    mode = os.environ["AW_CRAFT"]
                    if c == 0 and g == 0:
                        if mode == "1": x[18 * 22 + f] = 1 << 22
                        else:
                            lo, hi = [int(v) for v in mode.split(",")]
                            x[18 * lo:18 * hi] = (rng.normal(0, 1, 18 * (hi - lo)) * (1 << 20)).astype(np.int64)
                    recs.append((g, c, 0, 0, 1 if mode == "1" else 30, 30, x))
            frames.append((2, 2, recs))

# d32sim keeps a word of its own at 0x110430 (it changes whatever is
# written there): no buffer may hold it; the xr blocks go in the slots
# around it (sim_xr has one spare)
SIM_HOLE = 0x110430
XRB = 16 + 4 * 576
xslots = [k for k in range(NF + 1) if not SXR + k * XRB * 4 <= SIM_HOLE < SXR + (k + 1) * XRB * 4][:NF]
SINS = sym["sim_ins"]
islots = [SINS + k * 2304 * 4 for k in range(NF + 1) if not SINS + k * 2304 * 4 <= SIM_HOLE < SINS + (k + 1) * 2304 * 4][:NF]
for lab, n in (("sim_in", 2 * 36 * 32), ("sim_out", 8 * 36 * 32), ("sim_ov", 2 * 32 * 18), ("sim_hist", 2 * 544)):
    assert not sym[lab] <= SIM_HOLE < sym[lab] + 4 * n, "the simulator's odd word is in " + lab

if HALF:     # as the 68k does it (src/player.c, dsp_xr_hook)
    frames = [(nch, ngr, [(g, c, bl, bh, min(al, 16), min(sl, 16), x) for g, c, bl, bh, al, sl, x in recs])
              for nch, ngr, recs in frames]
# ---- model: libmad's steps in floating point
wl = np.sin(np.pi / 36 * (np.arange(36) + 0.5)); ws = np.sin(np.pi / 12 * (np.arange(12) + 0.5))
cc = np.array([-0.6, -0.535, -0.33, -0.185, -0.095, -0.041, -0.0142, -0.0037])
cs = 1 / np.sqrt(1 + cc * cc); ca = cc / np.sqrt(1 + cc * cc)
M36 = np.array([[math.cos(math.pi / 72 * (2 * i + 19) * (2 * k + 1)) for k in range(18)] for i in range(36)])
M12 = np.array([[math.cos(math.pi / 24 * (2 * i + 7) * (2 * k + 1)) for k in range(6)] for i in range(12)])
def win(bt):
    w = wl.copy()
    if bt == 1: w[18:24] = 1; w[24:30] = ws[6:12]; w[30:] = 0
    if bt == 3: w[:6] = 0; w[6:12] = ws[0:6]; w[12:18] = 1
    return w
def short(x):
    z = np.zeros(36); Y = [(M12 @ x[6*w:6*w+6]) * ws for w in range(3)]
    z[6:12] += Y[0][:6]; z[12:18] += Y[0][6:] + Y[1][:6]; z[18:24] += Y[1][6:] + Y[2][:6]; z[24:30] += Y[2][6:]
    return z
ov = np.zeros((2, 32, 18)); SB = []
for nch, ngr, recs in frames:
    sb = np.zeros((2, 36, 32))
    for g, c, bl, bh, al, sl, x in recs:
        x = x.astype(np.float64)
        for b in range(1, al):
            for i in range(8):
                a_, b_ = x[18*b-1-i], x[18*b+i]
                x[18*b-1-i] = a_ * cs[i] - b_ * ca[i]; x[18*b+i] = b_ * cs[i] + a_ * ca[i]
        for s_ in range(32):
            bt = bl if s_ < 2 else bh
            z = np.zeros(36) if s_ >= sl else (short(x[18*s_:18*s_+18]) if bt == 2 else (M36 @ x[18*s_:18*s_+18]) * win(bt))
            smp = z[:18] + ov[c, s_]; ov[c, s_] = z[18:]
            if s_ & 1: smp[1::2] *= -1
            sb[c, 18*g:18*g+18, s_] = smp
    SB.append(sb)
if lib_sb is not None:
    print("model vs libmad subband samples: max diff %.1f of 2^28" % max(np.abs(a - b).max() for a, b in zip(SB, lib_sb)))

# the synthesis model (as mp3test.py)
W = np.loadtxt(os.path.join(ROOT, "tools", "synthwin.txt"))
C = np.array([[math.cos((2 * k + 1) * i * math.pi / 64) for k in range(32)] for i in range(32)])
def idx(s, j):
    if s % 2: return abs(j - 16)
    return 16 + j if j < 16 else (None if j == 16 else 48 - j)
NS = sum(18 * ngr for _, ngr, _ in frames)
ref = np.zeros((2, NS * 32))
for ch in range(2):
    tf = [(f, t) for f, (_, ngr, _) in enumerate(frames) for t in range(18 * ngr)]
    X = [C @ (SB[f][ch if frames[f][0] == 2 else 0, t] / 2.0 ** 28) for f, t in tf]
    for t in range(NS):
        for j in range(32):
            acc = 0.0
            for s in range(16):
                if t - s < 0: continue
                m = idx(s, j)
                if m is not None: acc += W[j, s] * X[t - s][m]
            ref[ch, t * 32 + j] = acc * 32768
ref = np.clip(np.round(ref), -32768, 32767)
if HALF: ref = ref[:, ::2]

# ---- the DSP: four jobs, each with its own xr block and output
cmds = []
def setm(a, v): cmds.append("mem[0x%x] = 0x%x" % (a, int(v) & 0xffffffff))
outs = [SOUT + 0x2000 * f for f in range(NF)]
desc = []
for f, (nch, ngr, recs) in enumerate(frames):
    xb = SXR + xslots[f] * XRB * 4
    for g, c, bl, bh, al, sl, x in recs:
        k = g * 2 + c
        for i, v in enumerate((bl, bh, al, sl)): setm(xb + k * 16 + 4 * i, v)
        for i in range(sl * 18):
            if x[i]: setm(xb + 64 + (k * 576 + i) * 4, x[i])
    desc += [nch, 18 * ngr, islots[f], outs[f], 18 * ngr, 0, xb, SOV]
for i, v in enumerate([NF, 0, sym["sim_hist"]] + desc): setm(JOB + 4 * i, v)
cmds.append("step %d" % int(os.environ.get("AW_STEP", "6000000")))
cmds += ["mem[0x%x]" % (JOB + 4 * k) for k in range(2)] + ["mem[0x%x]" % DO]
where = []
base = 0
for f in range(NF):
    for q in range(18 * frames[f][1] * SPS):
        where.append((base + q, outs[f] + 4 * q))
    base += 18 * frames[f][1] * SPS
cmds += ["mem[0x%x]" % a for _, a in where]
if os.environ.get("AW_DUMP_IN"):
    cmds += ["mem[0x%x]" % (islots[NF - 1] + 4 * q) for q in range(2 * 36 * 32)]
    cmds += ["mem[0x%x]" % (SXR + xslots[0] * XRB * 4 + 64 + 4 * q) for q in range(576)]
cmds.append("quit")
r = subprocess.run(V + ["dsp:bin/d32sim", "-r", SIMX], input="\n".join(cmds) + "\n",
                   capture_output=True, text=True, timeout=6000)
dd = {int(m.group(1), 16): int(m.group(2), 16) for m in re.finditer(r"mem\[0x([0-9a-f]+) ?\] = 0x([0-9a-f]+)", r.stdout)}
sx = lambda v: v - 65536 if v & 0x8000 else v
got = np.zeros((2, NS * SPS))
for q, a in where:
    w = dd.get(a, 0); got[0, q] = sx(w >> 16); got[1, q] = sx(w & 0xffff)
def dspf(v):
    if v == 0: return 0.0
    m = v >> 8; ex = v & 0xff
    f = (m & 0x7fffff) / 2.0 ** 23
    return ((-2.0 + f) if m & 0x800000 else (1.0 + f)) * 2.0 ** (ex - 128)
if os.environ.get("AW_DUMP_IN"):
    gin = np.array([dspf(dd.get(islots[NF - 1] + 4 * q, 0)) for q in range(2 * 36 * 32)]).reshape(2, 36, 32)
    dm = np.abs(gin - SB[NF - 1])
    print("last frame's subband samples: max |dsp - model| %.3g (peak %.3g)" % (dm.max(), np.abs(SB[NF - 1]).max()))
    gx = np.array([dd.get(SXR + xslots[0] * XRB * 4 + 64 + 4 * q, 0) for q in range(576)])
    gx = np.where(gx >= 1 << 31, gx - (1 << 32), gx)
    wx = frames[0][2][0][6]
    print("  xr read back: %d of 576 differ" % int((gx != wx).sum()), [(int(q), int(gx[q]), int(wx[q]), hex(SXR + xslots[0] * XRB * 4 + 64 + 4 * int(q))) for q in np.argwhere(gx != wx)[:10].ravel()])
    bad_ = np.argwhere(dm > 1e-3 * np.abs(SB[NF - 1]).max())
    print("  bad (ch, sb):", sorted(set((int(c), int(s_)) for c, t, s_ in bad_)), "slots", sorted(set(int(t) for c, t, s_ in bad_)))
    for c, t, s_ in bad_[:4]:
        print("  ch %d slot %d sb %d: dsp %.6g model %.6g" % (c, t, s_, gin[c, t, s_], SB[NF - 1][c, t, s_]))
diff = np.abs(got - ref)
print("jobs done %s, status %#x" % (dd.get(JOB + 4), dd.get(DO, 0)))
print("max |dsp - model| %d, mean %.4f, samples over 1: %d of %d, peak %d" %
      (diff.max(), diff.mean(), int((diff > 1).sum()), diff.size, int(np.abs(ref).max())))
bad = np.argwhere(diff > 1)
if len(bad): print("first bad", bad[:6].tolist(), [(int(got[c, i]), int(ref[c, i])) for c, i in bad[:6]])
ok = dd.get(JOB + 4) == NF and dd.get(DO) != 0x80000000 and diff.max() <= 2
sys.exit(0 if ok else 1)
