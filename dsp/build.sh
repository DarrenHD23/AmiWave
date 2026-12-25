#!/bin/sh
# Builds AmiWave.dsp with the AT&T d32 tools (Amiga programs, from
# github.com/realA10001986/Amiga) run under vamos (pip install amitools
# machine68k), and checks the program in the d32sim simulator.
#   dsp/build.sh <dir with d32as, d32ld, d32sim>
set -e
TOOLS=$(cd "$1" && pwd)
ROOT=$(cd "$(dirname "$0")/.." && pwd)
W=$(mktemp -d)
mkdir -p "$W/env" "$W/troot"
ln -s "$TOOLS" "$W/troot/bin"
for v in DSP3210_Tools DSP3210_Libraries DSP3210_Aux; do printf 'dsp:bin' > "$W/env/$v"; done
V="vamos -q -s 256 -V dsp:$W/troot -V envv:$W/env -a env:envv: --"

python3 "$ROOT/tools/gendspvis.py" > "$W/vis.s"
python3 "$ROOT/tools/gendspvis.py" --sim > "$W/vissim.s"
cp "$ROOT/dsp/simstub.s" "$ROOT/dsp/sim.ifile" "$ROOT/dsp/probe.s" "$W/"
cd "$W"
$V dsp:bin/d32as -a32 vis.s -o vis.o
$V dsp:bin/d32ld -r vis.o -o AmiWave.dsp
$V dsp:bin/d32as -a32 vissim.s -o vissim.o
$V dsp:bin/d32as -a32 simstub.s -o simstub.o
$V dsp:bin/d32ld simstub.o vissim.o sim.ifile -o vissim.x
$V dsp:bin/d32as -a32 probe.s -o probe.o
$V dsp:bin/d32ld -r probe.o -o MemSpeed.dsp
test -s AmiWave.dsp && test -s vissim.x && test -s MemSpeed.dsp
python3 "$ROOT/dsp/simtest.py" "$W" "$V"
cp AmiWave.dsp "$ROOT/AmiWave.dsp"
cp MemSpeed.dsp "$ROOT/MemSpeed.dsp"
echo "AmiWave.dsp: $(wc -c < AmiWave.dsp) bytes"
