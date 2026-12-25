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

  void III_imdct36w(mad_fixed_t const X[18], mad_fixed_t z[36])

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
def ld(i): return new('ld', i)
def add(a, b): return new('add', a, b)
def sub(a, b): return new('sub', a, b)
def dbl(a): return new('dbl', a)
def mulk(a, k): return new('mulk', a, k)
def mulkn(a, k): return new('mulkn', a, k)
def half(a): return new('half', a)
def st(i, a): prog.append((None, 'st', (i, a)))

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
def window(j):
    for i in range(36):
        src = 9 + i if i < 9 else (26 - i if i < 27 else i - 27)
        if src == j:
            st(i, (mulk if i < 9 else mulkn)(X[j], WIN[i]))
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
AREGS = ['%%a%d' % i for i in range(2, 7)]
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
    if isinstance(l, tuple): return '%%a0@(%d)' % (4 * l[1])
    if l.startswith('%'): return l
    return '%%sp@(%d)' % slot[v]

def get_reg(n, avoid=()):
    if free: return free.pop(0)
    # spill the register value used furthest ahead
    cand = [(next_use(v, n), r, v) for r, v in regval.items() if r not in avoid]
    _, r, v = max(cand)
    if v in orig:                           # still in X[]: just forget it
        loc[v] = ('ld', orig[v]); del regval[r]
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
        loc[d] = ('ld', args[0]); orig[d] = args[0]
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
        i, a = args
        emit('movel %s,%%a1@(%d)' % (in_reg(a, n), 4 * i))
        release(a, n)
        continue
    for a in args:
        if isinstance(a, str) and a in loc: release(a, n)

frame = 4 * nslots[0]
print('''| Generated by tools/gen060.py from libmad/layer3.c: do not edit.
| III_imdct36w(X[18], z[36]): IMDCT and normal window, as layer3.c does it
| with FPM_DEFAULT, for the 68060.
#ifdef __ELF__
#define SYM(x) x
#else
#define SYM(x) _##x
#endif
\t.text
\t.even
\t.globl SYM(III_imdct36w)
SYM(III_imdct36w):
\tmoveml %%d2-%%d7/%%a2-%%a6,%%sp@-
\tmoveal %%sp@(48),%%a0
\tmoveal %%sp@(52),%%a1
\tlea %%sp@(-%d),%%sp
\tmoveq #12,%%d7''' % frame)
print('\n'.join(out))
print('''\tlea %%sp@(%d),%%sp
\tmoveml %%sp@+,%%d2-%%d7/%%a2-%%a6
\trts''' % frame)
sys.stderr.write('%d instructions, %d spill slots\n' % (len(out) + 8, nslots[0]))
