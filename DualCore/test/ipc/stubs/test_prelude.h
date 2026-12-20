/**
  ******************************************************************************
  * @file    test/ipc/stubs/test_prelude.h
  * @brief   Host test: forced include (-include) for every translation unit
  *
  * - checks that the host build uses 32 bit pointers like the RP2040, because
  *   pointers are transferred in IPC buffers (fixed buffer, QRY_GUIINFO ...)
  * - blocks the real GUI headers (they pull in LVGL) by predefining their
  *   include guards and declares only what ipc_msg.c needs from them
  ******************************************************************************
  */
#ifndef TEST_PRELUDE_H
#define TEST_PRELUDE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

_Static_assert(sizeof(void *) == 4, "IPC host tests need a 32 bit build (gcc -m32 / i686 MinGW), like the RP2040");

/* real GUI headers are skipped, see above */
#define _GUIOPS_H_
#define _GUI_LISTS_H_
#define _DP_LISTS_H_

typedef struct List_Elem    List_Elem_T;
typedef struct DPList_Elem  DPList_Elem_T;
typedef struct GUI_RawImage GUI_RawImage_T;
typedef struct GUI_Font     GUI_Font_T;

#if defined(RP2040_M0_0)
  extern const char      *LVGL_VersinfoStr0;
  extern List_Elem_T     *REF_item_list;
  extern DPList_Elem_T  **REF_Dp_list;
#endif
#if defined(RP2040_M0_1) || defined(CORE1_SIM)
  extern const char       LVGL_VersinfoStr1[];
  extern List_Elem_T     *GUI_item_list;
  extern DPList_Elem_T   *GUI_Dp_list;
  void GUI_Reset_GUI_Core1     (void);
  void Core1_Receive_DP_update (uint8_t *data, uint16_t buflen);
#endif

/* not declared in any project header, defined in the target runtime */
void *memcpy_fast(void *dst, const void *src, size_t n);

#endif /* TEST_PRELUDE_H */
