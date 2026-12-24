/* Host test replacement for the Pico SDK header hardware/irq.h, see usb_host.c */
#ifndef _HARDWARE_IRQ_H
#define _HARDWARE_IRQ_H
#include <stdint.h>
#include <stdbool.h>
#define USBCTRL_IRQ 5
#define I2C1_IRQ    24
#define PICO_SHARED_IRQ_HANDLER_LOWEST_ORDER_PRIORITY 0
typedef void (*irq_handler_t)(void);
void irq_set_priority          ( unsigned int num, uint8_t hardware_priority );
int  user_irq_claim_unused     ( bool required );
void irq_set_exclusive_handler ( unsigned int num, irq_handler_t handler );
void irq_add_shared_handler    ( unsigned int num, irq_handler_t handler, uint8_t order );
void irq_remove_handler        ( unsigned int num, irq_handler_t handler );
void irq_set_enabled           ( unsigned int num, bool enabled );
void irq_set_pending           ( unsigned int num );
#endif
