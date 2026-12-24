/**
  ******************************************************************************
  * @file    xml_feeder.c
  * @author  Rainer
  * @brief   functions to feed input into XML parser
  *          We first collect MASTER_TXSIZE chars in temporary buffer.
  *          When full or <EOF> is received, content will be copied to
  *          parser input circular buffer and parser will be notified
  *          COP***** 037 ***** Packets, commands, answers and output buffer are
  *          handled here, the access to the I2C block and to USB is in
  *          link_i2c.c and link_usb.c.
  *          Functions between the I2C interrupt and the first byte of an answer
  *          are in RAM ( __not_in_flash_func ) and have no debug output for
  *          DEBUG_PARSER 1: the Raspi I2C master corrupts bit 7 of the first
  *          byte, if the clock is stretched too long
    ******************************************************************************
  *
  ******************************************************************************
  * @addtogroup XML
  * @{
  */

#include "config/config.h"

//COP***** 029 *****
#include <stddef.h>

#include "debug/debug_helper.h"
#include "task/minitask.h"
//COP***** 017 *****
#include "hardware/sync.h"
#include "parser_specs.h"
#include "xml_parser_main.h"
#include "xml_feeder.h"
#include "../../GUI/dp_lists.h"
//COP***** 013 *****
#include "system/ipc_msg.h"
//COP***** 037 *****
#include "../../fronius/src/common/pico_frame.h"


//const char test[]     = "01234567891023456789";
//const char test[]     = "012345678910234567892023456789302345678940234567895023456789";

typedef struct{
   uint8_t inlen;                       /* total size of packet, length and flags byte excluded! */
   uint8_t inflags;                     /* flag bytes */
   uint8_t inbytes[MASTER_TXSIZE];          /* raw transfer data */
} I2C_In_WrapperT;

typedef struct{
   uint8_t outlen;                      /* total size of packet, length and flags byte excluded! */
   uint8_t outflags;                    /* flag bytes */
   uint8_t outbytes[SLAVE_TXSIZE];        /* raw transfer data */
} I2C_Out_WrapperT;

static I2C_In_WrapperT  i2c_in;         /* Buffer for incoming i2c Data    */
static I2C_Out_WrapperT i2c_out;        /* buffer for outgoing i2c data    */
static uint8_t *inbuf_raw               /* pointer to i2c_in raw data      */
              =(uint8_t *)&i2c_in;

/* COP***** 017 *****
 * Input: iptr counts all received bytes of the actual packet, bytes beyond
 * sizeof(i2c_in) are counted but not stored. in_bad marks a packet with an
 * invalid length byte, it is skipped until the end of the I2C transaction.
 */
static uint32_t iptr=0;
static bool     in_bad;
static uint16_t in_errors;              /* number of incomplete or bad packets */

/*
 * Output: the master reads length byte, flag byte and data bytes, one byte
 * per I2C_SLAVE_REQUEST. out_idx is the index of the next byte to send
 * (0=length, 1=flags, 2..=data), out_sendlen the length sent in byte 0.
 * optr is the number of bytes in i2c_out.outbytes, text is appended there by
 * output_xxx in task context, while the I2C interrupt sends and removes it.
 */
static uint8_t  optr;                   /* write offset in i2c_out.outbytes */
static uint8_t  out_idx;                /* index of next byte to send       */
static uint8_t  out_sendlen;            /* length announced in byte 0       */
static bool     out_reading;            /* master read in progress          */
static bool     out_binary;             /* outbytes holds a binary answer   */
static uint8_t  out_lost;               /* number of text chars lost        */

volatile bool xml_reset_req = false;
/*** EOC ***/

/* COP***** 029 *****
 * datapoint value received by I2C_CMD_SET_DP. Written in interrupt context
 * only while dp_set_pending is false, consumed by dp_set_service in task
 * context.
 */
static I2C_DP_Set_T  dp_set;
static volatile bool dp_set_pending = false;
/*** EOC ***/

#define TERMINATION_CHAR  0x04          /* special character that terminates XML input */

/* Some handy macros for inbuf (receive) control */
/* ( ie we (slave) receive data from i2c master  */
//COP***** 017 *****
#define INBUF_INIT()      do { iptr=0; in_bad=false; } while (0)
#define INBUF_COMPLETE()  (iptr == i2c_in.inlen + WRAPPER_EXCESS_BYTES)
#define INBUF_EMPTY()	  (iptr == 0)

/* Some handy macros for outbuf control */
/* ( ie data to be sent when we (slave) get a read request from i2c master  */
//COP***** 017 *****
#define OUTBUF_INIT()     do { optr=out_idx=out_sendlen=0; out_reading=out_binary=false; } while (0)
#define OUTBUF_FULL()	  (optr >= SLAVE_TXSIZE)
#define OUTBUF_EMPTY()	  (optr == 0)
#define OUTBUF_FREE()     (SLAVE_TXSIZE-optr)

/*******************************************************************************
* COP***** 037 *****
* @brief status flags for both links, moved from send_slave_flags
*        busy as long as there is unparsed input, an IPC message is in progress
*        or a parser reset is pending
* COP***** 029 ***** or a datapoint value is not yet transferred to Core1
*******************************************************************************/
static uint8_t __not_in_flash_func(slave_flags)(void)
{
    uint8_t flags = 0;
    if ( xml_reset_req || dp_set_pending || IPC_Busy() || !CBUF_EMPTY(in) ) flags |= I2C_SLAVEFLAG_BUSY;
    if ( !OUTBUF_EMPTY() )         flags |= I2C_SLAVEFLAG_HASDATA;
    return flags;
}

/*******************************************************************************
* COP***** 017 *****
* @brief master is requesting slave status: Assemble it and prepare for
*        i2c slave read
* @note  executed in interrupt context
*******************************************************************************/
void __not_in_flash_func(send_slave_flags)(void)
{
    i2c_out.outlen   = 0;
    i2c_out.outflags = slave_flags();
    out_idx = 0;
}

/*******************************************************************************
* COP***** 017 *****
* @brief prepare output buffer for a binary answer
* @note  executed in interrupt context
*        pending text is overwritten, the number of lost chars is reported
*        with the next text output
*******************************************************************************/
static void __not_in_flash_func(outbuf_binary)(uint8_t len)
{
    if ( !out_binary && optr > 0 ) {
        out_lost = ( out_lost + optr > 255 ? 255 : out_lost + optr );
    }
    OUTBUF_INIT();
    optr             = len;
    out_binary       = true;
    i2c_out.outflags = I2C_SLAVEFLAG_HASDATA;
}

/*******************************************************************************
* COP***** 017 *****
* COP***** 037 ***** writes to a given buffer, used by both links
* @brief master is requesting Version info
*        send it as binary
* @param buf - buffer for the answer, aligned to 2 bytes
* @retval length of the answer
* @note  executed in interrupt context
*******************************************************************************/
static uint8_t __not_in_flash_func(build_Version_info)(uint8_t *buf)
{
    uint16_t ver = XML_PARSER_VERSION_BIN;
    buf[0] = ver & 0xff;        /* little endian, no memcpy: it is in flash */
    buf[1] = ver >> 8;

    #if DEBUG_PARSER > 1
        DEBUG_PRINTF("Sending Version bin %d\n", ver);
    #endif
    return sizeof(ver);
}

/*******************************************************************************
* COP***** 017 *****
* COP***** 037 ***** writes to a given buffer, used by both links
* @brief master is requesting info about the number of datapoints
* @param buf - buffer for the answer, aligned to 2 bytes
* @retval length of the answer
* @note  executed in interrupt context
*        datapoint list of Core1 may not be available yet (REF_Dp_list NULL)
*******************************************************************************/
static uint8_t build_DP_info(uint8_t *buf)
{
    I2C_DPinfo_Answer_T *ptr  = (I2C_DPinfo_Answer_T *)buf;
    ptr->num_dp_per_transfer  = DP_PER_XML_XFER;
    ptr->num_dp_total         = ( REF_Dp_list ? DP_Count(GUI_DP_LIST) : 0 );
    ptr->txbuf_size           = sizeof(I2C_DP_Transfer_T);
    #if DEBUG_PARSER > 1
        DEBUG_PRINTF("Confirming %d data points\n", ptr->num_dp_total);
    #endif
    return sizeof(I2C_DPinfo_Answer_T);
}

/*******************************************************************************
* COP***** 017 *****
* COP***** 037 ***** writes to a given buffer, used by both links
* @brief master is requesting datapoints
* @param buf  - buffer for the answer, SLAVE_TXSIZE bytes, aligned to 2 bytes
* @param data - query data ( I2C_DP_Query_T )
* @param len  - length of query data
* @retval length of the answer
* @note  executed in interrupt context
*        count is limited to DP_PER_XML_XFER, so the answer always fits into
*        SLAVE_TXSIZE
*******************************************************************************/
static uint8_t build_DPs(uint8_t *buf, const uint8_t *data, uint32_t len)
{
    uint16_t outsize = 0;
    I2C_DP_Query_T qry = { 0, 0 };
    /* Get query data, a too short query returns no datapoints */
    if ( len >= sizeof(qry) ) memcpy(&qry, data, sizeof(qry));
    if ( qry.count > DP_PER_XML_XFER ) qry.count = DP_PER_XML_XFER;
    uint32_t act  = qry.num_first_dp;
    uint32_t last = act + qry.count;
    #if DEBUG_PARSER > 1
        DEBUG_PRINTF("data points %d..%d being queried, ", act, last-1 );
    #endif

    I2C_DP_Transfer_T *ptr  = (I2C_DP_Transfer_T *)buf;
    DPList_Elem_T *list = ( REF_Dp_list ? DP_find_nth(GUI_DP_LIST, act+1 ) : NULL );

    while ( list && act < last ) {
        ptr->ordinal_num  = act;
        ptr->DP_Id        = list->dtID;
        strncpy(ptr->DP_name, list->dpname, ID_MAXNAMELEN-1);
        ptr->DP_name[ID_MAXNAMELEN-1] = '\0';
        ptr->DP_datatype  = list->datatype;
        list              = DP_next(list);
        ptr++; act++;
        outsize           += sizeof(I2C_DP_Transfer_T);
    }

    #if DEBUG_PARSER > 1
        DEBUG_PRINTF("total size %d\n", outsize);
    #endif
    return outsize;
}
/*** EOC ***/

/*******************************************************************************
* COP***** 017 *****
* COP***** 037 ***** data and length are parameters, used by both links
* @brief Got a packet with raw data in it. copy to circular input buffer
*        and notify parser
* @note  executed in interrupt context
*        input is dropped while a parser reset is pending
*******************************************************************************/
static void inbuf_flush(const uint8_t *data, uint32_t len)
{
    if ( xml_reset_req || len == 0 ) return;
    uint32_t written = CircBuff_PutStr(&in, data, len);
    if ( written < len ) {
      DEBUG_PRINTF("Parser input overrun, %d chars lost\n", (int)(len-written));
      output_printf("Parser input overrun, %d chars lost\n", (int)(len-written));
    } else {
      #if DEBUG_PARSER > 1
          DEBUG_PRINTF("Parser input: wrote %d\n", written);
      #endif
    }
    TaskNotify(TASK_XML);
}
/*** EOC ***/

/*******************************************************************************
* COP***** 029 *****
* COP***** 037 ***** data and length are parameters, used by both links
* @brief Got a new datapoint value: store it and notify the XML task
* @note  executed in interrupt context
*        The value is dropped while a parser reset is pending. A packet with a
*        wrong length or sent while the slave is busy with the previous value
*        is counted as bad packet. memcpy: data is not aligned.
*******************************************************************************/
static void store_dp(const uint8_t *data, uint32_t len)
{
    if ( xml_reset_req ) return;
    if (    dp_set_pending
         || len <  I2C_DP_SET_HDRSIZE
         || len >= sizeof(dp_set)
         || data[offsetof(I2C_DP_Set_T, len)] != len - I2C_DP_SET_HDRSIZE ) {
        in_errors++;
        return;
    }
    memcpy(&dp_set, data, len);
    dp_set_pending = true;
    TaskNotify(TASK_XML);
}

/*******************************************************************************
* COP***** 029 *****
* @brief Convert the received value to a Variant
* @param datatype - type the datapoint expects
* @param v        - result, a string refers to dp_set.data
* @retval false, if the value does not match the type of the datapoint. Core1
*         does not check the type, a number would be used as text pointer.
* @note  all integer types are sent as int32, Core1 takes the low bytes
*        COP***** 033 ***** colors too, as 0xRRGGBB
*******************************************************************************/
static bool dp_set_to_variant(XML_Datatype_Enum datatype, Variant_T *v)
{
    int32_t i32;
    switch ( datatype ) {
      case GUI_STRING:
        if ( dp_set.type != GUI_STRING ) return false;
        V_Set_Str(v, (char *)dp_set.data, dp_set.len);
        return true;
      //COP***** 033 *****
      case GUI_RGB888:      /* 0xRRGGBB as int32 */
      case GUI_UINT8:
      case GUI_UINT16:
      case GUI_UINT32:
      case GUI_INT8:
      case GUI_INT16:
      case GUI_INT32:
        if ( dp_set.type != GUI_INT32 || dp_set.len != sizeof(i32) ) return false;
        memcpy(&i32, dp_set.data, sizeof(i32));
        V_Set_I32(v, i32);
        return true;
      default:
        return false;
    }
}

/*******************************************************************************
* COP***** 029 *****
* @brief Transfer a pending datapoint value to Core1
* @note  executed in task context
*        While an IPC message is in progress, the value stays pending: the IPC
*        FSM notifies TASK_XML when finished. Core1 changes its datapoint list
*        only while it handles an IPC message, so the list can be read here.
*******************************************************************************/
void dp_set_service(void)
{
    if ( !dp_set_pending || IPC_Busy() ) return;

    Variant_T v;
    DPList_Elem_T *dp = NULL;
    /* DP_Find_ID takes uint8_t */
    if ( REF_Dp_list && dp_set.DP_Id <= 255 ) dp = DP_Find_ID(GUI_DP_LIST, dp_set.DP_Id);

    if ( !dp )
        output_printf("DP %u: unknown ID\n", dp_set.DP_Id);
    else if ( !dp_set_to_variant(dp->datatype, &v) )
        output_printf("DP %u: wrong type\n", dp_set.DP_Id);
    else if ( !DP_Update_Core0(dp_set.DP_Id, &v) )
        output_printf("DP %u: send failed\n", dp_set.DP_Id);

    dp_set_pending = false;
}
/*** EOC ***/

static void dump_inbuf(void)
{
    #if DEBUG_PARSER > 0
        DEBUG_PRINTF("InCmd=(0x%02x) Data=",i2c_in.inflags);
        for ( int i=0; i < i2c_in.inlen; i++ )
          DEBUG_PRINTF(" %02x", i2c_in.inbytes[i]);
        DEBUG_PUTC('\n');
    #endif
}

/*******************************************************************************
* COP***** 017 *****
* @brief Input sequence is complete, handle it by examinating flag bits
* @note  executed in interrupt context
*        a parser reset uses malloc/free and must not be executed in interrupt
*        context, it is requested from task_handle_xml instead
*******************************************************************************/
void __not_in_flash_func(handle_inbuf)(void)
{
    switch ( i2c_in.inflags ) {
      case I2C_CMD_PARSER_RESET:
        //COP***** 039 ***** drop an old answer here, see i2c_feeder_init
        OUTBUF_INIT();
        xml_reset_req = true;
        TaskNotify(TASK_XML);
        break;
      /*** EOC ***/
      case I2C_CMD_QRY_STATUS:
        send_slave_flags();
        break;
      case I2C_CMD_QRY_VERSION:
        outbuf_binary(0);
        optr = build_Version_info(i2c_out.outbytes);
        break;
      case I2C_CMD_QRY_DPINFO:
        // dump_inbuf();
        outbuf_binary(0);
        optr = build_DP_info(i2c_out.outbytes);
        break;
      case I2C_CMD_GET_DP:
        // dump_inbuf();
        outbuf_binary(0);
        optr = build_DPs(i2c_out.outbytes, i2c_in.inbytes, i2c_in.inlen);
        break;
      //COP***** 029 *****
      case I2C_CMD_SET_DP:
        store_dp(i2c_in.inbytes, i2c_in.inlen);
        break;
      case I2C_CMD_RAW_DATA:
        inbuf_flush(i2c_in.inbytes, i2c_in.inlen);
        break;
      default:
          DEBUG_PRINTF("handle_inbuf: unknown packet type 0x%02x\n", i2c_in.inflags);
    } /* switch */

    INBUF_INIT();
}

/*******************************************************************************
* COP***** 037 *****
* @brief type of a command of the USB link
*******************************************************************************/
Feeder_Cmd_Enum feeder_cmd_type(uint8_t cmd)
{
    switch ( cmd ) {
      case I2C_CMD_PARSER_RESET:
      case I2C_CMD_SET_DP:
      case I2C_CMD_RAW_DATA:
        return FEEDER_CMD_SET;
      case I2C_CMD_QRY_STATUS:
      case PICO_FRAME_CMD_READ:
      case I2C_CMD_QRY_VERSION:
      case I2C_CMD_QRY_DPINFO:
      case I2C_CMD_GET_DP:
        return FEEDER_CMD_QUERY;
      default:
        return FEEDER_CMD_UNKNOWN;
    }
}

/*******************************************************************************
* COP***** 037 *****
* @brief Move the text of the output buffer to buf
* @retval number of chars, max. SLAVE_TXSIZE
*******************************************************************************/
static uint32_t take_text(uint8_t *buf)
{
    uint32_t irqstate = save_and_disable_interrupts();
    uint32_t len = optr;
    memcpy(buf, i2c_out.outbytes, len);
    OUTBUF_INIT();
    restore_interrupts(irqstate);
    return len;
}

/*******************************************************************************
* COP***** 037 *****
* @brief Execute a command of the USB link. The answer is returned at once and
*        does not use the output buffer, so pending text is not lost.
* @param cmd    - command, see i2c_specs.h and pico_frame.h
* @param data   - data of the command, not aligned
* @param len    - length of data
* @param answer - buffer for the answer, PICO_FRAME_MAX_DATA bytes, aligned
* @retval length of the answer, FEEDER_NOANSWER, or FEEDER_LATER if the command
*         cannot be accepted yet. In this case nothing has been changed, call it
*         again with the same data.
* @note  executed in interrupt context ( lower priority than I2C ), only while
*        the I2C link is switched off
*******************************************************************************/
int32_t feeder_exec(uint8_t cmd, const uint8_t *data, uint32_t len, uint8_t *answer)
{
    const uint8_t *end;
    switch ( cmd ) {
      case I2C_CMD_PARSER_RESET:
        xml_reset_req = true;
        TaskNotify(TASK_XML);
        break;
      case I2C_CMD_SET_DP:
        if ( xml_reset_req || dp_set_pending ) return FEEDER_LATER;
        store_dp(data, len);
        break;
      case I2C_CMD_RAW_DATA:
        /* same as I2C: the termination char ends the data */
        end = memchr(data, TERMINATION_CHAR, len);
        if ( end ) len = end - data;
        if ( xml_reset_req || CBUF_GET_FREE(in) < len ) return FEEDER_LATER;
        inbuf_flush(data, len);
        break;
      case I2C_CMD_QRY_STATUS:
        answer[0] = slave_flags();
        answer[1] = optr;
        return 2;
      case PICO_FRAME_CMD_READ:
        /* the reset clears the output buffer and writes the version text */
        if ( xml_reset_req ) return FEEDER_LATER;
        answer[0] = slave_flags();
        return 1 + take_text(answer+1);
      case I2C_CMD_QRY_VERSION:
        return build_Version_info(answer);
      case I2C_CMD_QRY_DPINFO:
        return build_DP_info(answer);
      case I2C_CMD_GET_DP:
        return build_DPs(answer, data, len);
      default:
        break;
    }
    return FEEDER_NOANSWER;
}

/*******************************************************************************
* COP***** 037 *****
* @brief Switch between I2C and USB: discard an incomplete packet and the output
*        buffer. Input already passed to the parser is not changed.
* @note  called with interrupts disabled
*******************************************************************************/
void feeder_link_reset(void)
{
    INBUF_INIT();
    OUTBUF_INIT();
    out_lost = 0;
}
/*** EOC ***/

/*******************************************************************************
* COP***** 017 *****
* @brief number of incomplete or bad packets since start ( for diagnostics )
*******************************************************************************/
uint16_t i2c_feeder_errors(void)
{
    return in_errors;
}

/*******************************************************************************
* COP***** 017 *****
* @brief Got one i2c input character, store it and check for sequence complete
* @note  executed in interrupt context
*        a packet with a length byte > MASTER_TXSIZE is skipped until the end of
*        the I2C transaction. In raw data, the termination char ends the packet,
*        it is not passed to the parser.
*******************************************************************************/
void __not_in_flash_func(inbuf_put)(char c)
{
    if ( iptr < sizeof(i2c_in) ) inbuf_raw[iptr] = c;
    iptr++;
    if ( iptr == 1 && i2c_in.inlen > MASTER_TXSIZE ) in_bad = true;
    if ( in_bad ) return;

    if ( iptr > WRAPPER_EXCESS_BYTES && i2c_in.inflags == I2C_CMD_RAW_DATA && c == TERMINATION_CHAR ) {
        i2c_in.inlen = iptr - WRAPPER_EXCESS_BYTES - 1;
        handle_inbuf();
    } else if ( iptr > 1 && INBUF_COMPLETE() ) {
        handle_inbuf();
    }
}

/*******************************************************************************
* COP***** 037 ***** moved from i2c_slave_handler
* @brief End of an I2C transaction: an incomplete packet is discarded
* @note  executed in interrupt context. No debug output here: printing in
*        interrupt context delays the I2C interrupt and causes more errors
*******************************************************************************/
void __not_in_flash_func(inbuf_end)(void)
{
    if ( !INBUF_EMPTY() ) {
        in_errors++;
        INBUF_INIT();
    }
}

/*******************************************************************************
* COP***** 037 ***** replaces out_byte: one call for all bytes
* @brief Master starts to read or continues: length and flags first, then the
*        data. The length of the data is fixed when the length byte is sent.
* @param data - result, pointer to the bytes to be sent next
* @retval number of these bytes, 0 if the master reads more than announced.
*         feeder_out_sent has to be called for every byte written to the FIFO
* @note  executed in interrupt context
*******************************************************************************/
uint32_t __not_in_flash_func(feeder_out_start)(const uint8_t **data)
{
    uint32_t end = WRAPPER_EXCESS_BYTES;
    out_reading  = true;
    if ( out_idx < WRAPPER_EXCESS_BYTES ) {
        if ( out_idx == 0 ) i2c_out.outlen = out_sendlen = optr;
        /* text may have been added since the status query */
        if ( !out_binary ) {
            i2c_out.outflags &= ~I2C_SLAVEFLAG_HASDATA;
            if ( out_sendlen ) i2c_out.outflags |= I2C_SLAVEFLAG_HASDATA;
        }
    } else {
        end += out_sendlen;
    }
    /* outlen, outflags and outbytes are contiguous */
    *data = (const uint8_t *)&i2c_out + out_idx;
    return ( out_idx < end ? end - out_idx : 0 );
}

/*******************************************************************************
* COP***** 037 *****
* @brief num bytes have been written to the TX FIFO
*******************************************************************************/
void __not_in_flash_func(feeder_out_sent)(uint32_t num)
{
    num    += out_idx;
    out_idx = ( num > 255 ? 255 : num );
}

/*******************************************************************************
* COP***** 017 *****
* @brief master read is finished
* COP***** 037 *****
* @param unsent - number of bytes, that were not sent ( still in TX FIFO )
*        no effect, if there was no read
*        - all data read: remove the sent data from the output buffer
*        - only length and flags read: next read continues with the data
*        - data read partially: next read starts again with length byte
* @note  executed in interrupt context
*******************************************************************************/
void __not_in_flash_func(feeder_out_finish)(uint32_t unsent)
{
    if ( !out_reading ) return;
    out_idx     = ( out_idx > unsent ? out_idx - unsent : 0 );
    out_reading = false;
    if ( out_idx >= out_sendlen + WRAPPER_EXCESS_BYTES ) {
        if ( optr > out_sendlen ) {
            memmove(i2c_out.outbytes, i2c_out.outbytes+out_sendlen, optr-out_sendlen);
            optr -= out_sendlen;
        } else {
            optr = 0;
        }
        if ( out_binary ) { optr = 0; out_binary = false; }
        out_idx = out_sendlen = 0;
    } else if ( out_idx == WRAPPER_EXCESS_BYTES && out_sendlen > 0 ) {
        /* keep out_idx */
    } else {
        out_idx = 0;
    }
}

/*******************************************************************************
* Init I2C interface:
*  - reset circular transfer buffer to XML parser to empty
*  - reset write interface to <empty>
* COP***** 039 *****
*  - the packet being received is not touched: the reset is executed in task
*    context, meanwhile the master may already send the next packet, which was
*    lost then. The packet with the reset itself has been removed by handle_inbuf
*  - for the same reason a binary answer or a read in progress is not touched,
*    it belongs to a query after the reset. Older ones are dropped by handle_inbuf
* Will be called by "xml_parser_init"
*******************************************************************************/
void i2c_feeder_init()
{
  CircBuff_SetEmpty(&in);
  //COP***** 039 *****
  if ( !out_binary && !out_reading ) OUTBUF_INIT();
  //COP***** 017 *****
  out_lost = 0;
  //COP***** 029 *****
  dp_set_pending = false;
}
#if USE_I2C_OUTPUT > 0
/*******************************************************************************
* COP***** 017 *****
* @brief prepare text output: report lost text chars first
* @note  called with interrupts disabled
* @retval false, if no text can be written ( binary answer pending )
*******************************************************************************/
static bool output_begin(void)
{
  if ( out_binary ) return false;
  if ( out_lost > 0 && OUTBUF_EMPTY() ) {
      optr = snprintf((char *)i2c_out.outbytes, SLAVE_TXSIZE, "(+%u lost) ", out_lost);
      out_lost = 0;
  }
  return true;
}

/*******************************************************************************
* COP***** 017 *****
* @brief count text chars, that did not fit into output buffer
*******************************************************************************/
static void output_lost(uint32_t num)
{
  out_lost = ( out_lost + num > 255 ? 255 : out_lost + num );
}

/*******************************************************************************
* COP***** 017 *****
* @brief put one char to i2c output buffer
* @param c - char to write
* @note  no effect, if output buffer is full
*        I2C interrupt is disabled while the output buffer is changed
*******************************************************************************/
void output_putch(char c)
{
  uint32_t irqstate = save_and_disable_interrupts();
  if ( !output_begin() || OUTBUF_FULL() )
      output_lost(1);
  else
      i2c_out.outbytes[optr++]=c;
  restore_interrupts(irqstate);
}

/*******************************************************************************
* COP***** 017 *****
* @brief put a string with specified length to output buffer
* @param str  - character vector
* @param len  - length of this vector
* @note  if not all characters will fit into output buffer, partial string
*        only is copied.
*        I2C interrupt is disabled while the output buffer is changed
*******************************************************************************/
void output_putsl( const char *in, uint8_t len )
{
  uint32_t irqstate = save_and_disable_interrupts();
  if ( !output_begin() ) {
      output_lost(len);
  } else {
      uint8_t maxlen = ( len > OUTBUF_FREE() ? OUTBUF_FREE() : len );
      memmove(i2c_out.outbytes+optr, in, maxlen);
      optr +=maxlen;
      output_lost(len-maxlen);
  }
  restore_interrupts(irqstate);
}
/*** EOC ***/

/******************************************************************************
 * @brief put a NULL terminated stringto output buffer
 * @param str  - NULL terminated character vector
 * @note  if not all characters will fit into output buffer, partial string
 *        only is copied.
 *****************************************************************************/
void output_puts(const char *in)
{
  output_putsl(in, strlen(in) );
}

/*******************************************************************************
* COP***** 017 *****
* @brief pprintf function to write to output buffer
* @param standard printf arguments
* @note  if not all characters will fit into output buffer, partial printf
*        result only is copied.
* COP***** 021 *****
*        The text is formatted into a local buffer first, interrupts are
*        disabled only while it is copied to the output buffer ( vsnprintf
*        would delay the I2C interrupt ).
*******************************************************************************/
int output_printf(const char *format, ...)
{
  char buf[SLAVE_TXSIZE+1];
  va_list args;
  va_start (args, format);
  int written = vsnprintf(buf, sizeof(buf), format, args );
  va_end (args);
  if ( written <= 0 ) return written;

  /* number of written bytes does count chars that _should_ have been */
  /* written, if buf was sufficiently large, not the number actually  */
  /* written                                                          */
  uint32_t len = ( (uint32_t)written < sizeof(buf) ? (uint32_t)written : sizeof(buf)-1 );

  uint32_t irqstate = save_and_disable_interrupts();
  if ( output_begin() ) {
      uint32_t maxlen = OUTBUF_FREE();
      if ( len > maxlen ) len = maxlen;
      memcpy(i2c_out.outbytes+optr, buf, len);
      optr += len;
      output_lost((uint32_t)written - len);
  } else {
      output_lost((uint32_t)written);
  }
  restore_interrupts(irqstate);
  return written;
}
/*** EOC ***/
#endif

  /**
  * @}
  */


