# AmiWave ARM renderer for the ZZ9000 (an AAR app): AmiWave.arm
# Needs arm-none-eabi-gcc and the AAR SDK (github.com/BlitterStudio/aar):
#   make -C arm AAR_SDK=/path/to/aar
AAR_SDK ?= /opt/aar
AAR_FREESTANDING := 1
APP := AmiWave
SRCS := awarm.c ../src/hqrender.c ../src/rgbgfx.c ../src/viz.c ../src/fontdata.c
CFLAGS += -I../src -Wno-error -w -std=gnu11 -O2
include $(AAR_SDK)/mk/aar.mk

../AmiWave.arm: build/a32/AmiWave.elf
	cp $< $@
