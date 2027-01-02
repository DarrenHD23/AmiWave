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
python3 "$ROOT/tools/gendspmp3.py" > "$W/mp3.s"
python3 "$ROOT/tools/gendspmp3.py" --sim > "$W/mp3sim.s"
python3 "$ROOT/tools/gendspmp3.py" --half > "$W/mp3h.s"
python3 "$ROOT/tools/gendspmp3.py" --half --sim > "$W/mp3simh.s"
python3 "$ROOT/tools/gendspjulia.py" > "$W/julia.s"
python3 "$ROOT/tools/gendspjulia.py" --sim > "$W/juliasim.s"
python3 "$ROOT/tools/gendspgalaxy.py" > "$W/galaxy.s"
python3 "$ROOT/tools/gendspgalaxy.py" --sim > "$W/galaxysim.s"
# nothing that runs on-chip may touch host memory itself (STATUS.doc)
python3 "$ROOT/dsp/hostcheck.py" "$W/vis.s" "$W/mp3.s" "$W/mp3h.s" "$W/julia.s" "$W/galaxy.s"
cp "$ROOT/dsp/simstub.s" "$ROOT/dsp/sim.ifile" "$ROOT/dsp/probe.s" "$W/"
cd "$W"
$V dsp:bin/d32as -a32 vis.s -o vis.o
$V dsp:bin/d32ld -r vis.o -o AmiWave.dsp
$V dsp:bin/d32as -a32 vissim.s -o vissim.o
$V dsp:bin/d32as -a32 simstub.s -o simstub.o
$V dsp:bin/d32ld simstub.o vissim.o sim.ifile -o vissim.x
$V dsp:bin/d32as -a32 mp3.s -o mp3.o
$V dsp:bin/d32ld -r mp3.o -o AmiWaveMP3.dsp
sed 's/vismain/mp3main/' simstub.s > mp3stub.s
$V dsp:bin/d32as -a32 mp3stub.s -o mp3stub.o
$V dsp:bin/d32as -a32 mp3sim.s -o mp3sim.o
$V dsp:bin/d32ld mp3stub.o mp3sim.o sim.ifile -o mp3sim.x
$V dsp:bin/d32as -a32 mp3h.s -o mp3h.o
$V dsp:bin/d32ld -r mp3h.o -o AmiWaveMP3h.dsp
$V dsp:bin/d32as -a32 mp3simh.s -o mp3simh.o
$V dsp:bin/d32ld mp3stub.o mp3simh.o sim.ifile -o mp3simh.x
$V dsp:bin/d32as -a32 probe.s -o probe.o
$V dsp:bin/d32ld -r probe.o -o MemSpeed.dsp
$V dsp:bin/d32as -a32 julia.s -o julia.o
$V dsp:bin/d32ld -r julia.o -o DSPFractal.dsp
sed 's/vismain/juliamain/' simstub.s > juliastub.s
$V dsp:bin/d32as -a32 juliastub.s -o juliastub.o
$V dsp:bin/d32as -a32 juliasim.s -o juliasim.o
$V dsp:bin/d32ld juliastub.o juliasim.o sim.ifile -o juliasim.x
test -s DSPFractal.dsp && test -s juliasim.x
$V dsp:bin/d32as -a32 galaxy.s -o galaxy.o
$V dsp:bin/d32ld -r galaxy.o -o DSPGalaxy.dsp
sed 's/vismain/galaxymain/' simstub.s > galaxystub.s
$V dsp:bin/d32as -a32 galaxystub.s -o galaxystub.o
$V dsp:bin/d32as -a32 galaxysim.s -o galaxysim.o
$V dsp:bin/d32ld galaxystub.o galaxysim.o sim.ifile -o galaxysim.x
test -s DSPGalaxy.dsp && test -s galaxysim.x
test -s AmiWave.dsp && test -s vissim.x && test -s MemSpeed.dsp && test -s AmiWaveMP3.dsp && test -s AmiWaveMP3h.dsp
python3 "$ROOT/dsp/simtest.py" "$W" "$V"
python3 "$ROOT/dsp/mp3test.py" "$W" "$V" "$ROOT"
AW_HALF=1 python3 "$ROOT/dsp/mp3test.py" "$W" "$V" "$ROOT"
python3 "$ROOT/dsp/mp3atest.py" "$W" "$V" "$ROOT"
AW_HALF=1 python3 "$ROOT/dsp/mp3atest.py" "$W" "$V" "$ROOT"
python3 "$ROOT/dsp/juliatest.py" "$W" "$V"
python3 "$ROOT/dsp/galaxytest.py" "$W" "$V"
# the Fractals' sums on this machine
gcc -Wall -O1 -fsanitize=address,undefined -I"$ROOT/src" -o fractaltest "$ROOT/dsp/fractaltest.c" -lm
./fractaltest
gcc -Wall -Wno-format-extra-args -fsanitize=address,undefined -o idletest "$ROOT/dsp/idletest.c"
./idletest
cp DSPFractal.dsp "$ROOT/DSPFractal.dsp"
cp DSPGalaxy.dsp "$ROOT/DSPGalaxy.dsp"
cp AmiWave.dsp "$ROOT/AmiWave.dsp"
cp MemSpeed.dsp "$ROOT/MemSpeed.dsp"
cp AmiWaveMP3.dsp "$ROOT/AmiWaveMP3.dsp"
cp AmiWaveMP3h.dsp "$ROOT/AmiWaveMP3h.dsp"
echo "AmiWave.dsp: $(wc -c < AmiWave.dsp) bytes"
