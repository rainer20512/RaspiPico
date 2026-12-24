/* Host test replacement for the Pico SDK header pico/bootrom.h */
#ifndef _PICO_BOOTROM_H
#define _PICO_BOOTROM_H
#include <stdint.h>
#include <stdbool.h>
void rom_reset_usb_boot_extra ( int gpio, uint32_t disable_interface_mask, bool active_low );
#endif
