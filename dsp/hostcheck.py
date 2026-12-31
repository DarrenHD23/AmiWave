#!/usr/bin/env python3
"""Checks that DSP code copied to on-chip RAM never reads or writes host
memory itself (Thomas Winischhofer's STATUS.doc: on machines with an
accelerator that can corrupt the A3000's SCSI transfers; the instruction
doing the access must be in host memory too).

  hostcheck.py <file.s> ...     (output of gendspmp3.py / gendspvis.py)

Follows, line by line, the registers that hold host addresses: those read
from the job (sbsample, out, out2, xr, overlap), from get_hist, or the
address of a host label, and what is computed from them. Any *register
through one of them in an on-chip part is an error, and so is doblock
anywhere."""
import re, sys

# (start label, end label) of the parts that are copied on-chip
PARTS = [("a_start", "a_end"), ("code_start", "code_end"), ("copy_start", "copy_end")]
# on-chip variables that hold host addresses
HOSTVARS = ["v_in", "v_out", "v_out2", "v_xr", "v_ov"]

def check(path):
    lines = [re.sub(r"//.*", "", l).rstrip() for l in open(path)]
    label = {}
    for i, l in enumerate(lines):
        m = re.match(r"(\w+):", l)
        if m: label[m.group(1)] = i
    bad, parts = [], []
    for a, b in PARTS:
        if a in label: parts.append((label[a], label[b]))
    if not parts: bad.append("%s: no on-chip part found" % path)
    onchip = lambda i: any(a <= i < b for a, b in parts)
    host = {n for n, i in label.items() if not onchip(i)}
    for i, l in enumerate(lines):
        if "doblock" in l: bad.append("%s:%d: doblock: %s" % (path, i + 1, l.strip()))
    seen = 0
    for a, b in parts:
        ptr = set()             # registers holding a host address
        var = set()             # ... holding the on-chip address of such a variable
        for i in range(a, b):
            l = lines[i].strip()
            seen += 1
            for r in re.findall(r"\*(r\d+)", l):
                if r in ptr: bad.append("%s:%d: on-chip code goes to host memory: %s" % (path, i + 1, l))
            m = re.match(r"(?:if\s*\(\w+\)\s*)?(r\d+) = (.*)$", l)
            if m:
                d, src = m.groups()
                ld = re.match(r"\*(r\d+)", src)
                v = re.search(r"\((\w+) - (?:code_start|a_start)\)(?: \+ (\d+))?", src)
                isvar = bool(v and (v.group(1) in HOSTVARS or
                             (v.group(1) == "a_job" and int(v.group(2) or 0) >= 8)))
                if ld: isptr = ld.group(1) in var
                else:
                    regs = set(re.findall(r"\br\d+\b", src))
                    words = set(re.findall(r"\b[A-Za-z_]\w*\b", src)) - {"pc", "AddressPR"}
                    isptr = bool(regs & ptr) or bool(words & host)
                if l.startswith("if"): isptr = isptr or d in ptr
                (ptr.add if isptr else ptr.discard)(d)
                (var.add if isvar else var.discard)(d)
            elif l.startswith("call "):
                j = i - 1
                while j > a and not re.match(r"r1 = ", lines[j].strip()): j -= 1
                ptr -= {"r1", "r18"}
                if lines[j].strip() == "r1 = get_hist": ptr.add("r4")
    print("hostcheck %s: %d on-chip lines, %s" % (path, seen, "%d BAD" % len(bad) if bad else "none goes to host memory"))
    return bad

if __name__ == "__main__":
    bad = [b for p in sys.argv[1:] for b in check(p)]
    print("\n".join(bad)) if bad else None
    sys.exit(1 if bad or len(sys.argv) < 2 else 0)
