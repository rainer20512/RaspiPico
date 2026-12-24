/**
  ******************************************************************************
  * @file    test/xml/mocks.c
  * @brief   Host test: mocks for GUI, IPC, task, I2C hardware and interrupts
  ******************************************************************************
  */
#include "mocks.h"
#include <stdlib.h>
#include "hardware/sync.h"
#include "hardware/irq.h"
#include "dev/i2cx.h"
#include "task/minitask.h"
#include "system/ipc_msg.h"
#include "system/util.h"
#include "../GUI/gui_edit.h"
#include "../GUI/gui_ops.h"
#include "../../GUI/dp_lists.h"

#define LOGSIZE 65536
char     mock_gui_log[LOGSIZE];
size_t   mock_gui_len;
uint32_t mock_send_count;
const char *mock_invalid_value = "!invalid!";
bool     mock_ipc_busy;
bool     mock_ipc_autobusy = true;
uint32_t mock_notify_mask;
int      mock_irq_disabled;
uint8_t  mock_tx[1024];
size_t   mock_tx_len;
char     mock_dbg_log[LOGSIZE];
size_t   mock_dbg_len;
i2c_inst_t mock_i2c1;
uint8_t  my_i2c_addr = 0x24;            /* defined in main.c of Core0 */

/* globals of the real system */
const char      *LVGL_VersinfoStr0 = "9.4.0";
DPList_Elem_T  **REF_Dp_list       = NULL;
GUI_Screen_T     cur_screen;
GUI_Style_T      cur_style;
GUI_Label_T      cur_label;
GUI_Arc_T        cur_arc;
GUI_Scale_T      cur_scale;
GUI_Image_T      cur_image;
GUI_Datapoint_T  cur_dp;

static const char *elemname ( GUI_Edit_Enum t )
{
    switch ( t ) {
      case GUI_ELEM_SCREEN:    return "screen";
      case GUI_ELEM_STYLE:     return "style";
      case GUI_ELEM_LABEL:     return "label";
      case GUI_ELEM_ARC:       return "arc";
      case GUI_ELEM_SCALE:     return "scale";
      case GUI_ELEM_IMAGE:     return "image";
      case GUI_ELEM_DATAPOINT: return "datapoint";
      default:                 return "?";
    }
}

static void vappend ( char *buf, size_t *len, const char *format, va_list args )
{
    if ( *len >= LOGSIZE - 1 ) return;
    int n = vsnprintf(buf + *len, LOGSIZE - *len, format, args);
    if ( n > 0 ) *len += ( (size_t)n < LOGSIZE - *len ) ? (size_t)n : LOGSIZE - 1 - *len;
}

void mock_gui_printf ( const char *format, ... )
{
    va_list args;
    va_start(args, format);
    vappend(mock_gui_log, &mock_gui_len, format, args);
    va_end(args);
}

void mock_dbg ( const char *format, ... )
{
    va_list args;
    va_start(args, format);
    vappend(mock_dbg_log, &mock_dbg_len, format, args);
    va_end(args);
}

void mock_reset ( void )
{
    mock_gui_len = mock_dbg_len = 0;
    mock_gui_log[0] = mock_dbg_log[0] = '\0';
    mock_send_count = 0;
    mock_ipc_busy = false;
    mock_ipc_autobusy = true;
    mock_notify_mask = 0;
    mock_irq_disabled = 0;
    mock_tx_len = 0;
    mock_invalid_value = "!invalid!";
    mock_dp_fail = false;
}

/*---------------------------------------------------------------------------- GUI */
uint32_t GUI_Edit_SetUsedBits ( const GUI_Edit_T *editdata, uint32_t andMask, uint32_t orMask )
{
    if ( !editdata ) { fprintf(stderr, "GUI_Edit_SetUsedBits(NULL)\n"); abort(); }
    mock_gui_printf("NEW %s\n", elemname(editdata->gui_elem_type));
    UNUSED(andMask); UNUSED(orMask);
    return 0;
}

bool GUI_Edit_SetItem ( char *arg, size_t argsize, const GUI_Edit_T *edit, uint32_t idx )
{
    if ( !edit || idx >= edit->count ) { fprintf(stderr, "GUI_Edit_SetItem: bad args\n"); abort(); }
    if ( strlen(arg) != argsize ) { fprintf(stderr, "GUI_Edit_SetItem: value not NUL terminated\n"); abort(); }
    mock_gui_printf("SET %s %s=%.*s\n", elemname(edit->gui_elem_type), edit->receipe[idx].elem_name, (int)argsize, arg);
    return strcmp(arg, mock_invalid_value) != 0;
}

void GUI_new_or_update_entry_Core0 ( uint8_t *data, GUI_Edit_Enum gui_elem )
{
    const GUI_Edit_T *edit = Find_EditInfoByType(gui_elem);
    if ( mock_ipc_busy ) { fprintf(stderr, "send while IPC busy\n"); abort(); }
    if ( !edit || edit->workspace != data ) { fprintf(stderr, "send: wrong workspace\n"); abort(); }
    mock_gui_printf("SEND %s\n", elemname(gui_elem));
    mock_send_count++;
    if ( mock_ipc_autobusy ) mock_ipc_busy = true;
}

void GUI_edit_dump_all ( const GUI_Edit_T *editdata, bool padded )
{
    UNUSED(editdata); UNUSED(padded);
}

/*---------------------------------------------------------------------------- datapoints */
static DPList_Elem_T  dp_elems[16];
static DPList_Elem_T *dp_head;

void mock_dp_setup ( int n )
{
    dp_head = NULL;
    REF_Dp_list = NULL;
    if ( n <= 0 ) return;
    for ( int i = 0; i < n && i < 16; i++ ) {
        memset(&dp_elems[i], 0, sizeof(dp_elems[i]));
        snprintf(dp_elems[i].dpname, sizeof(dp_elems[i].dpname), "DP%d", i);
        dp_elems[i].dtID     = (uint8_t)(100 + i);
        dp_elems[i].datatype = GUI_INT16;
        dp_elems[i].next     = ( i + 1 < n ) ? &dp_elems[i+1] : NULL;
    }
    dp_head = &dp_elems[0];
    REF_Dp_list = &dp_head;
}

uint8_t DP_Count ( DPList_Elem_T *list )
{
    uint8_t cnt = 0;
    for ( ; list; list = list->next ) cnt++;
    return cnt;
}

DPList_Elem_T *DP_find_nth ( DPList_Elem_T *list, uint32_t position )
{
    if ( position < 1 ) return NULL;
    while ( list ) {
        if ( --position == 0 ) break;
        list = list->next;
    }
    return list;
}

DPList_Elem_T *DP_Find_ID ( DPList_Elem_T *list, uint8_t id )
{
    for ( ; list; list = list->next ) if ( list->dtID == id ) return list;
    return NULL;
}

void mock_dp_settype ( int idx, int datatype ) { dp_elems[idx].datatype = datatype; }

bool mock_dp_fail;
bool DP_Update_Core0 ( uint8_t id, Variant_T *v )
{
    if ( mock_ipc_busy ) { fprintf(stderr, "DP send while IPC busy\n"); abort(); }
    if ( mock_dp_fail ) return false;
    if ( v->type == VAR_STRING )     mock_gui_printf("DP %u STR %.*s\n", id, v->str.len, v->str.text);
    else if ( v->type == VAR_INT32 ) mock_gui_printf("DP %u I32 %d\n", id, (int)v->i32);
    else { fprintf(stderr, "DP_Update_Core0: wrong variant type\n"); abort(); }
    if ( mock_ipc_autobusy ) mock_ipc_busy = true;
    return true;
}

DPList_Elem_T *DP_next ( DPList_Elem_T *list )
{
    return list ? list->next : NULL;
}

/*---------------------------------------------------------------------------- system */
bool IPC_Busy ( void )           { return mock_ipc_busy; }
void TaskNotify ( uint32_t num ) { mock_notify_mask |= 1u << num; }

void Error_Handler_XX ( int32_t code, char *file, int line )
{
    fprintf(stderr, "Error_Handler_XX(%d) %s:%d\n", (int)code, file, line);
    abort();
}

uint32_t save_and_disable_interrupts ( void ) { mock_irq_disabled++; return 0x55; }
uint8_t  mock_i2c_irq_prio = 0x80;
void irq_set_priority ( unsigned int num, uint8_t prio ) { if ( num == I2C1_IRQ ) mock_i2c_irq_prio = prio; }
void restore_interrupts ( uint32_t status )
{
    if ( status != 0x55 || mock_irq_disabled <= 0 ) { fprintf(stderr, "restore_interrupts mismatch\n"); abort(); }
    mock_irq_disabled--;
}

/*---------------------------------------------------------------------------- I2C */
i2c_hw_t mock_i2c1_hw;
static uint8_t  rxq[1024];
static size_t   rxq_rd, rxq_wr;
static uint8_t  txfifo[16];
int      mock_txfifo_count;
uint32_t mock_master_remaining;
static uint32_t us_clock;

void   mock_rx_push ( uint8_t c ) { if ( rxq_wr < sizeof(rxq) ) rxq[rxq_wr++] = c; }
size_t mock_rx_count ( void )     { return rxq_wr - rxq_rd; }

uint8_t mock_txfifo_pop ( void )
{
    uint8_t c = txfifo[0];
    memmove(txfifo, txfifo + 1, sizeof(txfifo) - 1);
    mock_txfifo_count--;
    mock_i2c1_hw.txflr = mock_txfifo_count;
    return c;
}

void mock_txfifo_flush ( void ) { mock_txfifo_count = 0; mock_i2c1_hw.txflr = 0; }

/* the master reads one byte from the TX FIFO */
static void master_take ( void )
{
    uint8_t c = mock_txfifo_pop();
    if ( mock_tx_len < sizeof(mock_tx) ) mock_tx[mock_tx_len++] = c;
    if ( --mock_master_remaining == 0 ) mock_i2c1_hw.raw_intr_stat |= I2C_IC_RAW_INTR_STAT_STOP_DET_BITS;
}

i2c_hw_t *i2c_get_hw ( i2c_inst_t *i2c ) { UNUSED(i2c); return &mock_i2c1_hw; }
uint32_t time_us_32 ( void ) { return us_clock += 10; }
void    i2c_init_all ( void ) {}
void    i2c_slave_init ( i2c_inst_t *i2c, uint8_t address, i2c_slave_handler_t handler ) { UNUSED(i2c); UNUSED(address); UNUSED(handler); }
uint8_t i2c_read_byte_raw ( i2c_inst_t *i2c )
{
    UNUSED(i2c);
    if ( rxq_rd >= rxq_wr ) { fprintf(stderr, "read from empty RX FIFO\n"); abort(); }
    uint8_t c = rxq[rxq_rd++];
    if ( rxq_rd == rxq_wr ) rxq_rd = rxq_wr = 0;
    return c;
}
size_t  i2c_get_read_available ( i2c_inst_t *i2c ) { UNUSED(i2c); return mock_rx_count(); }
void    i2c_write_byte_raw ( i2c_inst_t *i2c, uint8_t value )
{
    UNUSED(i2c);
    if ( mock_txfifo_count >= 16 ) { fprintf(stderr, "write to full TX FIFO\n"); abort(); }
    txfifo[mock_txfifo_count++] = value;
    mock_i2c1_hw.txflr = mock_txfifo_count;
}
/* while the slave fills the FIFO, the master keeps reading */
size_t  i2c_get_write_available ( i2c_inst_t *i2c )
{
    UNUSED(i2c);
    if ( mock_txfifo_count == 16 && mock_master_remaining > 0 ) master_take();
    return 16 - mock_txfifo_count;
}
