# AmiWave - one source tree, several Amiga-like systems
#
#   make                    classic 68k AmigaOS 3.x (68020-68060)
#   make TARGET=vampire     Apollo Vampire (68080)
#   make TARGET=emu68       Emu68 on the Raspberry Pi
#   make TARGET=os4         AmigaOS 4 (PowerPC)
#   make TARGET=morphos     MorphOS (PowerPC)
#   make TARGET=aros        AROS (x86-64; AROS_CC=i386-aros-gcc for 32-bit)
#   make TARGET=... dist    AmiWave-<target>.lha / .zip ready to copy over
#
# Every target needs its cross compiler on the PATH (the amigadev/crosstools
# Docker images have them).

TARGET ?= classic

COMMON  = -O2 -fomit-frame-pointer -Wall -Wno-pointer-sign -Isrc -Ilibmad
MADCOMMON = -O2 -fomit-frame-pointer -w -DHAVE_CONFIG_H -Ilibmad
DEFS    =
LIBS    =
STRIP   = -s

ifeq ($(TARGET),classic)
  CC      = m68k-amigaos-gcc
  # NB: no -mtune=68030 here. Tuning for anything but the 060 lets gcc use
  # the 32x32->64 multiply for divisions by constants, which the 68060
  # doesn't have: every one traps into 68060.library and costs ~100x.
  CPU     = -m68020-60
  MADCPU  = $(CPU)
  SYS     = -noixemul
  FPM     = -DFPM_DEFAULT -DAW_ASM060
  MADASM  = libmad/imdct060.S libmad/synth_a060.S
  SYNDEF  = -DAW_SYNTH060
  MADMORE = libmad/synth060.c
endif

ifeq ($(TARGET),vampire)
  CC      = m68k-amigaos-gcc
  # gcc versions with 68080 support get -m68080, the others the 060 model
  CPU    := $(shell echo 'int x;' | m68k-amigaos-gcc -m68080 -x c -c -o /dev/null - 2>/dev/null && echo -m68080 || echo -m68060)
  # the 080 has the 32x32->64 multiply the 060 lacks: the 040 model emits it
  MADCPU  = -m68040 -mtune=68060
  SYS     = -noixemul
  FPM     = -DFPM_64BIT -DOPT_ACCURACY
  DEFS    = -DAW_VAMPIRE
endif

ifeq ($(TARGET),emu68)
  CC      = m68k-amigaos-gcc
  # Emu68 presents a 68040; its JIT turns 64-bit multiplies into one ARM op
  CPU     = -m68040 -mtune=68040
  MADCPU  = $(CPU)
  SYS     = -noixemul
  FPM     = -DFPM_64BIT -DOPT_ACCURACY
  DEFS    = -DAW_EMU68
endif

ifeq ($(TARGET),os4)
  CC      = ppc-amigaos-gcc
  CPU     =
  MADCPU  =
  SYS     = -mcrt=newlib
  FPM     = -DFPM_64BIT -DOPT_ACCURACY
  DEFS    = -D__USE_INLINE__ -D__USE_OLD_TIMEVAL__
  LIBS    = -lauto
  # no -s: OS4's loader needs the symbol table for the relocations it keeps,
  # and a program linked with -s ends without a word before main()
  STRIP   =
endif

ifeq ($(TARGET),morphos)
  CC      = ppc-morphos-gcc
  CPU     =
  MADCPU  =
  SYS     = -noixemul
  FPM     = -DFPM_64BIT -DOPT_ACCURACY
  # https:// through MorphOS 3.20's openssl4.library (the SDK has it)
  ifneq ($(wildcard /opt/ppc-morphos/ppc-morphos/lib/libnix/libssl_sharedext.a),)
    DEFS += -DAW_HAVE_MOSSL
    LIBS += -lssl_sharedext -lcrypto_sharedext
  endif
endif

ifeq ($(TARGET),aros)
  AROS_CC ?= x86_64-aros-gcc
  # the amigadev image has the SDK here, not where its gcc looks
  AROS_SYSROOT ?= $(dir $(shell which $(AROS_CC) 2>/dev/null))..
  CC      = $(AROS_CC)
  CPU     =
  MADCPU  =
  SYS     = --sysroot=$(AROS_SYSROOT)
  FPM     = -DFPM_64BIT -DOPT_ACCURACY
endif

ifndef CC
  $(error unknown TARGET $(TARGET): classic vampire emu68 os4 morphos aros)
endif

# the version strings: the build's date and which archive it is
AW_DATE := $(shell date +%d.%m.%Y)
# (and which commit: several builds can have the same date)
AW_COMMIT := $(shell c="$$GITHUB_SHA"; [ -n "$$c" ] || c=$$(git rev-parse HEAD 2>/dev/null); echo "$${c:-local}" | cut -c1-7)
CFLAGS   = $(COMMON) $(CPU) $(SYS) $(DEFS) $(SYNDEF) -DAW_DATE=\"$(AW_DATE)\" -DAW_BUILD=\"\ $(TARGET)\ $(AW_COMMIT)\"
MADFLAGS = $(MADCOMMON) $(MADCPU) $(SYS) $(FPM)
LDFLAGS  = $(CPU) $(SYS) $(STRIP)

SRC = src/main.c src/player.c src/source.c src/playlist.c src/plwin.c src/vis.c \
      src/ppcdecoder.c src/dspvis.c src/dspmp3.c src/rgbgfx.c src/hqrender.c src/fontdata.c \
      src/viz.c src/mp3info.c src/mhi.c src/mp3spec.c \
      src/radio.c src/radiowin.c src/tls.c src/zz9k.c src/cardin.c src/armgfx.c \
      src/skin.c src/skinwin.c src/inflate.c src/paula2ahi.c src/paula.c src/envwin.c src/logwin.c
MAD = libmad/bit.c libmad/fixed.c libmad/frame.c libmad/huffman.c \
      libmad/layer12.c libmad/layer3.c libmad/stream.c libmad/synth.c \
      libmad/timer.c libmad/version.c $(MADMORE)

# https:// for the 68k and AmigaOS 4 builds: the AmiSSL 5 SDK's
# Developer drawer (tools/getamissl.sh fetches it)
# the program's icon: a PNG icon where Workbench reads those, else the
# classic icon with a GlowIcon (OS 3.5 and on) after it
# (AmigaOS 4 gets the GlowIcons too: its Workbench showed the PNG ones as
# plain pictures and wouldn't start the program from them)
ifneq ($(filter $(TARGET),morphos aros),)
  ICON = extras/AmiWave-png.info
  DRAWER_ICON = extras/drawer-png.info
else
  ICON = extras/AmiWave-glow.info
  DRAWER_ICON = extras/drawer-glow.info
endif

AMISSL ?=
ifneq ($(AMISSL),)
ifneq ($(wildcard $(AMISSL)/include/openssl/ssl.h),)
ifneq ($(filter $(TARGET),classic vampire emu68 os4),)
  CFLAGS += -DAW_HAVE_AMISSL
  AMISSL_INC = -I$(AMISSL)/include
endif
endif
endif

# Drawing on the ZZ9000's ARM (classic build): the AAR SDK's client headers
# (github.com/BlitterStudio/aar, MIT). The ARM app itself is arm/Makefile.
AAR ?=
ifneq ($(AAR),)
ifneq ($(wildcard $(AAR)/client/include/proto/aar.h),)
ifeq ($(TARGET),classic)
  CFLAGS += -DAW_HAVE_AAR
  AAR_INC = -I$(AAR)/client/include -I$(AAR)/include
endif
endif
endif

B   = build/$(TARGET)
OBJ = $(SRC:src/%.c=$(B)/%.o) $(MAD:libmad/%.c=$(B)/mad_%.o) $(MADASM:libmad/%.S=$(B)/mad_%.o)
EXE = $(B)/AmiWave

all: $(EXE)

# PowerPC (WarpOS) decoder module for the classic build, needs powerpc-linux-gnu-gcc
ppc:
	$(MAKE) -C ppc

# Parts that aren't time-critical (window handling, menus, skins, the
# playlist and radio windows, stream set-up) are built for size on the 68k
# builds; the decoder, the drawing and the player's loops stay at -O2.
ifneq ($(filter $(TARGET),classic vampire emu68),)
SMALL = main skinwin plwin radio radiowin envwin logwin skin source tls cardin mp3info playlist
$(SMALL:%=$(B)/%.o): COMMON = -Os -fomit-frame-pointer -Wall -Wno-pointer-sign -Isrc -Ilibmad
endif

# (the link map turns a crash's offset in T:AmiWave.log into a function)
$(EXE): $(OBJ)
	$(CC) $(LDFLAGS) -Wl,-Map,$(B)/AmiWave.map -o $@ $(OBJ) $(LIBS)

# the meters (DSP, ARM and FPGA temperature: classic builds; PPC: classic, OS4, MorphOS)
$(B)/DSPMonitor: tools/meter.c src/meter.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -DMETER_DSP -o $@ tools/meter.c
# the Fractals, moving to AmiWave's beat (classic): worked out by the DSP3210,
# the ZZ9000's ARM, or the 68k (with its FPU if there is one: only
# fractalfpu.c has FPU instructions)
FRACTAL_SRC = tools/fractals.c tools/fractalsys.h tools/fractal.h tools/fractalview.h tools/fractalcalc.h src/meter.h src/tables.h
$(B)/DSPFractal: $(FRACTAL_SRC)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -DFRACTAL_DSP -o $@ tools/fractals.c
$(B)/ARMFractal: $(FRACTAL_SRC) src/armgfx.c src/armgfx.h src/awarm.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(AAR_INC) $(LDFLAGS) -DFRACTAL_ARM -o $@ tools/fractals.c src/armgfx.c
# (classic: WarpOS, with PPCFractal.ppc; OS4 and MorphOS: by itself)
$(B)/PPCFractal: $(FRACTAL_SRC) tools/fractalpic.h src/warpos.h src/awppc.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -DFRACTAL_PPC -o $@ tools/fractals.c $(LIBS)
$(B)/fractalfpu.o: tools/fractalfpu.c $(FRACTAL_SRC)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -m68881 -c -o $@ tools/fractalfpu.c
$(B)/Fractal68k: $(FRACTAL_SRC) $(B)/fractalfpu.o
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -DFRACTAL_68K -o $@ tools/fractals.c $(B)/fractalfpu.o
# DSP Galaxy: stars that pull on each other, on the DSP3210 (classic)
GALAXY_SRC = tools/galaxy.h tools/fractal.h src/meter.h src/tables.h src/bigstack.h
$(B)/DSPGalaxy: tools/galaxy.c tools/fractalsys.h $(GALAXY_SRC)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/galaxy.c
$(B)/GalaxyCheck: tools/galaxycheck.c $(GALAXY_SRC)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/galaxycheck.c
# the 68060 synthesis against libmad's, to run under vamos (CI)
$(B)/SynthCheck: tools/synthcheck.c $(MAD:libmad/%.c=$(B)/mad_%.o) $(MADASM:libmad/%.S=$(B)/mad_%.o)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^
# the Fractals' sums as this compiler makes them, to run under vamos (CI)
$(B)/FractalCheck: tools/fractalcheck.c $(FRACTAL_SRC)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/fractalcheck.c
# Executive's ALoad in colours (classic; MUI)
$(B)/ALoadColour: tools/aload.c tools/aloadgraph.h src/awversion.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/aload.c
$(B)/ARMMonitor: tools/meter.c src/meter.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(AAR_INC) $(LDFLAGS) -DMETER_ARM -o $@ tools/meter.c

$(B)/PPCMonitor: tools/meter.c src/meter.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -DMETER_PPC -o $@ tools/meter.c $(LIBS)

$(B)/FPGATempMonitor: tools/meter.c src/meter.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -DMETER_TEMP -o $@ tools/meter.c

# MHITest: does an MHI driver start a decoder? (classic builds)
$(B)/MHITest: tools/mhitest.c src/mhi.c src/mhi.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/mhitest.c src/mhi.c

# DSPTest: AmiWave's MP3 synthesis on the DSP3210, checked against libmad (classic)
# (libmad's synthesis here the accurate kind, 64-bit sums, to check against)
$(B)/mad_synth_ref.o: libmad/synth.c
	@mkdir -p $(B)
	$(CC) $(MADCOMMON) $(MADCPU) $(SYS) -DFPM_64BIT -DOPT_ACCURACY -c -o $@ $<
$(B)/DSPTest: tools/dsptest.c $(B)/dspmp3.o $(B)/mad_synth_ref.o
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/dsptest.c $(B)/dspmp3.o $(B)/mad_synth_ref.o

# MemSpeed: how fast Chip, Fast and motherboard RAM are (classic builds)
$(B)/MemSpeed: tools/memspeed.c
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tools/memspeed.c

# AmiSSL's own headers must win over the (older) ones in the toolchain
$(B)/tls.o: CFLAGS += $(AMISSL_INC)
$(B)/armgfx.o: CFLAGS += $(AAR_INC)

$(B)/%.o: src/%.c src/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -c -o $@ $<

$(B)/mad_%.o: libmad/%.c
	@mkdir -p $(B)
	$(CC) $(MADFLAGS) -c -o $@ $<

# 68060 code generated by tools/gen060.py and gensynth060.py (the classic build)
$(B)/mad_%.o: libmad/%.S
	@mkdir -p $(B)
	$(CC) $(MADCPU) -c -o $@ $<

# the archive: AmiWave-<target>.lha and .zip, each holding an AmiWave drawer
DIST = dist/$(TARGET)
dist: $(EXE)
	rm -rf $(DIST) && mkdir -p $(DIST)/AmiWave
	cp $(EXE) $(DIST)/AmiWave/AmiWave
	if [ "$(TARGET)" = classic ]; then \
	  $(MAKE) TARGET=$(TARGET) $(B)/MHITest && cp $(B)/MHITest $(DIST)/AmiWave/ || echo "note: MHITest not built"; \
	  $(MAKE) TARGET=$(TARGET) $(B)/MemSpeed && cp $(B)/MemSpeed $(DIST)/AmiWave/ || echo "note: MemSpeed not built"; \
	  $(MAKE) TARGET=$(TARGET) $(B)/DSPTest && cp $(B)/DSPTest $(DIST)/AmiWave/ || echo "note: DSPTest not built"; \
	  $(MAKE) TARGET=$(TARGET) AAR=$(AAR) $(B)/DSPMonitor && cp $(B)/DSPMonitor $(DIST)/AmiWave/ || echo "note: DSPMonitor not built"; \
	  if [ -f DSPFractal.dsp ]; then $(MAKE) TARGET=$(TARGET) $(B)/DSPFractal && cp $(B)/DSPFractal DSPFractal.dsp $(DIST)/AmiWave/ || echo "note: DSPFractal not built"; fi; \
	  if [ -f DSPGalaxy.dsp ]; then $(MAKE) TARGET=$(TARGET) $(B)/DSPGalaxy && cp $(B)/DSPGalaxy DSPGalaxy.dsp $(DIST)/AmiWave/ || echo "note: DSPGalaxy not built"; fi; \
	  $(MAKE) TARGET=$(TARGET) $(B)/Fractal68k && cp $(B)/Fractal68k $(DIST)/AmiWave/ || echo "note: Fractal68k not built"; \
	  if [ -f PPCFractal.ppc ]; then $(MAKE) TARGET=$(TARGET) $(B)/PPCFractal && cp $(B)/PPCFractal PPCFractal.ppc $(DIST)/AmiWave/ || echo "note: PPCFractal not built"; fi; \
	  if [ -n "$(AAR_INC)" ] && [ -f ARMFractal.arm ]; then $(MAKE) TARGET=$(TARGET) AAR=$(AAR) $(B)/ARMFractal && cp $(B)/ARMFractal ARMFractal.arm $(DIST)/AmiWave/ || echo "note: ARMFractal not built"; fi; \
	  $(MAKE) TARGET=$(TARGET) $(B)/ALoadColour && cp $(B)/ALoadColour $(DIST)/AmiWave/ || echo "note: ALoadColour not built"; \
	  $(MAKE) TARGET=$(TARGET) $(B)/PPCMonitor && cp $(B)/PPCMonitor $(DIST)/AmiWave/ || echo "note: PPCMonitor not built"; \
	  $(MAKE) TARGET=$(TARGET) $(B)/FPGATempMonitor && cp $(B)/FPGATempMonitor $(DIST)/AmiWave/ || echo "note: FPGATempMonitor not built"; \
	  if [ -n "$(AAR_INC)" ]; then $(MAKE) TARGET=$(TARGET) AAR=$(AAR) $(B)/ARMMonitor && cp $(B)/ARMMonitor $(DIST)/AmiWave/ || echo "note: ARMMonitor not built"; fi; \
	  cp AmiWave.ppc $(DIST)/AmiWave/ 2>/dev/null || echo "note: AmiWave.ppc not built (make ppc)"; \
	  cp AmiWave.dsp $(DIST)/AmiWave/ 2>/dev/null || echo "note: AmiWave.dsp not built (dsp/build.sh)"; \
	  cp MemSpeed.dsp $(DIST)/AmiWave/ 2>/dev/null || echo "note: MemSpeed.dsp not built (dsp/build.sh)"; \
	  cp AmiWaveMP3.dsp $(DIST)/AmiWave/ 2>/dev/null || echo "note: AmiWaveMP3.dsp not built (dsp/build.sh)"; \
	  cp AmiWaveMP3h.dsp $(DIST)/AmiWave/ 2>/dev/null || echo "note: AmiWaveMP3h.dsp not built (dsp/build.sh)"; \
	  cp AmiWave.arm $(DIST)/AmiWave/ 2>/dev/null || echo "note: AmiWave.arm not built (arm/Makefile)"; \
	fi
	if [ "$(TARGET)" = os4 ] || [ "$(TARGET)" = morphos ]; then \
	  $(MAKE) TARGET=$(TARGET) $(B)/PPCFractal && cp $(B)/PPCFractal $(DIST)/AmiWave/ || echo "note: PPCFractal not built"; \
	  $(MAKE) TARGET=$(TARGET) $(B)/PPCMonitor && cp $(B)/PPCMonitor $(DIST)/AmiWave/ || echo "note: PPCMonitor not built"; \
	fi
	mkdir -p $(DIST)/AmiWave/skins && cp skins/*.wsz $(DIST)/AmiWave/skins/
	cp $(DRAWER_ICON) $(DIST)/AmiWave/skins.info 2>/dev/null || true
	# the manual: README.md as plain text (tools/mkreadme.py)
	cp docs/AmiWave.readme $(DIST)/AmiWave/AmiWave.readme
	cp $(ICON) $(DIST)/AmiWave/AmiWave.info 2>/dev/null || true
	[ ! -f $(DIST)/AmiWave/DSPMonitor ] || cp extras/DSPMonitor-glow.info $(DIST)/AmiWave/DSPMonitor.info
	[ ! -f $(DIST)/AmiWave/ARMMonitor ] || cp extras/ARMMonitor-glow.info $(DIST)/AmiWave/ARMMonitor.info
	[ ! -f $(DIST)/AmiWave/PPCMonitor ] || cp extras/PPCMonitor-glow.info $(DIST)/AmiWave/PPCMonitor.info
	[ ! -f $(DIST)/AmiWave/FPGATempMonitor ] || cp extras/FPGATempMonitor-glow.info $(DIST)/AmiWave/FPGATempMonitor.info
	[ ! -f $(DIST)/AmiWave/ALoadColour ] || cp extras/ALoadColour-glow.info $(DIST)/AmiWave/ALoadColour.info
	[ ! -f $(DIST)/AmiWave/DSPFractal ] || cp extras/DSPFractal-glow.info $(DIST)/AmiWave/DSPFractal.info
	[ ! -f $(DIST)/AmiWave/DSPGalaxy ] || cp extras/DSPGalaxy-glow.info $(DIST)/AmiWave/DSPGalaxy.info
	[ ! -f $(DIST)/AmiWave/ARMFractal ] || cp extras/ARMFractal-glow.info $(DIST)/AmiWave/ARMFractal.info
	[ ! -f $(DIST)/AmiWave/PPCFractal ] || cp extras/PPCFractal-glow.info $(DIST)/AmiWave/PPCFractal.info
	[ ! -f $(DIST)/AmiWave/Fractal68k ] || cp extras/Fractal68k-glow.info $(DIST)/AmiWave/Fractal68k.info
	cp $(DRAWER_ICON) $(DIST)/AmiWave.info 2>/dev/null || true
	# files only, no directory entries: Unix lha writes those as -lhd-
	# headers, which some Amiga LhA versions unpack as an empty file named
	# after the drawer (and then can't make the drawer)
	rm -f AmiWave-$(TARGET).lha
	cd $(DIST) && (find AmiWave AmiWave.info -type f | sort | tr '\n' '\0' | \
	               xargs -0 lha ao5 ../../AmiWave-$(TARGET).lha >/dev/null 2>&1 || true)
	lha v AmiWave-$(TARGET).lha 2>/dev/null || true
	cd $(DIST) && zip -qr ../../AmiWave-$(TARGET).zip AmiWave AmiWave.info
	# Aminet: the readme that goes with AmiWave-$(TARGET).lha (tools/mkaminet.py)
	cp aminet/AmiWave-$(TARGET).readme . 2>/dev/null || true

clean:
	rm -rf build dist AmiWave-*.lha AmiWave-*.zip AmiWave-*.readme
	$(MAKE) -C ppc clean

.PHONY: all ppc dist clean
