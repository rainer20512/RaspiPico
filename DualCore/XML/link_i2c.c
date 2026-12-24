/**
  ******************************************************************************
  * @file    link_i2c.c
  * @brief   COP***** 037 *****
  *          I2C slave link to the Raspi: everything that accesses the I2C block.
  *          Moved from xml_feeder.c, same behaviour on the bus. Packets,
  *          commands and the output buffer are handled by xml_feeder.c
  ******************************************************************************
  * @addtogroup XML
  * @{
  */
/* The time from the read request to the first byte in the TX FIFO must be short,
 * see i2c_sendbytes. The interrupt path is in RAM. This file is compiled with -O2
 * ( Core0.hzp, folder XML Interrupt ), otherwise the inline functions of the SDK
 * would be called in flash */
#include "config/config.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "dev/i2cx.h"
#include "xml_feeder.h"
#include "link_i2c.h"

static volatile bool i2c_on = true;     /* false while the USB link is active */

/* max. time without progress while filling the TX FIFO */
#define I2C_TXFILL_TIMEOUT_US   2000

/*******************************************************************************
* COP***** 017 *****
* @brief Master reads ( TX FIFO is empty ):
*        - length and flags: both bytes are written at once, the master reads
*          them in one transfer
*        - data: all bytes are written without gaps. The TX FIFO is refilled
*          as soon as there is space. The I2C master of the Raspi does not
*          handle clock stretching correctly ( bit 7 of the next byte is
*          corrupted ), so the clock must not be stretched within the data.
*        The fill loop ends at STOP, abort or after I2C_TXFILL_TIMEOUT_US
*        without progress, so an aborted read does not block the interrupt.
* @note  executed in interrupt context
*******************************************************************************/
static inline void __not_in_flash_func(i2c_sendbytes)(i2c_inst_t *i2c)
{
    const uint8_t *data;
    i2c_hw_t *hw   = i2c_get_hw(i2c);
    uint32_t  num  = feeder_out_start(&data);
    uint32_t  sent = 0;

    if ( num == 0 ) {
        /* master reads more than announced */
        i2c_write_byte_raw(i2c, 0xff);
        feeder_out_sent(1);
        return;
    }

    /* the FIFO is empty: length and flags are written at once too */
    i2c_write_byte_raw(i2c, data[sent++]);
    uint32_t t0 = time_us_32();
    while ( sent < num ) {
        if ( i2c_get_write_available(i2c) ) {
            i2c_write_byte_raw(i2c, data[sent++]);
            t0 = time_us_32();
        } else if ( hw->raw_intr_stat & ( I2C_IC_RAW_INTR_STAT_STOP_DET_BITS | I2C_IC_RAW_INTR_STAT_TX_ABRT_BITS ) ) {
            break;
        } else if ( time_us_32() - t0 > I2C_TXFILL_TIMEOUT_US ) {
            break;
        }
    }
    feeder_out_sent(sent);
}

/*******************************************************************************
* COP***** 017 *****
* @brief callback for IC2 transactions, will be executed in interrupt context,
* so keep it smart
* @note  a packet must be written in one I2C transaction, an incomplete packet
*        is discarded at the end of the transaction.
*        The SDK signals FINISH before RECEIVE, if STOP and received bytes are
*        pending in the same interrupt. So the RX FIFO is read completely
*        before the end of the transaction is evaluated.
*******************************************************************************/
void __not_in_flash_func(i2c_slave_handler)(i2c_inst_t *i2c, i2c_slave_event_t event)
{
    //COP***** 037 ***** last events of a transaction interrupted by the USB link
    if ( !i2c_on ) {
        while ( i2c_get_read_available(i2c) ) (void)i2c_read_byte_raw(i2c);
        return;
    }
    switch (event) {
    case I2C_SLAVE_RECEIVE: // master has written some data
        while ( i2c_get_read_available(i2c) ) inbuf_put(i2c_read_byte_raw(i2c));
        break;
    case I2C_SLAVE_REQUEST: // master is requesting data
        i2c_sendbytes(i2c);
        break;
    case I2C_SLAVE_FINISH: // master has signalled Stop / Restart
        while ( i2c_get_read_available(i2c) ) inbuf_put(i2c_read_byte_raw(i2c));
        /* bytes still in the TX FIFO have not been sent, the controller */
        /* drops them at the next read                                   */
        feeder_out_finish(i2c_get_hw(i2c)->txflr);
        inbuf_end();
        break;
    default:
        break;
    }
}

/*******************************************************************************
* @brief initialize and arm the I2C interface, moved from task_init_xml
*******************************************************************************/
void link_i2c_init(uint8_t addr)
{
    i2c_init_all();
    i2c_slave_init(i2c1, addr, &i2c_slave_handler);
    /* COP***** 021 *****
     * The I2C interrupt must not wait for other interrupt handlers: the Raspi
     * I2C master does not handle clock stretching correctly. 0x40 is above
     * the default priority 0x80 of all other interrupts, 0x00 is kept free.
     */
    irq_set_priority(I2C1_IRQ, 0x40);
}

/*******************************************************************************
* @brief switch the I2C slave off or on. All other settings of the I2C block are
*        kept, both FIFOs are cleared by the controller.
*******************************************************************************/
void link_i2c_enable(bool on)
{
    i2c_on = on;
    i2c_get_hw(i2c1)->enable = ( on ? 1 : 0 );
}

/**
  * @}
  */
