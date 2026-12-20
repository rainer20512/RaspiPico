/**
  ******************************************************************************
  * @file    test/ipc/stubs/config/config.h
  * @brief   Host test replacement for Core0/Core1 include/config/config.h
  *          Only the settings used by ipc.c, ipc_fsm.c and ipc_msg.c
  ******************************************************************************
  */
#ifndef _CONFIG_H_
#define _CONFIG_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>

#define USE_GUI_INTERFACE 1
#define USE_I2C_OUTPUT    1
#define DEBUG_MODE        1
#define DEBUG_FEATURES    1

/* may be set from the make command line, e.g. make CFLAGS_EXTRA=-DDEBUG_IPC=2 */
#ifndef DEBUG_IPC
  #define DEBUG_IPC       0
#endif

#define UNUSED(a)       (void)(a)

#ifndef MIN
  #define MIN(a, b)     (((a) < (b)) ? (a) : (b))
#endif
#ifndef MAX
  #define MAX(a, b)     (((a) > (b)) ? (a) : (b))
#endif

#endif /* _CONFIG_H_ */
