/**
  ******************************************************************************
  * @file    test/xml/stubs/config/config.h
  * @brief   Host test replacement for Core0 include/config/config.h
  *          Only the settings used by the XML part and gui_editdef.c
  ******************************************************************************
  */
#ifndef _CONFIG_H_
#define _CONFIG_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <assert.h>

#define USE_GUI_INTERFACE 1
#define USE_I2C_OUTPUT    1
#define DEBUG_MODE        1
#define DEBUG_FEATURES    1

/* may be set from the make command line, e.g. make CFLAGS_EXTRA=-DDEBUG_PARSER=1 */
#ifndef DEBUG_PARSER
  #define DEBUG_PARSER    0
#endif
#ifndef DEBUG_GUIEDIT
  #define DEBUG_GUIEDIT   0
#endif

#define UNUSED(a)       (void)(a)
#define STR_HELPER(x)   #x
#define STR(x)          STR_HELPER(x)

#ifndef MIN
  #define MIN(a, b)     (((a) < (b)) ? (a) : (b))
#endif
#ifndef MAX
  #define MAX(a, b)     (((a) > (b)) ? (a) : (b))
#endif

#endif /* _CONFIG_H_ */
