# Host tests for the XML part of Core0 (xml_feeder, xml_lexer, xml_parser_*)
#
#   make            build and run all tests
#   make build      build only
#   make clean
#   make run T=PAR_1      run only tests whose ID contains "PAR_1"
#   make SAN=           build without address/undefined sanitizer
#
# 64 bit gcc is ok, the XML part does not transfer pointers.
# Needs the real LVGL tree in ../../lvgl (for the GUI headers).
# Results of the example files are written to out/, references are in expected/
#
CC       ?= gcc
SAN      ?= -fsanitize=address,undefined -fno-omit-frame-pointer
ROOT     := ../..
CFLAGS   := -std=gnu11 -g -O0 -Wall -Wno-pointer-sign -Wno-unused-function $(SAN) \
            -DRP2040_M0_0=1 -DLV_CONF_INCLUDE_SIMPLE \
            -Istubs -I. -I$(ROOT)/common/include -I$(ROOT)/XML -I$(ROOT)/lvgl $(CFLAGS_EXTRA)

SRC      := $(ROOT)/XML/xml_lexer.c $(ROOT)/XML/xml_parser_funcs.c $(ROOT)/XML/xml_parser_main.c \
            $(ROOT)/XML/xml_feeder.c $(ROOT)/XML/link_i2c.c $(ROOT)/GUI/gui_editdef.c $(ROOT)/common/src/system/circbuf.c
DEPS     := $(SRC) mocks.c mocks.h test.h $(wildcard stubs/*/*.h $(ROOT)/XML/*.h)
EXE      := $(if $(filter Windows_NT,$(OS)),.exe,)

all: build run

build: test_xml$(EXE)

test_xml$(EXE): test_xml.c $(DEPS)
	$(CC) $(CFLAGS) -o $@ test_xml.c mocks.c $(SRC)

run: build
	@mkdir -p out
	./test_xml$(EXE) $(T)

clean:
	rm -rf test_xml$(EXE) out

.PHONY: all build run clean
