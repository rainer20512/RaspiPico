/**
  ******************************************************************************
  * @file    link_i2c.h
  * @brief   COP***** 037 *****
  *          I2C slave link to the Raspi
  ******************************************************************************
  */
#ifndef _LINK_I2C_H_
#define _LINK_I2C_H_
#include "config/config.h"
#include "pico/i2c_slave.h"

void i2c_slave_handler(i2c_inst_t *i2c, i2c_slave_event_t event);

/* initialize and arm the I2C slave */
void link_i2c_init  (uint8_t addr);
/* false: the slave does not acknowledge its address any more ( USB link is
 * active ), true: it works again. Call it with interrupts disabled */
void link_i2c_enable(bool on);

#endif /* _LINK_I2C_H_ */
