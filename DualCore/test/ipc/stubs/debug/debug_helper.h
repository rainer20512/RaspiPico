/**
  ******************************************************************************
  * @file    test/ipc/stubs/debug/debug_helper.h
  * @brief   Host test replacement: DEBUG_PRINTF goes to the mock log buffer,
  *          so tests can check for debug messages
  ******************************************************************************
  */
#ifndef __DEBUG_HELPER_H
#define __DEBUG_HELPER_H

#include "config/config.h"

void mock_log(const char *format, ...);

#define DEBUG_PRINTF(...)   mock_log(__VA_ARGS__)
#define DEBUG_PRINTTS(...)  mock_log(__VA_ARGS__)
#define DEBUG_PUTS(a)       mock_log("%s\n", a)

#endif /* __DEBUG_HELPER_H */
