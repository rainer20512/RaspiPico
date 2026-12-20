# Host tests for the IPC (ipc.c, ipc_fsm.c, ipc_msg.c)
#
#   make            build and run all tests
#   make build      build only
#   make clean
#   make run T=MSG_1      run only tests whose ID contains "MSG_1"
#
# Needs a 32 bit capable gcc (pointer size like RP2040):
#   Linux:   gcc with gcc-multilib (-m32)
#   Windows: MSYS2/MinGW i686 gcc, then: make CC=i686-w64-mingw32-gcc M32=
#
CC       ?= gcc
M32      ?= -m32
ROOT     := ../..
CFLAGS   := $(M32) -std=gnu11 -g -O0 -Wall -Wno-pointer-sign -Wno-unused-function \
            -include stubs/test_prelude.h \
            -Istubs -Imocks -I. -I$(ROOT)/common/include $(CFLAGS_EXTRA)

SRC_IPC  := $(ROOT)/common/src/system/ipc.c $(ROOT)/common/src/system/ipc_fsm.c $(ROOT)/common/src/system/ipc_msg.c
MOCKS    := mocks/mock_pico.c mocks/mock_app.c
DEPS     := $(SRC_IPC) $(MOCKS) $(wildcard mocks/*.h stubs/*.h stubs/*/*.h) $(wildcard $(ROOT)/common/include/system/ipc*.h)

TESTS    := test_core0 test_core1 test_sim
EXE      := $(if $(filter Windows_NT,$(OS)),.exe,)

all: build run

build: $(addsuffix $(EXE),$(TESTS))

test_core0$(EXE): test_core0.c $(DEPS)
	$(CC) $(CFLAGS) -DRP2040_M0_0=1 -o $@ test_core0.c $(MOCKS)

test_core1$(EXE): test_core1.c $(DEPS)
	$(CC) $(CFLAGS) -DRP2040_M0_1=1 -o $@ test_core1.c $(MOCKS)

test_sim$(EXE): test_sim.c $(DEPS)
	$(CC) $(CFLAGS) -DRP2040_M0_0=1 -DCORE1_SIM=1 -o $@ test_sim.c $(MOCKS)

run: build
	@rc=0; for t in $(TESTS); do ./$$t$(EXE) $(T) || rc=1; done; exit $$rc

clean:
	rm -f $(addsuffix $(EXE),$(TESTS))

.PHONY: all build run clean
