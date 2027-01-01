# AmiWave ARM renderer for the ZZ9000 (an AAR app): AmiWave.arm,
# and with FRACTAL=1 ARM Fractal's: ARMFractal.arm
# Needs arm-none-eabi-gcc and the AAR SDK (github.com/BlitterStudio/aar):
#   make -C arm AAR_SDK=/path/to/aar
AAR_SDK ?= /opt/aar
AAR_FREESTANDING := 1
ifeq ($(FRACTAL),1)
APP := ARMFractal
SRCS := awarm.c
CFLAGS += -DAW_FRACTAL -ffast-math
else
APP := AmiWave
SRCS := awarm.c ../src/hqrender.c ../src/rgbgfx.c ../src/viz.c ../src/fontdata.c ../src/inflate.c
endif
CFLAGS += -I../src -Wno-error -w -std=gnu11 -O2
# awarm.c has its own malloc, calloc and strlen: without these GCC makes
# calloc's malloc + memset into a call to calloc, which never returns
CFLAGS += -fno-builtin-malloc -fno-tree-loop-distribute-patterns
include $(AAR_SDK)/mk/aar.mk

../AmiWave.arm: build/a32/AmiWave.elf
	cp $< $@
