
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

void i2c_feeder_init  (void);

/* COP***** 037 *****
 * packets in I2C format, used by link_i2c.c in interrupt context
 */
void     inbuf_put         (char c);            /* got a byte                 */
void     inbuf_end         (void);              /* end of transaction         */
uint32_t feeder_out_start  (const uint8_t **data);  /* master reads           */
void     feeder_out_sent   (uint32_t num);      /* bytes written to TX FIFO   */
void     feeder_out_finish (uint32_t unsent);   /* read is finished           */

/* COP***** 037 *****
 * commands without I2C packet format, used by link_usb.c
 */
typedef enum {
    FEEDER_CMD_UNKNOWN,
    FEEDER_CMD_SET,                 /* no answer */
    FEEDER_CMD_QUERY,               /* one answer */
} Feeder_Cmd_Enum;

#define FEEDER_NOANSWER     (-1)
#define FEEDER_LATER        (-2)    /* not accepted yet, try again            */

Feeder_Cmd_Enum feeder_cmd_type  (uint8_t cmd);
int32_t         feeder_exec      (uint8_t cmd, const uint8_t *data, uint32_t len, uint8_t *answer);
/* switch between the links: reset packet state and output buffer */
void            feeder_link_reset(void);
/*** EOC ***/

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
