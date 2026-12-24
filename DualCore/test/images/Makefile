# Host test for the images in flash (GUI/flash_images.c on Core1)
#
#   make            build and run
#
# Needs Linux with a 32 bit capable gcc (gcc-multilib): the segment is mapped
# to its original address and lv_image_dsc_t must have the size of the RP2040.
# The content of the segment is built with picoload from ../../../fronius.
# All generated files are in out/
#
CC       ?= gcc
ROOT     := ../..
FRONIUS  := ../../../fronius
CFLAGS   := -m32 -no-pie -std=gnu11 -g -O0 -Wall -Wno-pointer-sign -fsanitize=undefined \
            -DRP2040_M0_1=1 -DLV_CONF_INCLUDE_SIMPLE -Istubs -I. -I$(ROOT)/lvgl \
            -Wl,--defsym=__IMAGES_segment_start__=0x10040000 -Wl,--defsym=__IMAGES_segment_end__=0x10100000
SRC      := test_flash_images.c $(ROOT)/GUI/flash_images.c $(ROOT)/GUI/gui_lists.c $(FRONIUS)/src/common/pimg_format.c
LOAD     := $(wildcard $(FRONIUS)/src/picoload/*.c) $(FRONIUS)/src/common/ini.c $(FRONIUS)/src/common/pimg_format.c

all: run

out/test_flash_images: $(SRC) $(ROOT)/GUI/flash_images.h $(FRONIUS)/src/common/pimg_format.h
	@mkdir -p out
	$(CC) $(CFLAGS) -o $@ $(SRC)

out/picoload: $(LOAD) $(wildcard $(FRONIUS)/src/picoload/*.h) $(FRONIUS)/src/common/pimg_format.h
	@mkdir -p out
	$(CC) -O1 -Wall -Wextra -I$(FRONIUS)/src/common -o $@ $(LOAD)

# header: magic, RGB565, flags, 20 x 10 pixels, stride 40, reserved
out/area.bin: out/picoload
	@mkdir -p out/images
	@for n in Achtung Haus Zug; do \
	  { printf '\031\022\000\000\024\000\012\000\050\000\000\000'; \
	    head -c 400 /dev/zero | tr '\000' "$$(printf '%.1s' $$n)"; } > out/images/$$n.bin; done
	out/picoload -i out/images -o $@

run: out/test_flash_images out/area.bin
	out/test_flash_images out/area.bin

.PHONY: all run
