# AmiWave desktop (Windows, macOS, Linux) - SDL2 + libcurl
# make                  Linux / MSYS2 MinGW64 (Windows)
# make MAC=1 ARCH="-arch x86_64 -arch arm64"   macOS
CC      ?= cc
B       = build
TOP     = ..
CFLAGS  = -O2 -Wall -Wno-pointer-sign -Wno-unused-function -I. -I$(TOP)/src -I$(TOP)/libmad $(ARCH) \
          $(shell sdl2-config --cflags) $(shell curl-config --cflags 2>/dev/null)
MADFLAGS = -O2 -w -DHAVE_CONFIG_H -DFPM_64BIT -DOPT_ACCURACY -I$(TOP)/libmad $(ARCH)
LIBS    = $(shell sdl2-config --libs) $(shell curl-config --libs 2>/dev/null || echo -lcurl) -lm

ifeq ($(OS),Windows_NT)
  EXE   = AmiWave.exe
  LIBS  += -lcomdlg32 -mwindows
  RES   = $(B)/res.o
else
  EXE   = amiwave
endif
ifdef MAC
  # SDL2.framework (universal) in FW; the system's libcurl
  FW    ?= frameworks
  EXE   = amiwave
  MOBJ  = $(B)/dmac.o
  CFLAGS = -O2 -Wall -Wno-pointer-sign -Wno-unused-function -I. -I$(TOP)/src -I$(TOP)/libmad $(ARCH) \
           -F$(FW) -I$(FW)/SDL2.framework/Headers -mmacosx-version-min=10.13
  LIBS  = -F$(FW) -framework SDL2 -Wl,-rpath,@executable_path/../Frameworks -lcurl \
          -framework Cocoa
  MADFLAGS += -mmacosx-version-min=10.13
endif

SRC  = dmain.c dplayer.c dsource.c dradio.c dtext.c dfiles.c dandroid.c
SHARED = hqrender.c rgbgfx.c viz.c vis.c skin.c skinwin.c inflate.c fontdata.c mp3info.c
MAD  = bit.c fixed.c frame.c huffman.c layer12.c layer3.c stream.c synth.c timer.c version.c
OBJ  = $(SRC:%.c=$(B)/%.o) $(SHARED:%.c=$(B)/s_%.o) $(MAD:%.c=$(B)/mad_%.o) $(MOBJ) $(RES)

$(EXE): $(OBJ)
	$(CC) $(ARCH) -o $@ $(OBJ) $(LIBS)

$(B)/%.o: %.c aw.h | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/s_%.o: $(TOP)/src/%.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/mad_%.o: $(TOP)/libmad/%.c | $(B)
	$(CC) $(MADFLAGS) -c -o $@ $<
$(B)/dmac.o: dmac.m | $(B)
	$(CC) $(ARCH) -fobjc-arc -mmacosx-version-min=10.13 -c -o $@ $<
$(B)/res.o: amiwave.rc icon/amiwave.ico | $(B)
	windres -o $@ amiwave.rc
$(B):
	mkdir -p $(B)
clean:
	rm -rf $(B) $(EXE) amiwave AmiWave.exe
.PHONY: clean
