#!/usr/bin/env python3
"""Turn the PowerPC shared object into AmiWave.ppc.

Layout (big endian): header (magic, version, entry, image_size, mem_size,
nrelocs), then nrelocs (offset, addend) pairs, then the image. The image
is the loadable segments from address 0; the loader writes base+addend
at base+offset for every pair (these are all R_PPC_RELATIVE relocations).
"""
import struct, subprocess, sys, re

so, out = sys.argv[1], sys.argv[2]
pfx = "powerpc-linux-gnu-"

def run(*a):
    return subprocess.run(a, check=True, capture_output=True, text=True).stdout

# segments
mem_size = 0
for line in run(pfx + "readelf", "-lW", so).splitlines():
    f = line.split()
    if f and f[0] == "LOAD":
        vaddr, memsz = int(f[2], 16), int(f[5], 16)
        mem_size = max(mem_size, vaddr + memsz)

# no text relocations allowed beyond RELATIVE
relocs = []
for line in run(pfx + "readelf", "-rW", so).splitlines():
    m = re.match(r"^([0-9a-f]{8})\s+[0-9a-f]+\s+(R_PPC_\w+)\s*(.*)$", line.strip())
    if not m:
        continue
    off, typ, rest = int(m.group(1), 16), m.group(2), m.group(3)
    if typ == "R_PPC_NONE":
        continue
    if typ != "R_PPC_RELATIVE":
        sys.exit("unsupported relocation %s at %08x: %s" % (typ, off, line))
    addend = int(rest.split()[-1], 16)
    relocs.append((off, addend))

entry = None
for line in run(pfx + "nm", so).splitlines():
    f = line.split()
    if len(f) == 3 and f[2] == "aw_ppc_entry":
        entry = int(f[0], 16)
if entry is None:
    sys.exit("no aw_ppc_entry")

subprocess.run([pfx + "objcopy", "-O", "binary",
                "--only-section=.text", "--only-section=.rodata*",
                "--only-section=.data*", "--only-section=.got*",
                "--only-section=.data.rel*", "--only-section=.sdata*",
                "--only-section=.dynamic", "--only-section=.text.entry",
                so, out + ".img"], check=True)
img = open(out + ".img", "rb").read()

# objcopy -O binary starts at the lowest selected section; find its address
lowest = None
for line in run(pfx + "readelf", "-SW", so).splitlines():
    m = re.match(r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-f]{8})\s+([0-9a-f]+)\s+([0-9a-f]+)\s+\S+\s+(\S*)", line)
    if not m:
        continue
    name, typ, addr, flags = m.group(1), m.group(2), int(m.group(3), 16), m.group(6)
    if "A" in flags and typ == "PROGBITS" and any(name.startswith(p) for p in
            (".text", ".rodata", ".data", ".got", ".sdata", ".dynamic")):
        lowest = addr if lowest is None else min(lowest, addr)
img = b"\0" * lowest + img

if len(img) > mem_size:
    mem_size = len(img)
import os, re
_h = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "awppc.h")).read()
version = int(re.search(r"#define AWPPC_VERSION\s+(\d+)", _h).group(1))
hdr = struct.pack(">6I", 0x41575050, version, entry, len(img), (mem_size + 31) & ~31, len(relocs))
body = b"".join(struct.pack(">II", o, a) for o, a in relocs)
open(out, "wb").write(hdr + body + img)
import os; os.remove(out + ".img")
print("%s: entry %#x, image %d bytes, memory %d bytes, %d relocations" %
      (out, entry, len(img), mem_size, len(relocs)))
