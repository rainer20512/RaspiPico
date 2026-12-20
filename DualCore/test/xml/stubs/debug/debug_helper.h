/* Host test replacement for debug/debug_helper.h: debug output goes to mock_dbg */
#ifndef __DEBUG_HELPER_H
#define __DEBUG_HELPER_H

#include "config/config.h"

void mock_dbg(const char *format, ...);

#define DEBUG_PRINTF(...)   mock_dbg(__VA_ARGS__)
#define DEBUG_PRINTTS(...)  mock_dbg(__VA_ARGS__)
#define DEBUG_PUTS(a)       mock_dbg("%s", a)
#define DEBUG_PUTC(c)       mock_dbg("%c", c)
#define print_hexXX(c)      mock_dbg("%02x", c)

#endif /* __DEBUG_HELPER_H */
