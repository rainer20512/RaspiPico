/**
  ******************************************************************************
  * @file    test/ipc/mocks/test.h
  * @brief   Host test: minimal test framework (no external dependency)
  *
  * TEST(id, text) { ... }  defines a test, RUN(id) executes it.
  * CHECK(cond), CHECK_EQ(a,b) record failures and continue the test.
  * NOTE(text) marks a test that documents a known limit of the current code.
  ******************************************************************************
  */
#ifndef TEST_H
#define TEST_H

#include <stdio.h>
#include <string.h>

extern int         t_run, t_failed, t_cur_fail, t_notes;
extern const char *t_cur;
extern const char *t_filter;

#define CHECK(c) do { if ( !(c) ) { \
    printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); t_cur_fail++; } } while (0)

#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); if ( _a != _b ) { \
    printf("    FAIL %s:%d: %s == %s (0x%llx != 0x%llx)\n", __FILE__, __LINE__, #a, #b, _a, _b); \
    t_cur_fail++; } } while (0)

#define NOTE(text) do { printf("    NOTE: %s\n", text); t_notes++; } while (0)

#define TEST(id, text) \
  static const char *id##_text = text; \
  static void id(void)

#define RUN(id) do { \
    if ( t_filter && !strstr(#id, t_filter) ) break; \
    t_cur = #id; t_cur_fail = 0; t_run++; \
    test_setup(); \
    id(); \
    printf("%-4s %-10s %s\n", t_cur_fail ? "FAIL" : "ok", #id, id##_text); \
    if ( t_cur_fail ) t_failed++; \
  } while (0)

#define TEST_MAIN_BEGIN(name) \
  int t_run, t_failed, t_cur_fail, t_notes; const char *t_cur; const char *t_filter; \
  int main(int argc, char **argv) { \
    t_filter = argc > 1 ? argv[1] : NULL; \
    printf("===== %s =====\n", name);

#define TEST_MAIN_END() \
    printf("----- %d tests, %d failed, %d notes -----\n\n", t_run, t_failed, t_notes); \
    return t_failed ? 1 : 0; \
  }

#endif /* TEST_H */
