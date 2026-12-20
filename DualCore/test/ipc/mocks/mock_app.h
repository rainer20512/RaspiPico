/**
  ******************************************************************************
  * @file    test/ipc/mocks/mock_app.h
  * @brief   Host test: recorded calls of the project functions the IPC uses
  *          (I2C output, GUI on Core1, datapoints)
  ******************************************************************************
  */
#ifndef MOCK_APP_H
#define MOCK_APP_H

#include <stdint.h>

typedef struct {
  /* output_putsl (Core0) */
  int      putsl_calls;
  uint8_t  putsl_len;
  char     putsl_text[300];

  /* Core1 GUI receivers */
  int      lvgl_obj_calls;
  uint16_t lvgl_obj_len;
  uint8_t *lvgl_obj_data;
  int      dp_update_calls;
  uint16_t dp_update_len;
  uint8_t *dp_update_data;
  int      gui_reset_calls;

  /* memcpy_fast */
  int      memcpy_calls;
} mock_app_t;

extern mock_app_t APP;

void mock_app_reset(void);

#endif /* MOCK_APP_H */
