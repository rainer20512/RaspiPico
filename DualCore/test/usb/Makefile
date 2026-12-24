# Host tests for the USB link of Core0 (XML/link_usb.c) and the switch between
# USB and I2C. Uses the real TinyUSB device stack with a simulated controller
# and host (usb_host.c) and the mocks of ../xml.
#
#   make            build and run all tests
#   make run T=USB_04     run only tests whose ID contains "USB_04"
#   make SAN=       build without address/undefined sanitizer
#
CC       ?= gcc
SAN      ?= -fsanitize=address,undefined -fno-omit-frame-pointer
ROOT     := ../..
FRAME    := $(ROOT)/../fronius/src/common
CFLAGS   := -std=gnu11 -g -O0 -Wall -Wno-pointer-sign -Wno-unused-function $(SAN) \
            -DRP2040_M0_0=1 -DLV_CONF_INCLUDE_SIMPLE -DUSE_USB_LINK=1 -DCFG_TUSB_MCU=OPT_MCU_NONE -DTUP_DCD_ENDPOINT_MAX=16 \
            -Istubs -I../xml/stubs -I. -I../xml -I$(ROOT)/common/include -I$(ROOT)/XML -I$(ROOT)/lvgl \
            -I$(ROOT)/tinyusb/src -I$(ROOT)/Core0/include $(CFLAGS_EXTRA)

TUSB     := $(addprefix $(ROOT)/tinyusb/src/, tusb.c common/tusb_fifo.c device/usbd.c \
            device/usbd_control.c class/cdc/cdc_device.c)
SRC      := $(ROOT)/XML/xml_lexer.c $(ROOT)/XML/xml_parser_funcs.c $(ROOT)/XML/xml_parser_main.c \
            $(ROOT)/XML/xml_feeder.c $(ROOT)/XML/link_i2c.c $(ROOT)/XML/link_usb.c \
            $(ROOT)/GUI/gui_editdef.c $(ROOT)/common/src/system/circbuf.c $(FRAME)/pico_frame.c $(TUSB)
DEPS     := $(SRC) $(wildcard *.c *.h stubs/*/*.h ../xml/*.h ../xml/mocks.c ../xml/stubs/*/*.h $(ROOT)/XML/*.h) \
            $(FRAME)/pico_frame.h $(ROOT)/Core0/include/tusb_config.h
EXE      := $(if $(filter Windows_NT,$(OS)),.exe,)

all: build run

build: test_usb$(EXE)

test_usb$(EXE): $(DEPS)
	$(CC) $(CFLAGS) -o $@ test_usb.c usb_host.c ../xml/mocks.c $(SRC)

run: build
	./test_usb$(EXE) $(T)

.PHONY: all build run
