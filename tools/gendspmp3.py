#!/usr/bin/env python3
"""Generates dsp/mp3.s: MP3 polyphase synthesis on the DSP3210.

  python3 tools/gendspmp3.py [--sim] > dsp/mp3.s

The 68k decodes each MP3 frame with libmad up to the subband samples
(frame->sbsample[2][36][32], 28-bit fixed point) and triggers DSP
interrupt 1. For every channel and time slot the DSP:
  * fetches the 32 subband samples,
  * turns them into X[i] = sum_k cos((2k+1) i pi / 64) S[k] (a 32-point
    DCT: halves, Lee's step for the odd half, then four 8 x 8 blocks:
    272 multiplies),
  * keeps the last 16 X vectors of the channel, by X index: hist[m][c] is
    X[m] of c - off slots ago, off = 1 in even slots and 0 in odd ones, so
    the history moves along two cells every other slot,
  * makes the 32 output samples: out[j] = sum_s W[j][s] hist[idx_s(j)][s],
    idx_s(j) = |j - 16| for odd s, 16 + j or 48 - j for even s,
    with W measured from libmad's own synthesis (tools/synthwin.py), and
  * stores them as 16-bit PCM.
The output matches libmad's mad_synth_frame + AmiWave's scale() to within
one step of the 16-bit output.

On-chip RAM (8 KB): RAM1 holds the history of the current channel (544
floats) and window rows 0..29 (480 floats); RAM0 holds the code, the DCT
tables, the last two window rows and the buffers. Each channel's history is saved to and loaded from host memory
per job. As in AmiWave.dsp, code in on-chip RAM never touches host memory
itself, neither reading nor writing: the copy routines (put_pcm for the
finished sound) live in host memory and are called. Thomas Winischhofer's
STATUS.doc: otherwise the A3000's SCSI transfers can be corrupted on
machines with an accelerator. dsp/hostcheck.py checks it in every build.

A job can also start one stage earlier (pad[0], its xr block, not 0):
the 68k then stops libmad after requantization and stereo processing
(libmad/layer3.c, aw_l3_xr_out) and the DSP does the rest first (phase
A, its code copied into RAM0 for the job and the synthesis code copied
back after, its tables where RAM1 keeps the history): for each granule and
channel, alias reduction, the IMDCT (long blocks as an 18-point DCT-IV,
short blocks as three 12-point IMDCTs), windowing, overlap-add with the
granule before (2 x 32 x 18 floats in host memory, pad[1]) and frequency
inversion, into the job's subband samples as floats, which the synthesis
then takes as they are.

The xr block: for granule g and channel c, at (g*2+c)*16 bytes, { block
type of subbands 0-1, of subbands 2-31 (2 = short), alias (butterflies
between subbands b-1 and b for 1 <= b < alias), sblimit (subbands from
there are zero) }; from byte 64, xr[g][c][576], libmad's fixed point.

--sim: a variant for d32sim with its own buffers, one job, then 'simdone'.
"""
import math, sys, os
HOST = "\npeek_xr:        // r5 = jobs done: r4 = that job's xr block (0: none)\n        r2 = r5\n        r2 = r2 & %(jm)d\n        r2 = r2 << 5\n        r3 = jobs + 24\n        r2 = r2 + r3\n        nop\n        r4 = *r2\n        goto r18\n        nop\n\nget_job_to:     // r5 = jobs done, r3 = where: that job's descriptor\n        r2 = r5\n        r2 = r2 & %(jm)d\n        r2 = r2 << 5\n        r4 = jobs\n        r2 = r2 + r4\n        nop\n        do 0,7\n                a0 = (*r3++ = *r2++) * a0\n        nop\n        goto r18\n        nop\n\ncopy_stride:    // r2 = source, r3 = destination (a long every 128 bytes), r4 = count - 1\n        r15 = 128\n        nop\n        do 0,r4\n                a0 = (*r3++r15 = *r2++) * a0\n        nop\n        goto r18\n        nop\n\nrun_phase_a:    // r5 = jobs done: phase A for that job and the queued ones after it\n                // with xr blocks (one copy of the code for them all), then the\n                // synthesis code back\n        r3 = a_upto                      // done already in an earlier batch?\n        nop\n        r2 = *r3\n        nop\n        r5 - r2\n        if(lt) pcgoto ra_out\n        nop\n        r3 = save_r18\n        *r3 = r18\n        r3 = save_r5\n        *r3 = r5\n        r3 = save_r5o\n        *r3 = r5\n        r2 = AddressPR(a_hist_tab)       // its matrices into RAM1\n        r3 = 0x%(h)08x\n        r4 = %(hn)d\n        r1 = copy_longs\n        call r1 (r18)\n        nop\n        r2 = AddressPR(a_start)          // its code into RAM0\n        r3 = 0x%(code)08x\n        r4 = AddressPR(a_end)\n        r4 = r4 - r2\n        r4 = r4 >> 2\n        r4 = r4 - 1\n        r1 = copy_longs\n        call r1 (r18)\n        nop\nra_next:\n        r3 = save_r5\n        nop\n        r5 = *r3\n        r1 = get_queued\n        call r1 (r18)\n        nop\n        nop\n        r4 - r5\n        if(eq) pcgoto ra_end\n        nop\n        r1 = peek_xr\n        call r1 (r18)\n        nop\n        nop\n        r4 - r0\n        if(eq) pcgoto ra_end\n        nop\n        r1 = 0x%(code)08x\n        call r1 (r18)\n        nop\n        r3 = save_r5\n        nop\n        r5 = *r3\n        nop\n        r5 = r5 + 1\n        *r3 = r5\n        r3 = a_upto\n        *r3 = r5\n        pcgoto ra_next\n        nop\nra_end:\n        r2 = AddressPR(code_start)       // the synthesis code back\n        r3 = 0x%(code)08x\n        r4 = AddressPR(code_end)\n        r4 = r4 - r2\n        r4 = r4 >> 2\n        r4 = r4 - 1\n        r1 = copy_longs\n        call r1 (r18)\n        nop\n        r3 = save_r5o\n        nop\n        r5 = *r3\n        r3 = save_r18\n        nop\n        r18 = *r3\n        nop\nra_out:\n        goto r18\n        nop\nsave_r18:   long 0\nsave_r5:    long 0\nsave_r5o:   long 0\na_upto:     long 0      // jobs up to here have been through phase A\n"

SIM = "--sim" in sys.argv
HALF = "--half" in sys.argv    # half the sample rate: the even outputs only (AmiWaveMP3h.dsp)
SPS = 16 if HALF else 32       # pcm frames per slot
NSB = 16 if HALF else 32       # subbands phase A makes (half: 16-31 are never read)
OC = 0x0000E000 if SIM else 0x5003E000
HL = 17                 # cells per X index: 16 slots and a spare
H = OC                  # history: 32 X indexes x HL cells
HN = 32 * HL            # 544 floats
WIN = OC + HN * 4       # window rows 0..29 (rows 30, 31 sit in RAM0)
CODE = OC + 0x1000      # everything else (RAM0)
SCALE_IN = 2.0 ** -28   # libmad fixed point -> 1.0
SCALE_OUT = 32768.0     # AmiWave's scale(): 1.0 -> 32768
NJOBS = 4               # the queue
A_C18 = H               # phase A: the DCT-IV matrix (18 x 18) in RAM1 ...
A_M12 = H + 324 * 4     # ... and the short IMDCT with its window (12 x 6)
# then, still in RAM1 (copied as zeros): the short blocks' put-together
# output (36, the ends stay 0) and 18 zeros; after those, not copied, the
# three windows' IMDCTs (36), the DCT-IV out (18) and the lines in (18)
A_RAM1 = {"b_z": A_M12 + 72 * 4, "b_zero": A_M12 + 108 * 4,
          "b_Y": A_M12 + 126 * 4, "b_t": A_M12 + 162 * 4, "b_xi": A_M12 + 180 * 4}
A_HIST_N = 324 + 72 + 36 + 18
assert A_M12 + 198 * 4 <= H + HN * 4

here = os.path.dirname(os.path.abspath(__file__))
W = [[float(v) for v in line.split()] for line in open(os.path.join(here, "synthwin.txt"))]
assert len(W) == 32 and all(len(r) == 16 for r in W)

out = []
import re as _re
def e(s=""):
    # the d32 shifts are in place: rA = rB << n becomes rA = rB, rA = rA << n
    m = _re.match(r"(\s*)(r\d+) = (r\d+) (<<|>>) (\d+)(.*)$", s)
    if m and m.group(2) != m.group(3):
        out.append("%s%s = %s%s" % (m.group(1), m.group(2), m.group(3), m.group(6)))
        s = "%s%s = %s %s %s" % (m.group(1), m.group(2), m.group(2), m.group(4), m.group(5))
    out.append(s)
def oc(lab):            # absolute on-chip address of a label in the copied code
    return "0x%08x + (%s - code_start)" % (CODE, lab)
def oca(lab, add=0):    # ... and in phase A's code (or its buffers in RAM1)
    if lab in A_RAM1:
        return "0x%08x" % (A_RAM1[lab] + add)
    return "0x%08x + (%s - a_start)%s" % (CODE, lab, (" + %d" % add) if add else "")
def raw(txt):
    for l in txt.strip("\n").split("\n"):
        e(l)

def phase_a():
    """Phase A (see the top): alias reduction, IMDCT, windows, overlap-add and
    frequency inversion for one job, copied into RAM0 and called from
    run_phase_a with r5 = jobs done; returns with goto (its r18)."""
    wl = [math.sin(math.pi / 36 * (i + 0.5)) for i in range(36)]
    wsh = [math.sin(math.pi / 12 * (i + 0.5)) for i in range(12)]
    def win(bt):
        w = wl[:]
        if bt == 1:
            for i in range(18, 24): w[i] = 1.0
            for i in range(24, 30): w[i] = wsh[i - 18]
            for i in range(30, 36): w[i] = 0.0
        if bt == 3:
            for i in range(0, 6): w[i] = 0.0
            for i in range(6, 12): w[i] = wsh[i - 6]
            for i in range(12, 18): w[i] = 1.0
        return w
    cc = [-0.6, -0.535, -0.33, -0.185, -0.095, -0.041, -0.0142, -0.0037]
    cs = [1 / math.sqrt(1 + c * c) for c in cc]
    ca = [c / math.sqrt(1 + c * c) for c in cc]

    e("a_hist_tab:     // into RAM1: the 18-point DCT-IV, then the short IMDCT x window")
    for i in range(18):
        for k in range(18):
            e("        float %.9e" % math.cos(math.pi / 72 * (2 * i + 1) * (2 * k + 1)))
    for j in range(12):
        for k in range(6):
            e("        float %.9e" % (wsh[j] * math.cos(math.pi / 24 * (2 * j + 7) * (2 * k + 1))))
    e("        54*long 0               // b_z, b_zero")
    e()
    e("//---------------------------------------------------------------------")
    e("// Phase A (copied to RAM0 for a job)")
    e("//---------------------------------------------------------------------")
    e("a_start:")
    def load(reg, lab, add=0):          # reg = a long of phase A's data
        e("        r1 = " + oca(lab, add))
        e("        nop")
        e("        %s = *r1" % reg)
        e("        nop")
    def store(lab, reg, add=0):
        e("        r1 = " + oca(lab, add))
        e("        nop")
        e("        *r1 = %s" % reg)
    def call(fn):
        e("        r1 = " + fn)
        e("        call r1 (r18)")
        e("        nop")
    raw('''
        r1 = %s
        nop
        *r1 = r18                       // where to go back to
        r3 = %s
''' % (oca("a_ret"), oca("a_job")))
    call("get_job_to")
    load("r4", "a_job", 4)              # slots: 36 = two granules, 18 = one
    e("        r6 = 1")
    e("        r4 - 36")
    e("        if(eq) pcgoto a_ng2")
    e("        nop")
    e("        r6 = 0")
    e("a_ng2:")
    store("a_glast", "r6")              # the last granule
    e("        r6 = 0")
    store("a_g", "r6")
    e("a_gran:")
    e("        r6 = 0")
    store("a_c", "r6")
    e("a_chan:")
    # k = g*2 + c, and the host pointers of this granule and channel
    load("r6", "a_g")
    load("r7", "a_c")
    raw('''
        r21 = r6 + r6
        r21 = r21 + r7                  // k = g*2 + c
''')
    load("r2", "a_job", 24)             # the xr block
    raw('''
        r4 = r21 << 4
        r2 = r2 + r4                    // its four numbers
        r3 = %s
        r4 = 3
''' % oca("a_hdr"))
    call("copy_longs")
    load("r2", "a_job", 24)
    raw('''
        r4 = r21 << 11                  // + 64 + k * 2304
        r12 = r2 + r4
        r4 = r21 << 8
        r12 = r12 + r4
        r12 = r12 + 64
''')
    load("r2", "a_job", 8)              # the subband samples
    load("r6", "a_g")
    load("r7", "a_c")
    raw('''
        r4 = r7 << 12                   // + c * 4608 + g * 2304
        r13 = r2 + r4
        r4 = r7 << 9
        r13 = r13 + r4
        r4 = r6 << 11
        r13 = r13 + r4
        r4 = r6 << 8
        r13 = r13 + r4
''')
    load("r2", "a_job", 28)             # the overlap: + c * 2304
    raw('''
        r4 = r7 << 11
        r14 = r2 + r4
        r4 = r7 << 8
        r14 = r14 + r4
''')
    load("r19", "a_hdr", 0)             # block type of subbands 0-1
    load("r20", "a_hdr", 4)             # ... of 2-31
    load("r16", "a_hdr", 8)             # alias
    load("r11", "a_hdr", 12)            # sblimit
    raw('''
        r9 = %s                 // cur
        r10 = %s                // nxt
        r2 = r12                        // subband 0
        r3 = %s
        r4 = 17
''' % (oca("b_x0"), oca("b_x1"), oca("b_xi")))
    call("copy_longs")
    raw('''
        r1 = %s
        r2 = r9
        nop
        do 0,17
                *r2++ = a0 = float32(*r1++)
        3*nop
        r8 = 0                          // sb
a_sb:
        // the next subband in, if it may be non-zero
        r4 = r8 + 1
        r4 - r11
        if(ge) pcgoto a_nz
        nop
        r2 = r12 + 72
        r3 = %s
        r4 = 17
''' % (oca("b_xi"), oca("b_xi")))
    call("copy_longs")
    raw('''
        r1 = %s
        r2 = r10
        nop
        do 0,17
                *r2++ = a0 = float32(*r1++)
        3*nop
        pcgoto a_nd
        nop
a_nz:
        r1 = %s
        r2 = r10
        nop
        do 0,17
                *r2++ = a0 = *r1++
        3*nop
a_nd:
        // alias reduction between this subband and the next
        r4 = r8 + 1
        r4 - r16
        if(ge) pcgoto a_na
        nop
        r1 = r9 + 68                    // cur[17], down
        r2 = r10                        // nxt[0], up
        r3 = %s
        r4 = %s
        r5 = %s
        2*nop
''' % (oca("b_xi"), oca("b_zero"), oca("a_cs"), oca("a_ca"), oca("b_tmp")))
    for i in range(8):
        e("        a0 = *r1 * *r3                  // a cs")
        e("        *r5++ = a0 = a0 - *r2 * *r4     // a cs - b ca")
        e("        a1 = *r2 * *r3++                // b cs")
        e("        *r2++ = a1 = a1 + *r1-- * *r4++ // b cs + a ca")
    raw('''
        3*nop
        r1 = %s
        r2 = r9 + 68
        2*nop
        do 0,7
                *r2-- = a0 = *r1++
        3*nop
a_na:
        // which block: subbands from sblimit are silent (path 2)
        r7 = r19
        r8 - 2
        if(ge) r7 = r20
        r6 = 2
        r8 - r11
        if(ge) pcgoto a_final
        nop
        r7 - 2
        if(eq) pcgoto a_short
        nop
        // long: t = DCT-IV of the 18 lines
        r1 = r9
        r2 = 0x%08x
        r3 = %s
        r17 = -68
        2*nop
        do 17,17
''' % (oca("b_tmp"), A_C18, oca("b_t")))
    e("                a0 = *r1++ * *r2++")
    for _ in range(16):
        e("                a0 = a0 + *r1++ * *r2++")
    e("                *r3++ = a0 = a0 + *r1++r17 * *r2++")
    raw('''
        3*nop
        r6 = 0
        pcgoto a_final
        nop
a_short:
        // short: three 12-point IMDCTs with the window, then put together
        r17 = -20
''')
    for w in range(3):
        e("        r1 = r9 + %d" % (24 * w))
        e("        r2 = 0x%08x" % A_M12)
        e("        r3 = " + oca("b_Y", 48 * w))
        e("        2*nop")
        e("        do 5,11")
        e("                a0 = *r1++ * *r2++")
        for _ in range(4):
            e("                a0 = a0 + *r1++ * *r2++")
        e("                *r3++ = a0 = a0 + *r1++r17 * *r2++")
        e("        3*nop")
    def zrun(dst, a, b=None):
        e("        r1 = " + oca("b_Y", a))
        if b is not None: e("        r2 = " + oca("b_Y", b))
        e("        r3 = " + oca("b_z", dst))
        e("        2*nop")
        e("        do 0,5")
        if b is None: e("                *r3++ = a0 = *r1++")
        else: e("                *r3++ = a0 = *r1++ + *r2++")
    zrun(24, 0)             # z[6..11]  = Y0[0..5]
    zrun(48, 24, 48)        # z[12..17] = Y0[6..11] + Y1[0..5]
    zrun(72, 72, 96)        # z[18..23] = Y1[6..11] + Y2[0..5]
    zrun(96, 120)           # z[24..29] = Y2[6..11]
    raw('''
        3*nop
        r6 = 1
a_final:
        // r6: 0 long, 1 short, 2 silent (as short); r7: block type
        r4 = r6 - 2
        if(eq) r7 = r6
        r2 = r14                        // this subband's overlap in
        r3 = %s
        r4 = 17
''' % oca("b_ov"))
    call("copy_longs")
    raw('''
        r21 = r8
        r21 = r21 & 1                   // odd subbands: frequency inversion
        r4 = r7 + r7
        r4 = r4 + r21
        r4 = r4 << 2
        r1 = %s
        r4 = r4 + r1
        r1 = r21 << 2
        r2 = %s
        r1 = r1 + r2
        nop
        r2 = *r4                        // window of the first half
        r4 = *r1                        // signs for the overlap
        r1 = r6 << 5
        r3 = %s
        r5 = r1 + r3                    // the four y pointers and steps
        r3 = %s
        r6 = %s
        nop
        r1 = *r5++
        r15 = *r5++
        2*nop
        do 1,8
                a0 = *r3++ * *r4++
                *r6++ = a0 = a0 + *r1++r15 * *r2++
        nop
        r1 = *r5++
        r15 = *r5++
        2*nop
        do 1,8
                a0 = *r3++ * *r4++
                *r6++ = a0 = a0 + *r1++r15 * *r2++
        r4 = r7 << 2                    // window of the second half
        r1 = %s
        r4 = r4 + r1
        nop
        r2 = *r4
        r6 = %s
        r1 = *r5++
        r15 = *r5++
        2*nop
        do 0,8
                *r6++ = a0 = *r1++r15 * *r2++
        nop
        r1 = *r5++
        r15 = *r5++
        2*nop
        do 0,8
                *r6++ = a0 = *r1++r15 * *r2++
        3*nop
        r2 = %s                 // the 18 samples into the subband's column
        r3 = r13
        r4 = 17
''' % (oca("a_wlo"), oca("a_sgp"), oca("a_ypt"), oca("b_ov"), oca("b_smp"),
       oca("a_whi"), oca("b_ovn"), oca("b_smp")))
    call("copy_stride")
    raw('''
        r2 = %s                 // the new overlap out
        r3 = r14
        r4 = 17
''' % oca("b_ovn"))
    call("copy_longs")
    raw('''
        r12 = r12 + 72
        r13 = r13 + 4
        r14 = r14 + 72
        r21 = r9                        // nxt becomes cur
        r9 = r10
        r10 = r21
        r8 = r8 + 1
        r8 - %d
        if(lt) pcgoto a_sb
        nop
''' % NSB)
    # the next channel, granule
    load("r7", "a_c")
    load("r4", "a_job", 0)
    raw('''
        r7 = r7 + 1
        r4 - r7
        if(le) pcgoto a_cdone
        nop
''')
    store("a_c", "r7")
    e("        pcgoto a_chan")
    e("        nop")
    e("a_cdone:")
    load("r6", "a_g")
    load("r4", "a_glast")
    raw('''
        r4 - r6
        if(le) pcgoto a_done
        nop
        r6 = r6 + 1
''')
    store("a_g", "r6")
    e("        pcgoto a_gran")
    e("        nop")
    e("a_done:")
    load("r18", "a_ret")
    e("        goto r18")
    e("        nop")
    # data
    e("a_wlo:      // window x signs of the first half, by block type and subband parity")
    for bt in range(4):
        for p_ in range(2):
            e("        long " + oca("w_lo_%d_%d" % (bt, p_)))
    e("a_whi:      // ... of the second half (the new overlap), by block type")
    for bt in range(4):
        e("        long " + oca("w_hi_%d" % bt))
    e("a_sgp:      // signs for the overlap, by parity")
    for p_ in range(2):
        e("        long " + oca("w_sg_%d" % p_))
    e("a_ypt:      // y pointer and step of the four runs of 9: long, short, silent")
    segs = [[("b_t", 9 * 4, 4), ("b_t", 17 * 4, -4), ("b_t", 8 * 4, -4), ("b_t", 0, 4)],
            [("b_z", 0, 4), ("b_z", 36, 4), ("b_z", 72, 4), ("b_z", 108, 4)],
            [("b_zero", 0, 4)] * 4]
    for path in segs:
        for lab, off, step in path:
            e("        long " + oca(lab, off))
            e("        long %d" % step)
    for bt in range(4):
        w = win(bt) if bt != 2 else None
        for p_ in range(2):
            e("w_lo_%d_%d:" % (bt, p_))
            for i in range(18):
                fi = -1.0 if (p_ and i & 1) else 1.0
                v = fi if bt == 2 else (1.0 if i < 9 else -1.0) * w[i] * fi
                e("        float %.9e" % v)
        e("w_hi_%d:" % bt)
        for j in range(18):
            e("        float %.9e" % (1.0 if bt == 2 else -w[18 + j]))
    for p_ in range(2):
        e("w_sg_%d:" % p_)
        for i in range(18):
            e("        float %.9e" % (-1.0 if (p_ and i & 1) else 1.0))
    e("a_cs:")
    for v in cs: e("        float %.9e" % v)
    e("a_ca:")
    for v in ca: e("        float %.9e" % v)
    raw('''
a_ret:      long 0
a_glast:    long 0
a_g:        long 0
a_c:        long 0
a_hdr:      4*long 0
a_job:      8*long 0
b_x0:       18*long 0
b_x1:       18*long 0
b_ov:       18*long 0
b_ovn:      18*long 0
b_smp:      18*long 0
b_tmp:      8*long 0
a_end:
''')


e("/* AmiWave DSP3210 MP3 synthesis - generated by tools/gendspmp3.py */")
e("/* Do not edit: change the generator instead. */")
e()
e("#define AddressPR(LAB) pc + LAB - (.+8);")
e("#define ST_BOOTED 0x00000001")
e("#define ST_BUSY   0x00000002")
e("#define ST_DONE   0x00000003")
e("#define ST_DEAD   0x80000000")
e()
e(".align 4")
e('.rsect "AMIWAVEVIS",TEXT')
e()
e(".global mp3main")
e("mp3main:")
e("        r22 = AddressPR(Vec_tab)")
e("        r2 = AddressPR(win_table)        // window rows 0..29 into RAM1")
e("        r3 = 0x%08x" % WIN)
e("        r4 = %d" % (30 * 16 - 1))
e("        r1 = copy_longs")
e("        call r1 (r18)")
e("        nop")
e("        r2 = AddressPR(code_start)       // code, tables, buffers into RAM0")
e("        r3 = 0x%08x" % CODE)
e("        r4 = AddressPR(code_end)")
e("        r4 = r4 - r2")
e("        r4 = r4 >> 2")
e("        r4 = r4 - 1")
e("        r1 = copy_longs")
e("        call r1 (r18)")
e("        nop")
e("        r5 = 0x%08x + (onchip - code_start)" % CODE)
e("        goto r5")
e("        nop")
e()
e("//*********************************************************************")
e("// Routines that touch host memory: they stay in host memory.")
e("//*********************************************************************")
e()
e("copy_longs:     // r2 = source, r3 = destination, r4 = count - 1")
e("        do 0,r4")
e("                a0 = (*r3++ = *r2++) * a0")
e("        nop")
e("        goto r18")
e("        nop")
e()
e("put_pcm:        // r2 = %d floats (on-chip), r3 = where: 16-bit pcm, every other short" % SPS)
e("        r15 = 4")
e("        nop")
e("        do 0,%d" % (SPS - 1))
e("                *r3++r15 = a0 = int16(*r2++)")
e("        3*nop                           // the last write done before going back on-chip")
e("        goto r18")
e("        nop")
e()
e("write_status:   // r4 = status")
e("        r3 = status")
e("        *r3 = r4")
e("        goto r18")
e("        nop")
e()
e("get_queued:     // r4 = jobs the 68k has queued so far")
e("        r3 = j_queued")
e("        r4 = *r3")
e("        goto r18")
e("        nop")
e()
e("get_hist:       // r4 = the host address of the histories")
e("        r3 = j_hist")
e("        r4 = *r3")
e("        goto r18")
e("        nop")
e()
e("get_job:        // r5 = jobs done: that job's descriptor into v_job")
e("        r2 = r5")
e("        r2 = r2 & %d" % (NJOBS - 1))
e("        r2 = r2 << 5")
e("        r3 = jobs")
e("        r2 = r2 + r3")
e("        r3 = " + oc("v_job"))
e("        do 0,7")
e("                a0 = (*r3++ = *r2++) * a0")
e("        nop")
e("        goto r18")
e("        nop")
e()
e("put_done:       // r5 = jobs done")
e("        r3 = j_done")
e("        *r3 = r5")
e("        goto r18")
e("        nop")
raw(HOST % {"jm": NJOBS - 1, "h": H, "hn": A_HIST_N - 1, "code": CODE})
e()
e(".global job")
e(".global status")
e("job:                    // shared with the 68k (src/dspmp3.c)")
e("j_queued:   long 0      // jobs queued, ever (68k)")
e("j_done:     long 0      // jobs finished, ever (DSP)")
e("j_hist:     long 0      // 2 x %d floats of history (host memory)" % HN)
e("jobs:                   // %d x { channels, slots, sbsample[2][36][32], out, n1, out2, 0, 0 }" % NJOBS)
e("                        // pcm is interleaved L/R shorts: slots 0..n1-1 to out, the rest to out2")
e("            %d*long 0" % (NJOBS * 8))
e("status:     long 0")
e()
e("Vec_tab:")
for name in ["reset", "bus err", "illegal instr", "reserved", "addr err", "DAU over/underflow",
             "NaN", "reserved", "int 0", "timer", "reserved", "boot rom", "reserved",
             "reserved", "reserved", "int 1"]:
    e("        if(true) pcgoto %s  // %s" % ("trap_int" if name in ("int 0", "int 1") else "trap_unhandled", name))
    e("        nop")
e()
e("trap_unhandled:")
e("        r4 = (long)ST_DEAD")
e("        r1 = write_status")
e("        call r1 (r18)")
e("        nop")
e("        waiti")
e("        pcgoto .")
e("        nop")
e()
e("trap_int:")
e("        3*nop")
e("        ireturn")
e("        nop")
e()
e("win_table:      // W[j][s], with the output scale (rows 0..29)")
for j in range(30):
    for s_ in range(16):
        e("        float %.9e" % (W[j][s_] * SCALE_OUT))
e()
phase_a()
e("//#####################################################################")
e("// On-chip code (copied to RAM0)")
e("//#####################################################################")
e("code_start:")
e("onchip:")
e("        r4 = (ushort24)0x8000")
e("        emr = (short)r4                 // enable DSP interrupt 1")
e("        3*nop")
e("        r4 = (long)ST_BOOTED")
e("        r1 = write_status")
e("        call r1 (r18)")
e("        nop")
e()
e("        r5 = 0                          // jobs done")
e("frame:")
e("        nop" if SIM else "        waiti                           // the 68k wakes us with int 1")
e("        nop")
e("next:")
e("        r1 = get_queued")
e("        call r1 (r18)")
e("        nop")
e("        nop")
e("        r4 - r5")
e("        if(ne) pcgoto work")
e("        nop")
e("        r4 = (long)ST_DONE                // idle: for the 68k's busy meter")
e("        r1 = write_status")
e("        call r1 (r18)")
e("        nop")
e("        pcgoto %s" % ("simdone" if SIM else "frame"))
e("        nop")
e("work:")
e("        r4 = (long)ST_BUSY")
e("        r1 = write_status")
e("        call r1 (r18)")
e("        nop")
e("        r1 = peek_xr                    // a job from before the IMDCT: phase A first")
e("        call r1 (r18)")
e("        nop")
e("        nop")
e("        r4 - r0")
e("        if(eq) pcgoto noxr")
e("        nop")
e("        r1 = run_phase_a")
e("        call r1 (r18)")
e("        nop")
e("noxr:")
e("        r1 = " + oc("v_done"))
e("        nop")
e("        *r1 = r5")
e("        r1 = get_job")
e("        call r1 (r18)")
e("        nop")
e("        r1 = get_hist")
e("        call r1 (r18)")
e("        nop")
e("        r14 = r4                        // host: histories")
e("        r1 = " + oc("v_nch"))
e("        nop")
e("        r10 = *r1                       // channels")
e("        r1 = " + oc("v_in"))
e("        nop")
e("        r12 = *r1                       // host: subband samples")
e("        r1 = " + oc("v_out"))
e("        nop")
e("        r13 = *r1                       // host: pcm")
e("        r10 = r10 - 2                   // channels - 2 (loop test)")
e()
e("channel:")
e("        r2 = r14                        // load this channel's history")
e("        r3 = 0x%08x" % H)
e("        r4 = %d" % (HN - 1))
e("        r1 = copy_longs")
e("        call r1 (r18)")
e("        nop")
e("        r1 = " + oc("v_nslots"))
e("        nop")
e("        r11 = *r1                // slots left - 2")
e("        r21 = 4                         // slot 0 is even: off = 1 cell")
e("        r19 = r12                       // host: this channel's first slot")
e("        r20 = r13                       // host: this channel's pcm")
e("        r1 = " + oc("v_n1"))
e("        nop")
e("        r7 = *r1                        // slots before out2 - 2")
e("        nop")
e("        r11 = r11 - 2")
e("        r7 = r7 - 2")
e()
e("slot:")
e("        r2 = r19                        // fetch the subband samples (half: 0-15, the rest stay 0)")
e("        r3 = " + oc("b_in"))
e("        r4 = %d" % (15 if HALF else 31))
e("        r1 = copy_longs")
e("        call r1 (r18)")
e("        nop")
e()
e("        // 1. to floats (after phase A they already are)")
e("        r1 = " + oc("v_xr"))
e("        nop")
e("        r4 = *r1")
e("        r1 = " + oc("b_in"))
e("        r2 = " + oc("b_s"))
e("        r4 - r0")
e("        if(ne) pcgoto infloat")
e("        nop")
e("        do 0,31")
e("                *r2++ = a0 = float32(*r1++)")
e("        3*nop")
e("        pcgoto inready")
e("        nop")
e("infloat:")
e("        do 0,31")
e("                *r2++ = a0 = *r1++")
e("        3*nop")
e("inready:")
e()
e("        // 2. halves: E[k] = S[k] + S[31-k], O[k] = S[k] - S[31-k] (O into b_g)")
e("        r1 = " + oc("b_s"))
e("        r2 = " + oc("b_s") + " + 31*4")
e("        r3 = " + oc("b_e"))
e("        r4 = " + oc("b_g"))
e("        nop")
e("        do 1,15")
e("                *r3++ = a0 = *r1 + *r2")
e("                *r4++ = a1 = *r1++ - *r2--")
e("        3*nop")
e("        //    g[k] = O[k] / (2 cos((2k+1) pi / 64)): the odd half becomes a 16-point DCT")
e("        r1 = " + oc("b_g"))
e("        r4 = " + oc("b_g"))
e("        r9 = " + oc("pre_tab"))
e("        nop")
e("        do 0,15")
e("                *r4++ = a0 = *r1++ * *r9++")
e("        3*nop")
e("        //    and both 16-point halves split again into 8 + 8")
for src, d1, d2 in (("b_e", "b_e2", "b_o2"), ("b_g", "b_ge", "b_go")):
    e("        r1 = " + oc(src))
    e("        r2 = " + oc(src) + " + 15*4")
    e("        r3 = " + oc(d1))
    e("        r4 = " + oc(d2))
    e("        nop")
    e("        do 1,7")
    e("                *r3++ = a0 = *r1 + *r2")
    e("                *r4++ = a1 = *r1++ - *r2--")
e("        3*nop")
e()
e("        // 3. even slots: the history moves along two cells: hist[i] = hist[i-2]")
e("        r21 - r0")
e("        if(eq) pcgoto noshift")
e("        nop")
e("        r1 = 0x%08x                // from the end, backwards" % (H + (HN - 3) * 4))
e("        r2 = 0x%08x" % (H + (HN - 1) * 4))
e("        nop")
e("        do 0,%d" % (HN - 3))
e("                *r2-- = a0 = *r1--")
e("        3*nop")
e("noshift:")
e()
e("        // 4. four 8 x 8 blocks (r17 brings the input back at each row's end):")
e("        //    X[4n] from E2, X[4n+2] from O2, G[2p] from ge, G[2p+1] from go")
e("        r15 = 8")
e("        r16 = %d" % (4 * HL * 4))
e("        r17 = -28")
e("        r18 = %d" % (2 * HL * 4))
def block(src, tab, dst, inc, off=False):
    e("        r1 = " + oc(src))
    if tab: e("        r2 = " + oc(tab))
    e("        r3 = " + dst)
    if off: e("        r3 = r3 + r21                   // + off")
    e("        nop")
    e("        do 15,3")
    for acc in ("a0", "a1"):
        e("                %s = *r1++ * *r2++" % acc)
        for _ in range(6):
            e("                %s = %s + *r1++ * *r2++" % (acc, acc))
        e("                *r3++%s = %s = %s + *r1++r17 * *r2++" % (inc, acc, acc))
block("b_e2", "c2_tab", "0x%08x" % H, "r16", True)
block("b_o2", None, "0x%08x" % (H + 2 * HL * 4), "r16", True)   # c3_tab follows c2_tab
block("b_ge", "c2_tab", oc("b_G"), "r15")
block("b_go", None, oc("b_G") + " + 4", "r15")
e("        3*nop")
e("        //    X[2m+1] = G[m] + G[m+1]   (G[16] = 0)")
e("        r1 = " + oc("b_G"))
e("        r2 = " + oc("b_G") + " + 4")
e("        r3 = 0x%08x" % (H + HL * 4))
e("        r3 = r3 + r21")
e("        nop")
e("        do 0,15")
e("                *r3++r18 = a0 = *r1++ + *r2++")
e("        3*nop")
e()
e("        // 5. the window: out[j] = sum over s of W[j][s] * hist[idx_s(j)][s + off],")
e("        //    two outputs per pass, the next pointers loaded while one is made")
e("        r9 = r21                        // the pointer table for this off")
e("        r9 = r9 << 6")
e("        r1 = " + oc("j_ptrs"))
e("        r9 = r9 + r1")
e("        r2 = 0x%08x" % WIN)
e("        r4 = " + oc("b_acc"))
e("        r15 = 8")
e("        r8 = 13")
e("        nop")
e("        r1 = *r9++                      // hist[idx even s(j)][off]")
e("        r3 = *r9++                      // hist[idx odd s(j)][off + 1]")
if HALF:
    e("        r9 = r9 + 8                     // half: no odd outputs")
    e("        2*nop")
else:
    e("        r5 = *r9++")
    e("        r6 = *r9++")
    e("        2*nop")
def pair():
    if HALF:
        e("        a0 = *r1++r15 * *r2++")
        e("        a0 = a0 + *r3++r15 * *r2++")
        for _ in range(6):
            e("        a0 = a0 + *r1++r15 * *r2++")
            e("        a0 = a0 + *r3++r15 * *r2++")
        e("        a0 = a0 + *r1++r15 * *r2++")
        e("        *r4++ = a0 = a0 + *r3++r15 * *r2++")
        e("        r1 = *r9++")
        e("        r3 = *r9++")
        e("        r9 = r9 + 8")
        e("        r2 = r2 + 64                    // past the odd output's window row")
        e("        nop")
        return
    for acc, pa, pb in (("a0", "r1", "r3"), ("a1", "r5", "r6")):
        e("        %s = *%s++r15 * *r2++" % (acc, pa))
        e("        %s = %s + *%s++r15 * *r2++" % (acc, acc, pb))
        for _ in range(6):
            e("        %s = %s + *%s++r15 * *r2++" % (acc, acc, pa))
            e("        %s = %s + *%s++r15 * *r2++" % (acc, acc, pb))
        e("        %s = %s + *%s++r15 * *r2++" % (acc, acc, pa))
        e("        *r4++ = %s = %s + *%s++r15 * *r2++" % (acc, acc, pb))
        e("        %s = *r9++" % pa)
        e("        %s = *r9++" % pb)
e("jloop:                                  // j = 0..29")
pair()
e("        if(r8-- >= 0) pcgoto jloop")
e("        nop")
e("        r2 = " + oc("win_hi") + "      // j = 30, 31: their window rows are in RAM0")
e("        nop")
pair()
e("        3*nop")
e()
e("        // 6. 16-bit pcm into the 68k's interleaved buffer: put_pcm does it from host")
e("        //    memory, since code running on-chip must not write there itself")
e("        r2 = " + oc("b_acc"))
e("        r3 = r20")
e("        r1 = put_pcm")
e("        call r1 (r18)")
e("        nop")
e("        r1 = " + oc("v_nch"))
e("        nop")
e("        r4 = *r1")
e("        nop")
e("        r4 = r4 - 1")
e("        if(ne) pcgoto stored            // mono: the same into the right channel")
e("        nop")
e("        r2 = " + oc("b_acc"))
e("        r3 = r20")
e("        r3 = r3 + 2")
e("        r1 = put_pcm")
e("        call r1 (r18)")
e("        nop")
e("stored:")
e("        r21 = r21 + 4                   // off: 1 cell in even slots, 0 in odd ones")
e("        r21 = r21 & 4")
e("        r19 = r19 + 128")
e("        r20 = r20 + %d" % (SPS * 4))
e("        if(r7-- >= 0) pcgoto inbuf")
e("        nop")
e("        r1 = " + oc("v_out2") + "          // the rest of the frame goes to out2")
e("        nop")
e("        r20 = *r1")
e("        r7 = (long)0x7fffffff")
e("        nop")
e("inbuf:")
e("        if(r11-- >= 0) pcgoto slot")
e("        nop")
e()
e("        // save the history")
e("        r2 = 0x%08x" % H)
e("        r3 = r14")
e("        r4 = %d" % (HN - 1))
e("        r1 = copy_longs")
e("        call r1 (r18)")
e("        nop")
e("        r12 = r12 + %d                  // next channel" % (36 * 128))
e("        r13 = r13 + 2                   // the right channel's shorts")
e("        r1 = " + oc("v_out2"))
e("        nop")
e("        r4 = *r1")
e("        nop")
e("        r4 = r4 + 2")
e("        *r1 = r4")
e("        r14 = r14 + %d" % (HN * 4))
e("        if(r10-- >= 0) pcgoto channel")
e("        nop")
e()
e("        r1 = " + oc("v_done"))
e("        nop")
e("        r5 = *r1")
e("        nop")
e("        r5 = r5 + 1")
e("        r1 = put_done")
e("        call r1 (r18)")
e("        nop")
e("        pcgoto next")
e("        nop")
if SIM:
    e(".global simdone")
    e("simdone:")
    e("        pcgoto simdone")
    e("        nop")
e()
e("pre_tab:    // 1 / (2 cos((2k+1) pi / 64))")
for k in range(16):
    e("        float %.9e" % (1.0 / (2 * math.cos((2 * k + 1) * math.pi / 64))))
e("c2_tab:     // cos((2k+1) n pi / 16), with the input scale")
for n in range(8):
    for k in range(8):
        e("        float %.9e" % (math.cos((2 * k + 1) * n * math.pi / 16) * SCALE_IN))
e("c3_tab:     // cos((2k+1)(2n+1) pi / 32), with the input scale")
for n in range(8):
    for k in range(8):
        e("        float %.9e" % (math.cos((2 * k + 1) * (2 * n + 1) * math.pi / 32) * SCALE_IN))
e("v_job:")
e("v_nch:      long 0")
e("v_nslots:   long 0")
e("v_in:       long 0")
e("v_out:      long 0")
e("v_n1:       long 0")
e("v_out2:     long 0")
e("v_xr:       long 0      // pad[0]: the xr block (0: none)")
e("v_ov:       long 0      // pad[1]: the overlap")
e("v_done:     long 0")
e("b_in:       32*long 0")
e("b_s:        32*long 0")
e("b_e:        16*long 0")
e("b_g:        16*long 0")
e("b_e2:       8*long 0")
e("b_o2:       8*long 0")
e("b_ge:       8*long 0")
e("b_go:       8*long 0")
e("b_G:        16*long 0")
e("            long 0          // G[16] = 0")
e("b_acc:      32*long 0")
e("j_ptrs:     // per output j: hist[idx even][off], hist[idx odd][off + 1]; off = 0, then 1")
for off in (0, 1):
    for j in range(32):
        a_ = 16 + j if j < 16 else (0 if j == 16 else 48 - j)
        b_ = abs(j - 16)
        e("        long 0x%08x" % (H + (a_ * HL + off) * 4))
        e("        long 0x%08x" % (H + (b_ * HL + off + 1) * 4))
e("win_hi:     // window rows 30, 31")
for j in (30, 31):
    for s_ in range(16):
        e("        float %.9e" % (W[j][s_] * SCALE_OUT))
e("code_end:")
if SIM:
    e(".global sim_in")
    e(".global sim_out")
    e(".global sim_hist")
    e("sim_in:     %d*long 0" % (2 * 36 * 32))
    e("sim_out:    %d*long 0" % (8 * 36 * 32))
    e("sim_hist:   %d*long 0" % (2 * HN))
    e(".global sim_xr")
    e(".global sim_ov")
    e("sim_xr:     %d*long 0" % ((NJOBS + 1) * (16 + 4 * 576)))   # one spare (mp3atest.py)
    e("sim_ins:    %d*long 0" % ((NJOBS + 1) * 2304))          # each job's subband samples (mp3atest.py)
    e("sim_ov:     %d*long 0" % (2 * 32 * 18))

print("\n".join(out))
