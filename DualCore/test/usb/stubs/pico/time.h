/* Host test replacement for the Pico SDK header pico/time.h, see usb_host.c */
#ifndef _PICO_TIME_H
#define _PICO_TIME_H
#include <stdint.h>
#include <stdbool.h>
typedef int32_t alarm_id_t;
typedef int64_t (*alarm_callback_t)(alarm_id_t id, void *user_data);
alarm_id_t add_alarm_in_ms ( uint32_t ms, alarm_callback_t callback, void *user_data, bool fire_if_past );
#endif
