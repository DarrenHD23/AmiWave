#!/usr/bin/env python3
"""Generates libmad/synth_a060.S: libmad's subband synthesis (synth.c with
FPM_DEFAULT) as 68060 code, straight to 16 bit samples.

  void aw_synth060(mad_fixed_t *hist, mad_fixed_t const *in, WORD *out,
                   unsigned phase, unsigned slots, int right)

hist: x[2][16][8], y[2][16][16]: dct32()'s outputs, filter[0] and [1] of
libmad. x's rows of 8 lie backwards; y's are there twice over, so that any 8
following ones can be read straight on. (The coefficients are turned instead
of x: they serve both channels, x would have to come into the cache for each.) in: sbsample[slots][32]. out: left and right in turns (the left
channel first: it writes over the right one's place too).

The result is bit for bit libmad's, rounded and clipped as scale() in
player.c does it. What makes it faster:

- The window. For each pair of samples, s and 32 - s, libmad adds up
      p1 = sum a*x - b*y      p2 = sum b*x + a*y      (a, b: D[s][c], D[s][15 - c])
  with four multiplications for each x, y. That is a rotation; three do:
      t = a * (x + y)     p1 = t - (a + b) * y      p2 = t + (b - a) * x
  The sums are modulo 2^32, so nothing is lost or rounded differently.
- The DCT is laid out for the 68060's two pipelines, in an order found by
  trying many (--search n; the best one is in synth_a060.order).

Usage: gensynth060.py <libmad> [--search n [seed]] > libmad/synth_a060.S"""
import random, re, sys

LIB = sys.argv[1]
SRC = open(LIB + '/synth.c').read()
SYN = open(LIB + '/D.dat').read()

# ---- the window ----------------------------------------------------------------
SYN = re.sub(r'/\*.*?\*/', '', SYN, flags=re.S)
D = [(-1 if m.group(1) or m.group(2) else 1) * int(m.group(3), 16)
     for m in re.finditer(r'(-)?\s*PRESHIFT\(\s*(-)?\s*0x([0-9a-f]+)\)', SYN)]
assert len(D) == 17 * 32
def pre(v):                     # PRESHIFT(): MAD_F(x) + 2^13 >> 14, then the sign outside it
    return (v + (1 << 13)) >> 14 if v >= 0 else -((-v + (1 << 13)) >> 14)
D = [[pre(v) for v in D[32 * i:32 * i + 32]] for i in range(17)]
for r in D: assert r[:16] == r[16:]

# ---- the DCT, as a list of operations -------------------------------------------
COS = {int(n): int(h, 16) for n, h in re.findall(r'define costab(\d+)\s+MAD_F\(0x(0[0-9a-f]+)\)', SRC)}
ops = []                        # (result, op, arguments)
class V:
    n = 0
    def __init__(s, op, *a):
        s.id = V.n; V.n += 1
        ops.append((s.id, op, a))
    def __add__(s, o): return V('add', s.id, o.id)
    def __sub__(s, o): return V('sub', s.id, o.id)
    def __mul__(s, k): assert k == 2; return V('dbl', s.id)
def MUL(a, k): return V('mul', a.id, (COS[k] + 0x8000) >> 16)
class In:
    def __init__(s): s.c = {}
    def __getitem__(s, i):
        if i not in s.c: s.c[i] = V('in', i)
        return s.c[i]
class Out:
    def __init__(s, w): s.w = w
    def __setitem__(s, i, v): ops.append((None, 'out', (v.id, s.w, i)))
i = SRC.index('  t0   = in[0]')
body = re.sub(r'/\*.*?\*/', '', SRC[i:SRC.index('* Totals:')] + '*/', flags=re.S)
env = {'in_': In(), 'lo': Out('x'), 'hi': Out('y'), 'MUL': MUL, 'SHIFT': lambda a: a}
env.update({'c%d' % k: k for k in COS})
for st in body.split(';'):
    st = ' '.join(st.split())
    if not st or st == '/*': continue
    st = st.replace('in[', 'in_[').replace('costab', 'c').replace('[slot]', '')
    exec(re.sub(r'\[ +', '[', st), env)
assert sum(o[1] == 'mul' for o in ops) == 80 and sum(o[1] == 'out' for o in ops) == 32

# ---- registers and order ---------------------------------------------------------
# a0 in, a1 x's column, a2 y's, a5 the cosines, a6 2048, d7 12; a3, a4 hold values too
FREE = ['%d0', '%d1', '%d2', '%d3', '%d4', '%d5', '%d6']
HOLD = ['%a3', '%a4']
SPILL0 = 52                     # of the stack frame: below it the loop's own

class Stuck(Exception): pass

def assemble(order):
    """code for the operations in this order: [(text, reads, writes, memory, kind)]"""
    uses = {}
    for n, o in enumerate(order):
        for a in order_args(o): uses.setdefault(a, []).append(n)
    out, cos = [], []
    loc, regs, slots = {}, {}, []       # value -> where; register -> value; free stack slots
    top = [0]
    def nxt(v, n):
        for u in uses.get(v, ()):
            if u >= n: return u
        return 1 << 30
    def emit(t, rd, wr, mem=0, kind='std'): out.append((t, set(rd), set(wr), mem, kind))
    def text(v):
        w = loc[v]
        return '%%a0@(%d)' % (4 * w[1]) if w[0] == 'in' else '%%sp@(%d)' % (SPILL0 + 4 * w[1]) if w[0] == 's' else w[1]
    def isreg(v): return loc[v][0] == 'r'
    def rds(v): return {text(v)} if isreg(v) else set()
    def grab(n, keep=()):
        for r in FREE:
            if r not in regs: return r
        # the one used last goes: into an address register, or the stack
        c = [(nxt(regs[r], n), r) for r in FREE if r not in keep and regs[r] not in keepv]
        if not c: raise Stuck()
        _, r = max(c)
        v = regs.pop(r)
        if nxt(v, n) == 1 << 30: loc.pop(v, None); return r
        if v in home: loc[v] = home[v]; return r                # (still there)
        h = [a for a in HOLD if a not in regs]
        if not h:
            # a value held further ahead than this one gives up its register
            f, a = max((nxt(regs[a], n), a) for a in HOLD)
            if f > nxt(v, n):
                u = regs.pop(a)
                s = slots.pop() if slots else top[0]
                if s == top[0]: top[0] += 1
                loc[u] = home[u] = ('s', s)
                emit('movel %s,%%sp@(%d)' % (a, SPILL0 + 4 * s), {a}, (), 1)
                h = [a]
        if h:
            emit('movel %s,%s' % (r, h[0]), {r}, {h[0]}, 0, 'mv')
            loc[v] = ('r', h[0]); regs[h[0]] = v
            return r
        s = slots.pop() if slots else top[0]
        if s == top[0]: top[0] += 1
        loc[v] = home[v] = ('s', s)
        emit('movel %s,%%sp@(%d)' % (r, SPILL0 + 4 * s), {r}, (), 1)
        return r
    def free(v, n):
        if v in loc and nxt(v, n + 1) == 1 << 30:
            w = loc.pop(v)
            if w[0] == 'r': regs.pop(w[1], None)
            if v in home and home[v][0] == 's': slots.append(home[v][1])
            home.pop(v, None)
    def own(v, n):
        """v's value in a data register that may be written over"""
        if nxt(v, n + 1) == 1 << 30 and isreg(v) and text(v) in FREE:
            r = text(v); regs.pop(r); loc.pop(v)
            if v in home:
                if home[v][0] == 's': slots.append(home[v][1])
                home.pop(v)
            return r
        r = grab(n, rds(v))
        emit('movel %s,%s' % (text(v), r), rds(v), {r}, 0 if isreg(v) else 1, 'mv')
        regs[r] = -1
        return r
    def bind(d, r): loc[d] = ('r', r); regs[r] = d
    home = {}
    keepv = set()
    for n, (d, op, a) in enumerate(order):
        keepv = set(order_args((d, op, a))) | {-1}
        if op == 'in': loc[d] = home[d] = ('in', a[0]); continue
        if op in ('add', 'sub'):
            x, y = a
            if op == 'add' and not (nxt(x, n + 1) == 1 << 30 and isreg(x) and text(x) in FREE) and \
               (nxt(y, n + 1) == 1 << 30 and isreg(y) and text(y) in FREE or (isreg(y) and not isreg(x) and 0)): x, y = y, x
            r = own(x, n)
            emit('%sl %s,%s' % (op, text(y), r), rds(y) | {r}, {r}, 0 if isreg(y) else 1)
            bind(d, r); free(x, n); free(y, n)
        elif op == 'dbl':
            r = own(a[0], n)
            emit('addl %s,%s' % (r, r), {r}, {r}); bind(d, r); free(a[0], n)
        elif op == 'rnd':
            r = own(a[0], n)
            emit('addl %%a6,%s' % r, {r}, {r}); bind(d, r); free(a[0], n)
        elif op == 'asr':
            r = own(a[0], n)
            emit('asrl %%d7,%s' % r, {r}, {r}); bind(d, r); free(a[0], n)
        elif op == 'mulk':
            r = own(a[0], n); cos.append(a[1])
            emit('mulsl %%a5@+,%s' % r, {r}, {r}, 1, 'mul'); bind(d, r); free(a[0], n)
        elif op == 'st':
            v, w, i, second = a
            if not isreg(v): raise Stuck()
            emit('movel %s,%s@(%d)' % (text(v), '%a1' if w == 'x' else '%a2', 32 * i if w == 'x' else 64 * i + 32 * second), rds(v), (), 1)
            free(v, n)
    return out, cos, top[0]

def order_args(o):
    d, op, a = o
    if op in ('add', 'sub'): return a
    if op in ('dbl', 'rnd', 'asr', 'mulk'): return a[:1]
    if op == 'st': return a[:1]
    return ()

def size(t): return 4 if '@(' in t or 'muls' in t else 2

def cycles(code):
    """two at a time where the 68060 can; and it fetches 4 bytes a cycle"""
    t, prev, got = 0, None, 0
    for text, rd, wr, mem, kind in code:
        got += size(text)
        if kind == 'mul': t = max(t, got // 4 - 20) + 2; prev = None; continue
        if prev and not (mem and prev[2]) and not (wr & prev[1]) and (prev[3] == 'mv' or not (rd & prev[1])) and got // 4 - 20 < t:
            prev = None; continue
        t = max(t, got // 4 - 20) + 1; prev = (rd, wr, mem, kind)
    return max(t, got // 4)

# multiplications and outputs in their steps, so they can be interleaved
fine, nid = [], V.n
for d, op, a in ops:
    if op == 'mul':
        fine += [(nid, 'rnd', (a[0],)), (nid + 1, 'asr', (nid,)), (d, 'mulk', (nid + 1, a[1]))]; nid += 2
    elif op == 'out':
        fine += [(nid, 'rnd', (a[0],)), (nid + 1, 'asr', (nid,)), (None, 'st', (nid + 1, a[1], a[2], 0)),
                 (None, 'st', (nid + 1, a[1], a[2], 1))][:3 if a[1] == 'x' else 4]; nid += 2
    else: fine.append((d, op, a))
ins = [o for o in fine if o[1] == 'in']
fine = [o for o in fine if o[1] != 'in']

def legal_swap(a, b): return a[0] is None or a[0] not in order_args(b)

def score(order):
    try: code, cos, top = assemble(ins + order)
    except (Stuck, ValueError): return 1 << 30, None
    return cycles(code) * 100 + sum(size(c[0]) for c in code) // 2, (code, cos, top)

def search(order, n, seed):
    rnd = random.Random(seed)
    cur, best = score(order), None
    best = (cur[0], order, cur[1]); cs = cur[0]
    import math
    for it in range(n):
        o = list(order)
        i = rnd.randrange(len(o)); m = o.pop(i)
        # where it may go
        lo, hi = i, i
        need = set(order_args(m))
        while lo > 0 and not (o[lo - 1][0] is not None and o[lo - 1][0] in need): lo -= 1
        while hi < len(o) and not (m[0] is not None and m[0] in order_args(o[hi])): hi += 1
        lo = max(lo, i - 40); hi = min(hi, i + 40)
        o.insert(rnd.randint(lo, hi), m)
        s = score(o)
        T = 250 * (1 - it / n) + 5
        if s[0] <= cs or rnd.random() < math.exp((cs - s[0]) / T):
            order, cs = o, s[0]
            if cs < best[0]: best = (cs, list(o), s[1])
    return best

ORDER = LIB + '/synth_a060.order'         # the best one found: positions in `fine`
if '--search' in sys.argv:
    k = sys.argv.index('--search'); n = int(sys.argv[k + 1]); seed = int(sys.argv[k + 2]) if len(sys.argv) > k + 2 else 1
    try: start = [fine[int(x)] for x in open(ORDER).read().split()]
    except IOError: start = fine
    b = search(start, n, seed)
    print(b[0], score(start)[0], file=sys.stderr)
    pos = {id(o): i for i, o in enumerate(fine)}
    print(' '.join(str(pos[id(o)]) for o in b[1]))
    sys.exit(0)
try: fine = [fine[int(x)] for x in open(ORDER).read().split()]
except IOError: pass
s, (code, cos, top) = score(fine)
frame = SPILL0 + 4 * top
sys.stderr.write('DCT: %d cycles, %d instructions, %d spill slots\n' % (s // 100, len(code), top))

# ---- the function ----------------------------------------------------------------
o = []
def e(*l): o.extend('\t' + x if not x.endswith(':') else x for x in l)
# the frame: 0 hist, 4 in, 8 out, 12 phase, 16 slots left, 20 x of this phase, 24 and 28 x and y of the
# other one, 32 where the coefficients begin * 4, 36 to 48 what their pointer moves on by after each two
A = frame + 44 + 4                      # the arguments
e('moveml %d2-%d7/%a2-%a6,%sp@-', 'lea %%sp@(-%d),%%sp' % frame,
  'movel %%sp@(%d),%%sp@(0)' % A, 'movel %%sp@(%d),%%sp@(4)' % (A + 4), 'movel %%sp@(%d),%%sp@(8)' % (A + 8),
  'movel %%sp@(%d),%%sp@(12)' % (A + 12), 'movel %%sp@(%d),%%sp@(16)' % (A + 16),
  '1:',
  'movel %sp@(12),%d0', 'moveal %sp@(0),%a1', 'moveq #1,%d1', 'andl %d0,%d1', 'moveq #9,%d2', 'lsll %d2,%d1',
  'movel #512,%d3', 'subl %d1,%d3',
  'lea %a1@(1024),%a2',
  'lea %a1@(0,%d3:l),%a3', 'movel %a3,%sp@(24)', 'lea %a2@(0,%d3:l:2),%a3', 'movel %a3,%sp@(28)',
  'addal %d1,%a1', 'movel %a1,%sp@(20)', 'lea %a2@(0,%d1:l:2),%a2',
  'lsrl #1,%d0', 'lsll #2,%d0', 'addal %d0,%a2', 'subal %d0,%a1', 'lea %a1@(28),%a1',   # (x backwards)
  'moveal %sp@(4),%a0', 'lea %pc@(costab),%a5', 'moveaw #2048,%a6', 'moveq #12,%d7')
e(*[c[0] for c in code])

def window(right):
    L = '2' if right else '1'
    def put(k, r, where):
        # r: the sum, rounded, in the upper 17 bits; twice that overflows when it must be clipped.
        # Left: the whole register goes out, its lower half to where the right sample comes later
        e('addl %s,%s' % (r, r), 'bvs c%d%s' % (k, L), 'b%d%s:' % (k, L))
        if right: e('swap %s' % r, 'movew %s,%s' % (r, where))
        else: e('movel %s,%s' % (r, where))
    e('movel %sp@(12),%d0', 'moveq #7,%d2', 'movel %d0,%d3', 'addql #1,%d3', 'movel %d3,%d1', 'andl %d2,%d3',
      'lsrl #1,%d0', 'addql #1,%d0', 'andl %d2,%d0',    # d0: the coefficients begin there, d3: y in its rows
      'lsrl #1,%d1', 'andl %d2,%d1',                    # d1: those for the other phase's x
      'movel %d0,%d2', 'lsll #4,%d2', 'lea %pc@(turns),%a2', 'addal %d2,%a2', 'lea %sp@(36),%a5',
      'movel %a2@+,%a5@+', 'movel %a2@+,%a5@+', 'movel %a2@+,%a5@+', 'movel %a2@+,%a5@+',
      'lsll #2,%d0', 'movel %d0,%sp@(32)',
      'moveal %sp@(20),%a0', 'moveal %sp@(24),%a1', 'lea %pc@(win0),%a2', 'lea %a2@(64,%d1:l:4),%a5', 'addal %d0,%a2',
      'moveal %sp@(8),%a3', 'lea %%a3@(%d),%%a4' % (124 if right else 128))
    # sample 0: x of both phases
    e('movel #16384,%d6')
    for j in range(8):
        e('movel %a0@+,%d1', 'movel %a1@+,%d2', 'mulsl %a2@+,%d1', 'mulsl %a5@+,%d2', 'addl %d1,%d6', 'addl %d2,%d6')
    e('moveal %sp@(28),%a1', 'lea %a1@(0,%d3:l:4),%a1',
      'lea %pc@(wintab),%a2', 'addal %d0,%a2', 'lea %a2@(0,%d0:l:2),%a2')
    put(0, '%d6', '%a3@+')
    if right: e('addql #2,%a3')
    e('lea %%a2@(%d),%%a6' % (15 * 108), 'w%s:' % L)
    for j in range(0, 8, 2):            # two at a time, to fill both pipelines
        e('movel %a0@+,%d0', 'movel %d0,%d2', 'movel %a1@+,%d1', 'addl %d1,%d2',
          'movel %a0@+,%d3', 'movel %d3,%d5', 'movel %a1@+,%d4', 'addl %d4,%d5')
        e(*['mulsl %%a2@+,%%d%d' % r for r in (2, 1, 0, 5, 4, 3)])
        if j: e('addal %d2,%a5', 'addl %d1,%d6')
        else: e('moveal #16384,%a5', 'movel %d1,%d6', 'addal %d2,%a5')
        e('addal %%sp@(%d),%%a2' % (36 + 2 * j), 'addl %d0,%d7' if j else 'movel %d0,%d7', 'addal %d5,%a5', 'addl %d4,%d6', 'addl %d3,%d7')
    e('lea %a1@(32),%a1', 'addl %a5,%d6', 'addl %a5,%d7')
    put(1, '%d6', '%a3@+')
    if right: e('addql #2,%a3')
    put(2, '%d7', '%a4@' if right else '%a4@-')
    if right: e('subql #4,%a4')
    e('cmpal %a6,%a2', 'bne w%s' % L)
    e('lea %pc@(win16),%a2', 'addal %sp@(32),%a2', 'movel #16384,%d6')      # sample 16: y of the other phase
    for j in range(0, 8, 2):
        e('movel %a1@+,%d0', 'movel %a1@+,%d1', 'mulsl %a2@+,%d0', 'mulsl %a2@+,%d1', 'addl %d0,%d6', 'addl %d1,%d6')
    put(3, '%d6', '%a3@')

def clips(right):
    L = '2' if right else '1'
    for k, r in ((0, '%d6'), (1, '%d6'), (2, '%d7'), (3, '%d6')):
        # overflowed: the sign is the wrong way round
        e('c%d%s:' % (k, L), 'bmi 3f', 'movel #0x80000000,%s' % r, 'bra b%d%s' % (k, L),
          '3:', 'movel #0x7fffffff,%s' % r, 'bra b%d%s' % (k, L))

e('tstl %%sp@(%d)' % (A + 20), 'bne 2f')
window(False)
e('bra 4f', '2:')
window(True)
e('4:', 'movel %sp@(12),%d0', 'addql #1,%d0', 'moveq #15,%d1', 'andl %d1,%d0', 'movel %d0,%sp@(12)',
  'movel #128,%d1', 'addl %d1,%sp@(4)', 'addl %d1,%sp@(8)', 'subql #1,%sp@(16)', 'bne 1b',
  'lea %%sp@(%d),%%sp' % frame, 'moveml %sp@+,%d2-%d7/%a2-%a6', 'rts')
clips(False); clips(True)

print('''| Generated by tools/gensynth060.py from libmad/synth.c: do not edit.
| aw_synth060(hist, in, out, phase, slots, right): see there.
#ifdef __ELF__
#define SYM(x) x
#else
#define SYM(x) _##x
#endif
\t.text
\t.even
\t.globl SYM(aw_synth060)
SYM(aw_synth060):''')
print('\n'.join(o))
def table(name, v):
    print('\t.balign 4\n%s:' % name)
    for i in range(0, len(v), 12): print('\t.long ' + ','.join(str(x) for x in v[i:i + 12]))
table('costab', cos)
# 8 for each row and the first again: they are read two at a time from any of
# them on; `turns` has the way back to the start after the 8th or 9th
w = []
for s in range(1, 16):
    for j in range(9):
        a, b = D[s][2 * (j & 7)], D[s][15 - 2 * (j & 7)]
        w += [a, -(a + b), b - a]
table('wintab', w)
t = []
for j in range(8):
    at, by = j, []
    for k in range(4):
        at += 2
        if k == 3: by.append(12 * (j + 9 - at))
        else: by.append(-96 if at >= 8 else 0); at -= 8 if at >= 8 else 0
    t += by
table('turns', t)
table('win0', [D[0][2 * (j & 7)] for j in range(16)] + [-D[0][1 + 2 * (j & 7)] for j in range(16)])
table('win16', [-D[16][15 - 2 * (j & 7)] for j in range(16)])
