/* Host test replacement for the Pico SDK header hardware/irq.h */
#ifndef _HARDWARE_IRQ_H
#define _HARDWARE_IRQ_H
#include <stdint.h>

#define I2C1_IRQ 24
void irq_set_priority ( unsigned int num, uint8_t hardware_priority );

#endif
