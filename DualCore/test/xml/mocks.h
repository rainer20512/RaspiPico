/**
  ******************************************************************************
  * @file    test/xml/mocks.h
  * @brief   Host test: mocks for GUI, IPC, task, I2C hardware and interrupts
  *          used by the XML part (xml_feeder, xml_lexer, xml_parser_*)
  ******************************************************************************
  */
#ifndef MOCKS_H
#define MOCKS_H
#include "config/config.h"
#include "pico/i2c_slave.h"

/* GUI call log: one line per call, "NEW <elem>", "SET <elem> <attr>=<value>", "SEND <elem>" */
extern char     mock_gui_log[];
extern size_t   mock_gui_len;
extern uint32_t mock_send_count;
/* SetItem returns false for this value */
extern const char *mock_invalid_value;

/* IPC: busy after each send, until the test completes it */
extern bool     mock_ipc_busy;
extern bool     mock_ipc_autobusy;      /* default true: send sets busy */
extern uint32_t mock_notify_mask;

/* interrupts */
extern int      mock_irq_disabled;      /* nesting depth of save_and_disable_interrupts */

/* I2C model: RX FIFO ( bytes written by the master, not yet read by the slave ),
 * TX FIFO ( 16 bytes, written by the slave ), bytes the master has read */
void     mock_rx_push ( uint8_t c );
size_t   mock_rx_count ( void );
extern uint8_t  mock_tx[1024];          /* bytes read by the master */
extern size_t   mock_tx_len;
extern uint32_t mock_master_remaining;  /* bytes the master still reads in this transfer */
extern int      mock_txfifo_count;
uint8_t  mock_txfifo_pop ( void );
void     mock_txfifo_flush ( void );
extern i2c_hw_t mock_i2c1_hw;

/* debug output */
extern char     mock_dbg_log[];
extern size_t   mock_dbg_len;

void mock_reset ( void );
void mock_gui_printf ( const char *format, ... );

/* datapoint list of "Core1": n entries named DP0, DP1 ... ( n = 0: REF_Dp_list NULL ) */
void mock_dp_setup ( int n );
void mock_dp_settype ( int idx, int datatype );
/* log of DP_Update_Core0: "DP <id> I32 <value>" or "DP <id> STR <text>" is
 * written to mock_gui_log. Returns false, if mock_dp_fail is set */
extern bool mock_dp_fail;

#endif
