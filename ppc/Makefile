# AmiWave PowerPC decoder module for WarpOS (AmiWave.ppc)
# Built with a standard powerpc-linux-gnu GCC as a position-independent
# blob; tools/mkblob.py turns it into the module file the 68k side loads.

PPCCC   ?= powerpc-linux-gnu-gcc
PPCFLAGS = -O2 -mcpu=603e -mtune=604e -fPIC -fvisibility=hidden -ffreestanding \
           -fno-stack-protector -fno-asynchronous-unwind-tables -msdata=none \
           -mno-strict-align -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -w -DHAVE_CONFIG_H -DFPM_64BIT -DOPT_ACCURACY \
           -I../libmad -I../src
MAD = bit fixed frame huffman layer12 layer3 stream synth timer version
OBJ = entry.o ppcdec.o libc.o $(MAD:%=mad_%.o)

all: ../AmiWave.ppc

ppcdec.so: $(OBJ)
	$(PPCCC) -shared -nostdlib -Wl,-Bsymbolic -Wl,--no-undefined -Wl,-z,notext \
	  -Wl,-e,aw_ppc_entry -Wl,--hash-style=sysv -Wl,-z,max-page-size=4096 -Wl,-z,common-page-size=4096 -Wl,-z,norelro -o $@ $(OBJ) -lgcc

../AmiWave.ppc: ppcdec.so ../tools/mkblob.py
	python3 ../tools/mkblob.py ppcdec.so $@

entry.o: entry.S
	$(PPCCC) $(PPCFLAGS) -c -o $@ $<
%.o: %.c ../src/awppc.h
	$(PPCCC) $(PPCFLAGS) -c -o $@ $<
mad_%.o: ../libmad/%.c
	$(PPCCC) $(PPCFLAGS) -c -o $@ $<

clean:
	rm -f *.o *.so ../AmiWave.ppc

.PHONY: all clean
