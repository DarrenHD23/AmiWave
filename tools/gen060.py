#!/usr/bin/env python3
"""Generates libmad/imdct060.S: libmad's 36-point IMDCT with the normal
(block type 0) window, as straight-line 68060 code.

The maths is that of layer3.c with FPM_DEFAULT (dctIV, sdctII, two
fastsdct, then the window), operation for operation, so the result is bit
for bit the C one: mad_f_mul(x, k) is ((x + 2048) >> 12) * k with the
factor k already rounded to 16 bits (MAD_FT). The program is written out as
single-assignment statements; a small register allocator puts the values in
d0-d6 (d7 holds the shift count 12) and spills the ones used furthest ahead
to the stack.

  void III_imdct36wo(mad_fixed_t const X[18], mad_fixed_t overlap[18],
                     mad_fixed_t *sample)    (&sample[0][sb]; rows of 32)

Usage: gen060.py <layer3.c> > libmad/imdct060.S"""
import re, sys

SRC = open(sys.argv[1]).read()

def table(name, n):
    i = SRC.index(name)
    body = SRC[i:SRC.index('};', i)]
    v = []
    for sign, h in re.findall(r'([+-]?)\s*MAD_F\(0x([0-9a-f]+)\)', body):
        x = int(h, 16)
        v.append(-x if sign == '-' else x)
    assert len(v) == n, (name, len(v))
    return v

def kround(v):                  # MAD_FT: ((v + 0x8000) >> 16), arithmetic
    return (v + 0x8000) >> 16

WIN = [kround(v) for v in table('mad_fixed_t const window_l[36] = {', 36)]
S9 = [kround(v) for v in table('static mad_fixed_t const scale[9] = {', 9)]
S18 = [kround(v) for v in table('static mad_fixed_t const scale[18] = {', 18)]
C = {}
for k, sign, h in re.findall(r'(c[0-6]) = ([ -])MAD_F\(0x([0-9a-f]+)\)', SRC):
    C[k] = -int(h, 16) if sign == '-' else int(h, 16)
assert len(C) == 7
NC = {k: kround(-v) for k, v in C.items()}      # mad_f_mul(a, -ck)

# ---- the program -------------------------------------------------------------
prog = []                       # (dest, op, args)
cnt = [0]
def new(op, *args):
    cnt[0] += 1
    d = 'v%d' % cnt[0]
    prog.append((d, op, args))
    return d
def ld(i, base='x'): return new('ld', base, i)
def ldr(i, base): return new('ldr', base, i)
def add(a, b): return new('add', a, b)
def sub(a, b): return new('sub', a, b)
def dbl(a): return new('dbl', a)
def mulk(a, k): return new('mulk', a, k)
def mulkn(a, k): return new('mulkn', a, k)
def half(a): return new('half', a)
def st(where, a): prog.append((None, 'st', (where, a)))

def fastsdct(x):
    a0 = add(x[3], x[5]); a1 = sub(x[3], x[5])
    a2 = add(x[6], x[2]); a3 = sub(x[6], x[2])
    a4 = add(x[1], x[7]); a5 = sub(x[1], x[7])
    a6 = add(x[8], x[0]); a7 = sub(x[8], x[0])
    a8 = add(a0, a2); a9 = sub(a0, a2); a10 = sub(a0, a6); a11 = sub(a2, a6)
    a12 = add(a8, a6); a13 = sub(a1, a3); a14 = add(a13, a7); a15 = add(a3, a7)
    a16 = sub(a1, a7); a17 = add(a1, a3)
    m0 = mulk(a17, NC['c3']); m1 = mulk(a16, NC['c0']); m2 = mulk(a15, NC['c4'])
    m3 = mulk(a14, NC['c1']); m4 = mulk(a5, NC['c1']); m5 = mulk(a11, NC['c6'])
    m6 = mulk(a10, NC['c5']); m7 = mulk(a9, NC['c2'])
    a18 = add(x[4], a4); a19 = sub(dbl(x[4]), a4)
    a20 = add(a19, m5); a21 = sub(a19, m5); a22 = add(a19, m6)
    a23 = add(m4, m2); a24 = sub(m4, m2); a25 = add(m4, m1)
    return [add(a18, a12), sub(m0, a25), sub(m7, a20), m3, sub(a21, m6),
            sub(a24, m1), sub(a12, dbl(a18)), add(a23, m0), add(a22, m7)]

# dctIV: scaling, then sdctII's input butterflies, a pair at a time
e = [None] * 9; o = [None] * 9
for i in range(9):
    ta = mulk(ld(i), S18[i]); tb = mulk(ld(17 - i), S18[17 - i])
    e[i] = add(ta, tb)
    o[i] = mulk(sub(ta, tb), S9[i])
X = [None] * 18
for k, v in enumerate(fastsdct(e)): X[2 * k] = v
for k, v in enumerate(fastsdct(o)): X[2 * k + 1] = v
for i in (3, 11):
    for j in (0, 2, 4, 6):
        X[i + j] = sub(X[i + j], X[i + j - 2])
# dctIV: scale reduction (>> 1 where the C divides by 2) and accumulation,
# and each X[j] through the window as soon as it is final (it goes to two
# outputs: z[j - 9] and z[26 - j], or z[26 - j] and z[j + 27])
# then the overlap-add (III_overlap): z[i] + overlap[i] to sample[i][sb] for
# i < 18, z[i] to overlap[i - 18] for the rest; an overlap value that is
# about to be overwritten before its sum is made is read first
done = set(); ovold = {}
def zout(i, v):
    done.add(i)
    if i < 18:
        old = ovold.get(i) or ld(i, 'ov')
        st(('smp', i), add(v, old))
    else:
        if i - 18 not in done: ovold[i - 18] = ldr(i - 18, 'ov')
        st(('ov', i - 18), v)
def window(j):
    for i in range(36):
        src = 9 + i if i < 9 else (26 - i if i < 27 else i - 27)
        if src == j:
            zout(i, (mulk if i < 9 else mulkn)(X[j], WIN[i]))
X[0] = half(X[0]); window(0)
for i in range(1, 18):
    X[i] = sub(half(X[i]), X[i - 1])
    window(i)

# ---- register allocation and code ----------------------------------------------
uses = {}
for n, (d, op, args) in enumerate(prog):
    for a in args:
        if isinstance(a, str): uses.setdefault(a, []).append(n)

REGS = ['%%d%d' % i for i in range(7)]
AREGS = ['%%a%d' % i for i in range(3, 7)]
BASE = {'x': '%a0', 'ov': '%a2'}
loc = {}                        # value -> register, or ('ld', i) for X[i] in memory
slot = {}                       # spilled value -> stack offset
orig = {}                       # loaded value -> its X[] index
free = list(REGS)
regval = {}
out = []
nslots = [0]
def emit(s): out.append('\t' + s)

def next_use(v, n):
    for u in uses.get(v, []):
        if u > n: return u
    return 1 << 30

def operand(v):                 # a source operand: register or memory
    l = loc[v]
    if isinstance(l, tuple): return '%s@(%d)' % (BASE[l[1]], 4 * l[2])
    if l.startswith('%'): return l
    return '%%sp@(%d)' % slot[v]

def get_reg(n, avoid=()):
    if free: return free.pop(0)
    # spill the register value used furthest ahead
    cand = [(next_use(v, n), r, v) for r, v in regval.items() if r not in avoid]
    _, r, v = max(cand)
    if v in orig:                           # still in X[]: just forget it
        loc[v] = orig[v]; del regval[r]
        return r
    del regval[r]
    if v not in slot:
        # an address register first, the stack when they are all taken
        busy = set(l for l in loc.values() if isinstance(l, str) and l.startswith('%a'))
        fa = [a for a in AREGS if a not in busy]
        if fa:
            emit('moveal %s,%s' % (r, fa[0]))
            loc[v] = fa[0]
            return r
        slot[v] = 4 * nslots[0]; nslots[0] += 1
        emit('movel %s,%%sp@(%d)' % (r, slot[v]))
    loc[v] = 'mem'
    return r

def release(v, n):
    if next_use(v, n) == 1 << 30 and v in loc:
        l = loc[v]
        if isinstance(l, str) and l.startswith('%d'):
            del regval[l]; free.append(l)
        del loc[v]

def in_reg(v, n, avoid=()):
    l = loc[v]
    if isinstance(l, str) and l.startswith('%d'): return l
    r = get_reg(n, avoid)
    emit('movel %s,%s' % (operand(v), r))
    loc[v] = r; regval[r] = v
    return r

def dest_from(a, n, avoid=()):
    """a register holding a's value that the result may overwrite"""
    if next_use(a, n) == 1 << 30:           # a dies here: reuse it
        r = in_reg(a, n, avoid)
        del loc[a]; del regval[r]
        return r
    r = get_reg(n, avoid)
    emit('movel %s,%s' % (operand(a), r))
    return r

def bind(d, r):
    loc[d] = r; regval[r] = d

for n, (d, op, args) in enumerate(prog):
    if op == 'ld':
        loc[d] = orig[d] = ('ld', args[0], args[1])
        continue
    if op == 'ldr':                         # into a register now
        r = get_reg(n)
        emit('movel %s@(%d),%s' % (BASE[args[0]], 4 * args[1], r))
        bind(d, r)
        continue
    if op in ('add', 'sub'):
        a, b = args
        if op == 'add' and next_use(a, n) != 1 << 30 and next_use(b, n) == 1 << 30:
            a, b = b, a                     # the one that dies takes the result
        src = operand(b)
        avoid = (src,) if src.startswith('%d') else ()
        r = dest_from(a, n, avoid)
        emit('%sl %s,%s' % (op, operand(b), r))
        release(b, n)
        bind(d, r)
    elif op == 'dbl':
        r = dest_from(args[0], n)
        emit('addl %s,%s' % (r, r))
        bind(d, r)
    elif op == 'half':
        r = dest_from(args[0], n)
        emit('asrl #1,%s' % r)
        bind(d, r)
    elif op in ('mulk', 'mulkn'):
        a, k = args
        r = dest_from(a, n)
        if op == 'mulkn': emit('negl %s' % r)
        emit('addil #2048,%s' % r)
        emit('asrl %%d7,%s' % r)
        emit('mulsl #%d,%s' % (k, r))
        bind(d, r)
    elif op == 'st':
        (kind, i), a = args
        emit('movel %s,%s' % (in_reg(a, n), '%%a1@(%d)' % (128 * i) if kind == 'smp' else '%%a2@(%d)' % (4 * i)))
        release(a, n)
        continue
    for a in args:
        if isinstance(a, str) and a in loc: release(a, n)

frame = 4 * nslots[0]
print('''| Generated by tools/gen060.py from libmad/layer3.c: do not edit.
| III_imdct36wo(X[18], overlap[18], &sample[0][sb]): IMDCT, normal window and
| overlap-add, as layer3.c does them with FPM_DEFAULT, for the 68060.
#ifdef __ELF__
#define SYM(x) x
#else
#define SYM(x) _##x
#endif
\t.text
\t.even
\t.globl SYM(III_imdct36wo)
SYM(III_imdct36wo):
\tmoveml %%d2-%%d7/%%a2-%%a6,%%sp@-
\tmoveal %%sp@(48),%%a0
\tmoveal %%sp@(52),%%a2
\tmoveal %%sp@(56),%%a1
\tlea %%sp@(-%d),%%sp
\tmoveq #12,%%d7''' % frame)
print('\n'.join(out))
print('''\tlea %%sp@(%d),%%sp
\tmoveml %%sp@+,%%d2-%%d7/%%a2-%%a6
\trts''' % frame)
sys.stderr.write('%d instructions, %d spill slots\n' % (len(out) + 8, nslots[0]))

# ---- III_aliasreduce060(xr[576], lines) ----------------------------------------
CS = [kround(v) for v in table('mad_fixed_t const cs[8] = {', 8)]
CA = [kround(v) for v in table('mad_fixed_t const ca[8] = {', 8)]
print('''
| III_aliasreduce060(xr[576], lines): III_aliasreduce() with FPM_DEFAULT
\t.even
\t.globl SYM(III_aliasreduce060)
SYM(III_aliasreduce060):
\tmoveml %d2-%d4,%sp@-
\tmoveal %sp@(16),%a0
\tmovel %sp@(20),%d0
\tlsll #2,%d0
\tlea %a0@(0,%d0:l),%a1
\tlea %a0@(72),%a0
\tmoveq #12,%d4
\tcmpal %a1,%a0
\tbcc 9f
1:''')
for i in range(8):
    for l in ('movel %%a0@(%d),%%d0' % (-4 - 4 * i), 'movel %%a0@(%d),%%d1' % (4 * i),
              'movel %d1,%d2', 'negl %d2', 'addil #2048,%d2', 'asrl %d4,%d2',
              'addil #2048,%d0', 'asrl %d4,%d0', 'addil #2048,%d1', 'asrl %d4,%d1',
              'movel %d0,%d3', 'mulsl #%d,%%d3' % CS[i], 'mulsl #%d,%%d2' % CA[i], 'addl %d2,%d3',
              'movel %%d3,%%a0@(%d)' % (-4 - 4 * i),
              'mulsl #%d,%%d1' % CS[i], 'mulsl #%d,%%d0' % CA[i], 'addl %d0,%d1',
              'movel %%d1,%%a0@(%d)' % (4 * i)):
        print('\t' + l)
print('''\tlea %a0@(72),%a0
\tcmpal %a1,%a0
\tbcs 1b
9:\tmoveml %sp@+,%d2-%d4
\trts''')

# ---- III_bigvalues060(struct aw_hst *) -------------------------------------------
# III_huffdecode()'s big_values loop, line for line (see layer3.c); the state
# comes and goes in struct aw_hst (layer3.c). The bit cache is refilled in
# whole bytes (peek is byte-aligned there). Returns 0, or 1 for a bad table.
print(r'''
| III_bigvalues060(struct aw_hst *): III_huffdecode()'s big_values loop
| d2 cachesz  d3 bitcache  d4 bits_left  d5 exp  d6 reqhits  d0/d1/d7 scratch
| a1 table  a2 xrptr  a3 sfbound  a4 bytes  a5 state  a6 reqcache  a0 scratch
H_XR = 0
H_SFB = 4
H_SFBW = 8
H_EXPP = 12
H_BYTE = 16
H_CACHE = 20
H_CSZ = 24
H_LEFT = 28
H_BIG = 32
H_EXP = 36
H_HITS = 40
H_RQC = 44
H_TAB = 48
H_LIN = 52
H_START = 56
H_RCNT = 60
H_REG = 64
H_TSEL = 68
H_R1 = 72
H_HTAB = 76
H_RQF = 80
	.even
	.globl SYM(III_bigvalues060)
SYM(III_bigvalues060):
	moveml %d2-%d7/%a2-%a6,%sp@-
	moveal %sp@(48),%a5
	moveal %a5@(H_XR),%a2
	moveal %a5@(H_SFB),%a3
	moveal %a5@(H_BYTE),%a4
	movel %a5@(H_CACHE),%d3
	movel %a5@(H_CSZ),%d2
	movel %a5@(H_LEFT),%d4
	movel %a5@(H_EXP),%d5
	movel %a5@(H_HITS),%d6
	moveal %a5@(H_RQC),%a6
	moveal %a5@(H_TAB),%a1
bv_top:
	tstl %a5@(H_BIG)
	beqw bv_done
	subql #1,%a5@(H_BIG)
	movel %d2,%d0
	addl %d4,%d0
	blew bv_done
	cmpal %a3,%a2
	bnew bv_fill
| a new scale factor band
	moveal %a5@(H_SFBW),%a0
	moveq #0,%d0
	moveb %a0@+,%d0
	movel %a0,%a5@(H_SFBW)
	lea %a3@(0,%d0:l:4),%a3
	subql #1,%a5@(H_RCNT)
	bnes bv_exp
	moveq #0,%d0
	tstl %a5@(H_REG)
	bnes 1f
	movel %a5@(H_R1),%d0
	addql #1,%d0
1:	movel %d0,%a5@(H_RCNT)
	addql #1,%a5@(H_REG)
	movel %a5@(H_REG),%d0
	moveal %a5@(H_TSEL),%a0
	moveq #0,%d1
	moveb %a0@(0,%d0:l),%d1
	moveal %a5@(H_HTAB),%a0
	lea %a0@(0,%d1:l:8),%a0
	moveal %a0@,%a1
	moveq #0,%d0
	movew %a0@(4),%d0
	movel %d0,%a5@(H_LIN)
	movew %a0@(6),%d0
	movel %d0,%a5@(H_START)
	movel %a1,%a5@(H_TAB)
	cmpaw #0,%a1
	beqw bv_bad
bv_exp:
	moveal %a5@(H_EXPP),%a0
	movel %a0@+,%d0
	movel %a0,%a5@(H_EXPP)
	cmpl %d0,%d5
	beqs bv_fill
	movel %d0,%d5
	moveq #0,%d6
bv_fill:
	moveq #20,%d0
	cmpl %d0,%d2
	bgts bv_hcod
	moveq #31,%d1
	subl %d2,%d1
	andib #-8,%d1
	lsll %d1,%d3
	addl %d1,%d2
	subl %d1,%d4
	moveq #0,%d7
1:	lsll #8,%d7
	moveb %a4@+,%d7
	subql #8,%d1
	bnes 1b
	orl %d7,%d3
bv_hcod:
	movel %a5@(H_START),%d1
	movel %d2,%d0
	subl %d1,%d0
	movel %d3,%d7
	lsrl %d0,%d7
	andl %pc@(bv_masks,%d1:l:4),%d7
	lea %a1@(0,%d7:l:2),%a0
	movew %a0@,%d0
	bmis bv_final
bv_walk:
	subl %d1,%d2
	movel %d0,%d1
	rolw #4,%d1
	andil #7,%d1
	andil #0xfff,%d0
	moveal %d0,%a0
	movel %d2,%d7
	subl %d1,%d7
	movel %d3,%d0
	lsrl %d7,%d0
	andl %pc@(bv_masks,%d1:l:4),%d0
	addl %a0,%d0
	lea %a1@(0,%d0:l:2),%a0
	movew %a0@,%d0
	bpls bv_walk
bv_final:
	movel %d0,%d1
	rolw #4,%d1
	andil #7,%d1
	subl %d1,%d2
	movel %d0,%d1
	lsrw #4,%d1
	andil #15,%d1
	moveal %d1,%a0
	lsrw #8,%d0
	andil #15,%d0
	movel %d0,%d1
	tstl %a5@(H_LIN)
	bnew bv_lin
| no linbits: x then y (0..15)
	tstl %d1
	beqs 2f
	jbsr bv_req
	subql #1,%d2
	btst %d2,%d3
	beqs 1f
	negl %d7
1:	movel %d7,%a2@
	bras 3f
2:	clrl %a2@
3:	movel %a0,%d1
	tstl %d1
	beqs 2f
	jbsr bv_req
	subql #1,%d2
	btst %d2,%d3
	beqs 1f
	negl %d7
1:	movel %d7,%a2@(4)
	bras 3f
2:	clrl %a2@(4)
3:	addql #8,%a2
	braw bv_top

bv_lin:
	moveq #2,%d0
	jbsr bv_linval
	movel %d7,%a2@
	movel %a0,%d1
	moveq #1,%d0
	jbsr bv_linval
	movel %d7,%a2@(4)
	addql #8,%a2
	braw bv_top

| d1 = value (0..15), d0 = 2 for x, 1 for y: d7 = the signed sample
| (keeps a0, a1)
bv_linval:
	tstl %d1
	bnes 1f
	moveq #0,%d7
	rts
1:	moveq #15,%d7
	cmpl %d7,%d1
	bnes 3f
	addl %a5@(H_LIN),%d0
	cmpl %d0,%d2
	bges 2f
	swap %d3
	clrw %d3
	moveb %a4@+,%d7
	lslw #8,%d7
	moveb %a4@+,%d7
	orw %d7,%d3
	addl #16,%d2
	subl #16,%d4
2:	movel %a5@(H_LIN),%d0
	movel %d2,%d7
	subl %d0,%d7
	movel %d3,%d1
	lsrl %d7,%d1
	andl %pc@(bv_masks,%d0:l:4),%d1
	addl #15,%d1
	subl %d0,%d2
	moveml %a0-%a1,%sp@-
	movel %d5,%sp@-
	movel %d1,%sp@-
	moveal %a5@(H_RQF),%a0
	jsr %a0@
	addql #8,%sp
	moveml %sp@+,%a0-%a1
	movel %d0,%d7
	bras 4f
3:	jbsr bv_req
4:	subql #1,%d2
	btst %d2,%d3
	beqs 5f
	negl %d7
5:	rts

| d1 = value (1..14): d7 = reqcache[value], made if this band hasn't yet
| (keeps a0, a1, d1)
bv_req:
	btst %d1,%d6
	beqs 1f
	movel %a6@(0,%d1:l:4),%d7
	rts
1:	bset %d1,%d6
	moveml %d1/%a0-%a1,%sp@-
	movel %d5,%sp@-
	movel %d1,%sp@-
	moveal %a5@(H_RQF),%a0
	jsr %a0@
	addql #8,%sp
	moveml %sp@+,%d1/%a0-%a1
	movel %d0,%d7
	movel %d0,%a6@(0,%d1:l:4)
	rts

bv_done:
	movel %a2,%a5@(H_XR)
	movel %a3,%a5@(H_SFB)
	movel %a4,%a5@(H_BYTE)
	movel %d3,%a5@(H_CACHE)
	movel %d2,%a5@(H_CSZ)
	movel %d4,%a5@(H_LEFT)
	movel %d5,%a5@(H_EXP)
	movel %d6,%a5@(H_HITS)
	moveq #0,%d0
	bras 1f
bv_bad:
	moveq #1,%d0
1:	moveml %sp@+,%d2-%d7/%a2-%a6
	rts
	.even
bv_masks:''')
print('\t.long ' + ','.join('0x%x' % ((1 << n) - 1) for n in range(32)))
