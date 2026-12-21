
/**
  ******************************************************************************
  * @file    xml_feeder.h
  * @author  Rainer
  * @brief   functions to feed input into XML parser and to write buffered output
  *          to I2C interface
  ******************************************************************************
  *
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef _XML_FEEDER_H_
#define _XML_FEEDER_H_
#include "config/config.h"

#include "pico/i2c_slave.h"

void i2c_slave_handler(i2c_inst_t *i2c, i2c_slave_event_t event);
void i2c_feeder_init  (void);

/* COP***** 017 *****
 * set by I2C interrupt on I2C_CMD_PARSER_RESET, reset is executed and flag
 * is cleared by task_handle_xml
 */
extern volatile bool xml_reset_req;
/* COP***** 029 *****
 * transfer a datapoint value received by I2C_CMD_SET_DP to Core1, called by
 * task_handle_xml
 */
void dp_set_service(void);
/* number of incomplete or bad I2C packets since start */
uint16_t i2c_feeder_errors(void);

/******************************************************************************
 * print functions to generate diagnostic output, that is send to i2c master
 *****************************************************************************/
#if USE_I2C_OUTPUT > 0
  void output_putch     (char c);
  void output_putsl     (const char *in, uint8_t len);
  void output_puts      (const char *in);
  int  output_printf    (const char *format, ...);
#else
  #define output_putch(c)
  #define output_putsl(i,l)
  #define output_puts(i)
  #define output_printf(f, ...)
#endif

#endif /* _XML_FEEDER_H_  */
