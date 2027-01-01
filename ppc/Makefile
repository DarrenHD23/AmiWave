# AmiWave PowerPC module for WarpOS (AmiWave.ppc): the MP3 decoder and the
# smooth renderer
# Built with a standard powerpc-linux-gnu GCC as a position-independent
# blob; tools/mkblob.py turns it into the module file the 68k side loads.

PPCCC   ?= powerpc-linux-gnu-gcc
PPCFLAGS = -O2 -mcpu=603e -mtune=604e -fPIC -fvisibility=hidden -ffreestanding \
           -fno-stack-protector -fno-asynchronous-unwind-tables -msdata=none \
           -mno-strict-align -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -w -DHAVE_CONFIG_H -DFPM_64BIT -DOPT_ACCURACY \
           -I../libmad -I../src
MAD = bit fixed frame huffman layer12 layer3 stream synth timer version
GFX = hqrender rgbgfx viz fontdata inflate
OBJ = entry.o ppcdec.o ppcgfx.o libc.o $(MAD:%=mad_%.o) $(GFX:%=gfx_%.o)

all: ../AmiWave.ppc ../PPCFractal.ppc

ppcdec.so: $(OBJ)
	$(PPCCC) -shared -nostdlib -Wl,-Bsymbolic -Wl,--no-undefined -Wl,-z,notext \
	  -Wl,-e,aw_ppc_entry -Wl,--hash-style=sysv -Wl,-z,max-page-size=4096 -Wl,-z,common-page-size=4096 -Wl,-z,norelro -o $@ $(OBJ) -lgcc

../AmiWave.ppc: ppcdec.so ../tools/mkblob.py
	python3 ../tools/mkblob.py ppcdec.so $@

# PPC Fractal's sums and pictures (floats; multiply-adds where it can)
LINK = $(PPCCC) -shared -nostdlib -Wl,-Bsymbolic -Wl,--no-undefined -Wl,-z,notext \
	  -Wl,-e,aw_ppc_entry -Wl,--hash-style=sysv -Wl,-z,max-page-size=4096 -Wl,-z,common-page-size=4096 -Wl,-z,norelro
ppcfractal.so: entry.o fractal.o libc.o
	$(LINK) -o $@ entry.o fractal.o libc.o -lgcc
fractal.o: ../tools/fractal.h ../tools/fractalcalc.h ../tools/fractalpic.h
../PPCFractal.ppc: ppcfractal.so ../tools/mkblob.py
	python3 ../tools/mkblob.py ppcfractal.so $@

entry.o: entry.S
	$(PPCCC) $(PPCFLAGS) -c -o $@ $<
%.o: %.c ../src/awppc.h
	$(PPCCC) $(PPCFLAGS) -c -o $@ $<
gfx_%.o: ../src/%.c ../src/*.h
	$(PPCCC) $(PPCFLAGS) -c -o $@ $<
mad_%.o: ../libmad/%.c
	$(PPCCC) $(PPCFLAGS) -c -o $@ $<

clean:
	rm -f *.o *.so ../AmiWave.ppc ../PPCFractal.ppc

.PHONY: all clean
