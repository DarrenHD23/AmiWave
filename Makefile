# AmiWave - build with the m68k-amigaos GCC cross compiler
#   make            -> AmiWave (68020-68060, no FPU needed)
#   make dist       -> AmiWave.lha / AmiWave.zip ready for the Amiga

CC      = m68k-amigaos-gcc
CPU     = -m68020-60 -mtune=68030
CFLAGS  = -O2 $(CPU) -noixemul -fomit-frame-pointer -Wall -Wno-pointer-sign \
          -Isrc -Ilibmad
MADFLAGS = -O2 $(CPU) -noixemul -fomit-frame-pointer -w \
          -DHAVE_CONFIG_H -DFPM_DEFAULT -Ilibmad
LDFLAGS = $(CPU) -noixemul -s

SRC = src/main.c src/player.c src/source.c src/playlist.c src/plwin.c src/vis.c \
      src/ppcdecoder.c src/dspvis.c src/rgbgfx.c src/hqrender.c src/fontdata.c \
      src/viz.c src/mp3info.c
MAD = libmad/bit.c libmad/fixed.c libmad/frame.c libmad/huffman.c \
      libmad/layer12.c libmad/layer3.c libmad/stream.c libmad/synth.c \
      libmad/timer.c libmad/version.c

OBJ = $(SRC:src/%.c=build/%.o) $(MAD:libmad/%.c=build/mad_%.o)

all: AmiWave

# PowerPC (WarpOS) decoder module, needs powerpc-linux-gnu-gcc
ppc:
	$(MAKE) -C ppc

AmiWave: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ)

build/%.o: src/%.c src/*.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

build/mad_%.o: libmad/%.c
	@mkdir -p build
	$(CC) $(MADFLAGS) -c -o $@ $<

dist: AmiWave
	rm -rf dist && mkdir -p dist/AmiWave
	cp AmiWave dist/AmiWave/
	cp AmiWave.ppc dist/AmiWave/ 2>/dev/null || echo "note: AmiWave.ppc not built (make ppc)"
	cp AmiWave.dsp dist/AmiWave/ 2>/dev/null || echo "note: AmiWave.dsp not built (dsp/build.sh)"
	cp README.md dist/AmiWave/AmiWave.readme
	cp extras/AmiWave.info dist/AmiWave/AmiWave.info 2>/dev/null || true
	cp extras/drawer.info dist/AmiWave.info 2>/dev/null || true
	cd dist && (lha ao5 ../AmiWave.lha AmiWave AmiWave.info 2>/dev/null || lha a ../AmiWave.lha AmiWave) || true
	cd dist && zip -qr ../AmiWave.zip AmiWave AmiWave.info 2>/dev/null || cd dist && zip -qr ../AmiWave.zip AmiWave

clean:
	rm -rf build dist AmiWave AmiWave.lha AmiWave.zip
	$(MAKE) -C ppc clean

.PHONY: all ppc dist clean
