/**
  ******************************************************************************
  * @file    xml_parser_main.c
  * @author  Rainer
  * @brief   XML parser toplevel functions / variables
  ******************************************************************************
  *
  ******************************************************************************
  * @addtogroup XML
  * @{
  */
#include "config/config.h"
#include "debug/debug_helper.h"
#include "system/circbuf.h"
#include "system/util.h"
#include "dev/i2cx.h"
#include "parser_specs.h"
#include "xml_feeder.h"
#include "xml_parser_funcs.h"
//COP***** 013 *****
#include "system/ipc_msg.h"
//COP***** 019 *****
#include "hardware/sync.h"
//COP***** 021 *****
#include "hardware/irq.h"
#include "xml_parser_main.h"
#include "../GUI/gui_ops.h"

/* size of Parser input circualr buffer, must be power of 2 */
#define PARSER_CIRCBUF_SIZE         256
/* underlying linear buffer of circular buffer */
static uint8_t buff[PARSER_CIRCBUF_SIZE];

/* Circular buffer for all parser input */
CircBuffT in;

/* COP***** 019 *****
 * the lexer holds the state of the current tag and the actual name/value
 */
static XML_Lexer_T lexer;

/* RHB***** 034 *****
 * I2C address is derived from Pico#s 64bit unique ID
 */
extern uint8_t my_i2c_addr;


/*******************************************************************************
* COP***** 019 *****
* @brief  Setup/initialize lexer, parser and I2C buffers
* @note   must be called in task context, never from interrupt.
*         I2C master requests a reset by I2C_CMD_PARSER_RESET, which is
*         executed by task_handle_xml
*******************************************************************************/
void xml_parser_init ( void )
{
    XL_Reset(&lexer);
    XP_Reset();
    /* I2C interrupt must not access the buffers while they are reset */
    uint32_t irqstate = save_and_disable_interrupts();
    i2c_feeder_init();
    restore_interrupts(irqstate);
    output_printf("XML-Parser V%s on LVGL V%s\n", xml_parser_version(), LVGL_VersinfoStr0 ? LVGL_VersinfoStr0 : "?");
}
/*** EOC ***/

bool task_init_xml(void)
{
    CircBuff_Init(&in, PARSER_CIRCBUF_SIZE, buff);

    /* initialize and arm I2C interface */
    i2c_init_all();
    i2c_slave_init(i2c1, my_i2c_addr, &i2c_slave_handler);
    /* COP***** 021 *****
     * The I2C interrupt must not wait for other interrupt handlers: the Raspi
     * I2C master does not handle clock stretching correctly. 0x40 is above
     * the default priority 0x80 of all other interrupts, 0x00 is kept free.
     */
    irq_set_priority(I2C1_IRQ, 0x40);
    xml_parser_init();


  return true;
}

void task_handle_xml  (uint32_t param)
{
  UNUSED(param);
  /* COP***** 019 *****
   * reset requested by I2C master: executed here instead of I2C interrupt
   */
  if ( xml_reset_req ) {
    xml_parser_init();
    xml_reset_req = false;
  }
  #if DEBUG_PARSER > 0
      /* I2C errors are counted in interrupt context and printed here */
      static uint16_t i2c_errors = 0;
      if ( i2c_feeder_errors() != i2c_errors ) {
          i2c_errors = i2c_feeder_errors();
          DEBUG_PRINTF("I2C: %u incomplete or bad packets\n", i2c_errors);
      }
  #endif
  /* COP***** 013 *****
   * Parse only while no IPC message is in progress: a completed element is sent
   * to Core1 immediately, and a second send would be rejected. Unparsed input
   * stays in the input buffer, the IPC FSM notifies this task when finished.
   */
  /* COP***** 019 *****
   * every lexer event sends at most one IPC message, so IPC_Busy is checked
   * before each event
   */
  XML_LexEvent_T ev;
  while ( !IPC_Busy() && (ev = XL_Next(&lexer, &in)) != XL_NONE ) {
    #if DEBUG_PARSER > 2
        DEBUG_PRINTF("XML event %d: %.*s\n", ev, lexer.namelen, lexer.name );
    #endif
    XP_Event(ev, &lexer);
  }
  /*** EOC ***/
  //COP***** 029 *****
  dp_set_service();
}
  /**
  * @}
  */
