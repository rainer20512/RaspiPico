/**
  ******************************************************************************
  * @file    test/ipc/mocks/mock_app.c
  * @brief   Host test: project functions and data the IPC refers to.
  *          Compiled with the same RP2040_M0_x / CORE1_SIM defines as the test
  ******************************************************************************
  */
#include <string.h>
#include "mock_app.h"

mock_app_t APP;

void mock_app_reset(void) { memset(&APP, 0, sizeof(APP)); }

void *memcpy_fast(void *dst, const void *src, size_t n)
{
  APP.memcpy_calls++;
  return memcpy(dst, src, n);
}

#if defined(RP2040_M0_0)
  const char     *LVGL_VersinfoStr0;
  List_Elem_T    *REF_item_list;
  DPList_Elem_T **REF_Dp_list;

  void output_putsl(const char *in, uint8_t len)
  {
    APP.putsl_calls++;
    APP.putsl_len = len;
    memcpy(APP.putsl_text, in, len);
    APP.putsl_text[len] = 0;
  }
#endif

#if defined(RP2040_M0_1) || defined(CORE1_SIM)
  const char      LVGL_VersinfoStr1[] = "9.4.0-hosttest";
  List_Elem_T    *GUI_item_list = (List_Elem_T *)0x20030000;   /* only compared, never dereferenced */
  DPList_Elem_T  *GUI_Dp_list;

  void Core1_Receive_LVGL_obj(uint8_t *data, uint16_t buflen)
  {
    APP.lvgl_obj_calls++;
    APP.lvgl_obj_data = data;
    APP.lvgl_obj_len  = buflen;
  }

  void Core1_Receive_DP_update(uint8_t *data, uint16_t buflen)
  {
    APP.dp_update_calls++;
    APP.dp_update_data = data;
    APP.dp_update_len  = buflen;
  }

  void GUI_Reset_GUI_Core1(void) { APP.gui_reset_calls++; }
#endif
