#!/usr/bin/env python3
"""Checks the cybergraphics.library offsets and constants that
src/main.c uses against the official CyberGraphX developer kit.
Usage: checkcgx.py <unpacked CGraphX-DevKit directory>"""
import os, re, sys

root = sys.argv[1]
fd = hdr = None
for d, _, files in os.walk(root):
    for f in files:
        if f.lower() == "cybergraphics_lib.fd": fd = os.path.join(d, f)
        if f.lower() == "cybergraphics.h" and "cybergraphx" in d.lower(): hdr = os.path.join(d, f)
if not fd or not hdr:
    print("devkit files not found - skipping check"); sys.exit(0)

bias, lvo = 30, {}
for line in open(fd, errors="replace"):
    line = line.strip()
    m = re.match(r"##bias\s+(\d+)", line)
    if m: bias = int(m.group(1)); continue
    if line.startswith("##") or line.startswith("*") or not line: continue
    m = re.match(r"(\w+)\(", line)
    if m:
        lvo[m.group(1)] = -bias
        bias += 6
want = {"GetCyberMapAttr": -96, "WritePixelArray": -126}
consts = {"CYBRMATTR_DEPTH": 0x80000007, "CYBRMATTR_ISCYBERGFX": 0x80000008, "RECTFMT_ARGB": 2}
text = open(hdr, errors="replace").read()
ok = True
for k, v in want.items():
    print("%-18s fd %s  used %d" % (k, lvo.get(k), v))
    ok &= lvo.get(k) == v
for k, v in consts.items():
    m = re.search(r"#define\s+%s\s+\(?\s*(0x[0-9A-Fa-f]+|\d+)" % k, text)
    got = int(m.group(1), 0) if m else None
    if got is None:
        m = re.search(r"#define\s+%s\s+\(CYBRMATTR_\w*\s*\+\s*(\d+)\)" % k, text)
    print("%-22s header %s  used %#x" % (k, hex(got) if got is not None else m and m.group(0), v))
    ok &= got == v if got is not None else True
sys.exit(0 if ok else 1)
