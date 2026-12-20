/**
  ******************************************************************************
  * @file    test/ipc/test_core1.c
  * @brief   Host tests for the IPC, Core1 view (RP2040_M0_1)
  *
  * Unity build like test_core0.c. The test plays Core0: it provides the
  * mutex and buffers Core0 would own, writes the fixed buffer at
  * IPC_FIXEDBUFPOS (mapped at 0x20041000 by mock_map_fixed) and answers
  * the words Core1 pushes.
  * Test IDs refer to analyse/IPC-Testfaelle.md
  ******************************************************************************
  */
#include "../../common/src/system/ipc.c"
#include "../../common/src/system/ipc_fsm.c"
#include "../../common/src/system/ipc_msg.c"

#include <stdlib.h>
#include "mock_pico.h"
#include "mock_app.h"
#include "test.h"

/* owned by Core0 on the target */
static mutex_t   c0_m1to0;
static IPC_BuffT c0_buf0to1 __attribute__((aligned(4)));
static IPC_BuffT c0_buf1to0 __attribute__((aligned(4)));
static uint8_t  *fixedmem;

static int  ack_calls;  static bool ack_last;
static int  fin_calls;  static bool fin_last;
static void ack_cb(bool b) { ack_calls++; ack_last = b; }
static void fin_cb(bool b) { fin_calls++; fin_last = b; }

static uint32_t P(uint8_t flags, uint8_t id, uint16_t sid)
{
  IPC_PacketT p;
  p.cooked.flags = flags; p.cooked.MsgID = id; p.cooked.SendID = sid;
  return p.raw;
}
static IPC_PacketT W(uint32_t raw) { IPC_PacketT p; p.raw = raw; return p; }
static void irq1(void) { core1_sio_irq_handler(); }

/* what Core0_Init_IPC_Comm_Internal writes into the fixed buffer */
static void core0_writes_fixedbuf(void)
{
  IPC_EssentialT *e = (IPC_EssentialT *)fixedmem;
  e->m1to0    = &c0_m1to0;
  e->pbuf0to1 = &c0_buf0to1;
  e->pbuf1to0 = &c0_buf1to0;
}

/* Core0 sends INIT, Core1 handles it in task_handle_ipc1 */
static void do_init(void)
{
  core0_writes_fixedbuf();
  mock_fifo_inject(P(MSG_FLAG_PLD, IPC_MSG_0TO1_INIT, 1));
  irq1();
  mock_run_tasks(20);
  uint32_t w; mock_fifo_take(&w);   /* drop the ACK */
}

static void test_setup(void)
{
  mock_reset();
  mock_app_reset();
  MOCK.core = 1;
  memset(&ipcfsm, 0, sizeof(ipcfsm));
  memset(&wait_timer, 0, sizeof(wait_timer));
  memset(&RECV_msg0to1, 0, sizeof(RECV_msg0to1));
  memset(&c0_m1to0, 0, sizeof(c0_m1to0));
  memset(&c0_buf0to1, 0, sizeof(c0_buf0to1));
  memset(&c0_buf1to0, 0, sizeof(c0_buf1to0));
  memset(fixedmem, 0, IPC_FIXEDBUFSIZE);
  memset(&core1_bootinfo, 0, sizeof(core1_bootinfo));
  pm1to0 = NULL; pbuf0to1 = NULL; pbuf1to0 = NULL;
  onAck = NULL;
  actual_fsm = NULL;
  ack_calls = fin_calls = 0;
  ack_last = fin_last = false;
  IPC_Init_Core1();
  mock_task_set(TASK_FSM,  task_handle_fsm);
  mock_task_set(TASK_IPC1, task_handle_ipc1);
}

/* Core0 answers the last pushed word with an ACK */
static IPC_PacketT core0_acks(bool withPayload)
{
  uint32_t w = 0;
  CHECK(mock_fifo_take(&w));
  IPC_PacketT p = W(w);
  p.cooked.flags = MSG_FLAG_ACK | (withPayload ? MSG_FLAG_PLD : 0);
  mock_fifo_inject(p.raw);
  irq1();
  mock_run_tasks(20);
  return W(w);
}

/*===========================================================================*/
TEST(IPC_02, "IPC_Init_Core1: IRQ handler set and enabled, first SendID 1")
{
  CHECK(MOCK.handler[SIO_FIFO_IRQ_NUM(1)] == core1_sio_irq_handler);
  CHECK(MOCK.irq_enabled[SIO_FIFO_IRQ_NUM(1)]);
  IPC_SignalCore1to0(IPC_MSG_1TO0_ECHO, false, NULL);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(W(w).cooked.SendID, 1);
}

TEST(IPC_20, "Core1 claim free mutex (after INIT): true")
{
  do_init();
  CHECK(IPC_Core1_ClaimMutexNoWait(true));
  CHECK(c0_m1to0.locked);
}

TEST(IPC_21, "Core1 claim locked mutex: false + debug text")
{
  do_init();
  c0_m1to0.locked = true;
  CHECK(!IPC_Core1_ClaimMutexNoWait(true));
  CHECK(mock_log_contains("Core1 IPC-Mutex could not be claimed"));
}

TEST(IPC_22, "Core1 release mutex")
{
  do_init();
  IPC_Core1_ClaimMutexNoWait(true);
  CHECK(IPC_Core1_ClaimMutexNoWait(false));
  CHECK(!c0_m1to0.locked);
}

TEST(IPC_23, "Core1 claim with pm1to0 == NULL: NULL access (guard in 011 needed)")
{
  IPC_Core1_ClaimMutexNoWait(true);
  CHECK_EQ(MOCK.mutex_null_access, 1);
  NOTE("ClaimMutexNoWait itself has no NULL check, the send functions (011) must guard it");
}

/* IPC-38: mirror of IPC-30..37 */
TEST(IPC_38a, "Core1 request: stored, TASK_IPC1 notified, no onAck")
{
  onAck = ack_cb;
  mock_fifo_inject(P(MSG_FLAG_PLD, IPC_MSG_0TO1_DATAPOINT, 5));
  irq1();
  CHECK_EQ(RECV_msg0to1.raw, P(MSG_FLAG_PLD, IPC_MSG_0TO1_DATAPOINT, 5));
  CHECK_EQ(MOCK.task_notify_count[TASK_IPC1], 1);
  CHECK_EQ(ack_calls, 0);
}

TEST(IPC_38b, "Core1 ACK matching / with PLD / wrong ID")
{
  do_init();
  onAck = ack_cb;
  RECV_msg0to1.raw = 0x11223344;
  mock_fifo_inject(P(MSG_FLAG_ACK, IPC_MSG_1TO0_ECHO, 1));
  irq1();
  CHECK_EQ(ack_calls, 1); CHECK(ack_last);
  CHECK_EQ(SEND_msg1to0, 2);
  CHECK_EQ(RECV_msg0to1.raw, 0x11223344);
  strcpy((char *)c0_buf0to1.buff, "AB");
  mock_fifo_inject(P(MSG_FLAG_ACK | MSG_FLAG_PLD, IPC_MSG_1TO0_ECHO, 2));
  irq1();
  CHECK_EQ(ack_calls, 2); CHECK(ack_last);
  CHECK(strcmp((char *)c0_buf1to0.buff, "BC") == 0);   /* Core1_Handle_Echo ran */
  mock_fifo_inject(P(MSG_FLAG_ACK, IPC_MSG_1TO0_ECHO, 77));
  irq1();
  CHECK_EQ(ack_calls, 3); CHECK(!ack_last);
  CHECK_EQ(SEND_msg1to0, 3);
  CHECK(mock_log_contains("Core1 FIFO Recv wrong Ack"));
}

TEST(IPC_38c, "Core1 request + ACK in one IRQ (both orders): request kept")
{
  onAck = ack_cb;
  mock_fifo_inject(P(0, IPC_MSG_0TO1_GUIRESET, 9));
  mock_fifo_inject(P(MSG_FLAG_ACK, 3, 1));
  irq1();
  CHECK_EQ(RECV_msg0to1.raw, P(0, IPC_MSG_0TO1_GUIRESET, 9));
  mock_fifo_inject(P(MSG_FLAG_ACK, 3, 2));
  mock_fifo_inject(P(0, IPC_MSG_0TO1_GUIRESET, 10));
  irq1();
  CHECK_EQ(RECV_msg0to1.raw, P(0, IPC_MSG_0TO1_GUIRESET, 10));
  CHECK_EQ(ack_calls, 2);
  CHECK_EQ(MOCK.clear_irq_calls, 2);
}

TEST(IPC_53, "SignalCore1to0 / AckCore1to0 packet content")
{
  IPC_SignalCore1to0(9, true, ack_cb);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_PLD, 9, 1));
  CHECK(onAck == ack_cb);
  IPC_AckCore1to0(W(P(MSG_FLAG_PLD, 8, 0x4321)));
  CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_ACK | MSG_FLAG_PLD, 8, 0x4321));
}

TEST(IPC_60, "Core1 Abandon: next message ID+1, late ACK rejected")
{
  do_init();
  IPC_SignalCore1to0(9, false, ack_cb);
  IPC_Core1_AbandonSendID();
  mock_fifo_inject(P(MSG_FLAG_ACK, 9, 1));
  irq1();
  CHECK(!ack_last);
  CHECK_EQ(SEND_msg1to0, 2);
}

/*----- messages -----------------------------------------------------------*/
TEST(MSG_01, "Both Core1 send functions accepted after INIT")
{
  do_init();
  CHECK(Core1_SendEcho(NULL, fin_cb));
  mock_run_tasks(20);
  core0_acks(false);
  CHECK(Core1_SendErrMsg("hello", fin_cb));
  mock_run_tasks(20);
  core0_acks(false);
  CHECK_EQ(fin_calls, 2); CHECK(fin_last);
  CHECK(!c0_m1to0.locked);
}

TEST(MSG_02, "Core1 send rejected while busy")
{
  do_init();
  CHECK(Core1_SendErrMsg("one", fin_cb));
  mock_run_tasks(20);
  int pushes = MOCK.push_calls;
  CHECK(!Core1_SendErrMsg("two", fin_cb));
  CHECK(!Core1_SendEcho(NULL, fin_cb));
  CHECK_EQ(MOCK.push_calls, pushes);
  CHECK(memcmp(c0_buf1to0.buff, "one", 3) == 0);
}

TEST(MSG_17, "Core1 no ACK: Abandon on Core1 counter, FAIL")
{
  do_init();
  Core1_SendErrMsg("x", fin_cb);
  mock_run_tasks(20);
  mock_timer_fire(&wait_timer); mock_run_tasks(20);
  mock_timer_fire(&wait_timer); mock_run_tasks(20);
  CHECK_EQ(SEND_msg1to0, 2);
  CHECK_EQ(fin_calls, 1); CHECK(!fin_last);
  CHECK(!c0_m1to0.locked);
}

TEST(MSG_21, "End of message on Core1 does not notify TASK_XML")
{
  do_init();
  Core1_SendErrMsg("x", fin_cb);
  mock_run_tasks(20);
  core0_acks(false);
  CHECK_EQ(fin_calls, 1);
  CHECK_EQ(MOCK.task_notify_count[TASK_XML], 0);
}

TEST(MSG_31, "task_handle_ipc1: ACK with PLD if handler made payload, else without")
{
  do_init();
  RECV_msg0to1.raw = P(0, IPC_MSG_0TO1_QRY_VERSNINFO, 4);
  task_handle_ipc1(0);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_ACK | MSG_FLAG_PLD, IPC_MSG_0TO1_QRY_VERSNINFO, 4));
  RECV_msg0to1.raw = P(MSG_FLAG_PLD, IPC_MSG_0TO1_GUIRESET, 5);
  task_handle_ipc1(0);
  CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_ACK, IPC_MSG_0TO1_GUIRESET, 5));
  CHECK_EQ(APP.gui_reset_calls, 1);
}

TEST(MSG_34, "Core1 send functions before INIT: false, nothing sent")
{
  CHECK(!Core1_SendErrMsg("early", fin_cb));
  CHECK(!Core1_SendEcho(NULL, fin_cb));
  CHECK(!IPC_Busy());
  CHECK_EQ(MOCK.push_calls, 0);
  CHECK_EQ(MOCK.mutex_null_access, 0);
}

TEST(MSG_35, "INIT on Core1: pointers taken from fixed buffer, ACK without PLD")
{
  core0_writes_fixedbuf();
  mock_fifo_inject(P(MSG_FLAG_PLD, IPC_MSG_0TO1_INIT, 1));
  irq1();
  mock_run_tasks(20);
  CHECK(pm1to0 == &c0_m1to0);
  CHECK(pbuf0to1 == &c0_buf0to1);
  CHECK(pbuf1to0 == &c0_buf1to0);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_ACK, IPC_MSG_0TO1_INIT, 1));
}

TEST(MSG_36, "QRY_VERSNINFO / QRY_GUIINFO answers packed by Core1")
{
  do_init();
  RECV_msg0to1.raw = P(0, IPC_MSG_0TO1_QRY_VERSNINFO, 2);
  task_handle_ipc1(0);
  const char *pv; memcpy(&pv, c0_buf1to0.buff, sizeof(pv));
  CHECK(pv == LVGL_VersinfoStr1);
  CHECK_EQ(c0_buf1to0.uSize, sizeof(const char *));
  RECV_msg0to1.raw = P(0, IPC_MSG_0TO1_QRY_GUIINFO, 3);
  task_handle_ipc1(0);
  List_Elem_T *il; DPList_Elem_T **dl;
  memcpy(&il, c0_buf1to0.buff, sizeof(il));
  memcpy(&dl, c0_buf1to0.buff + sizeof(il), sizeof(dl));
  CHECK(il == GUI_item_list);
  CHECK(dl == &GUI_Dp_list);
  CHECK_EQ(c0_buf1to0.uSize, 2 * sizeof(void *));
}

TEST(MSG_38, "GUIELEM / DATAPOINT / GUIRESET dispatched with buffer and size")
{
  do_init();
  c0_buf0to1.uSize = 12;
  RECV_msg0to1.raw = P(MSG_FLAG_PLD, IPC_MSG_0TO1_GUIELEM, 2);
  task_handle_ipc1(0);
  CHECK_EQ(APP.lvgl_obj_calls, 1);
  CHECK(APP.lvgl_obj_data == c0_buf0to1.buff);
  CHECK_EQ(APP.lvgl_obj_len, 12);
  c0_buf0to1.uSize = 7;
  RECV_msg0to1.raw = P(MSG_FLAG_PLD, IPC_MSG_0TO1_DATAPOINT, 3);
  task_handle_ipc1(0);
  CHECK_EQ(APP.dp_update_calls, 1);
  CHECK_EQ(APP.dp_update_len, 7);
  RECV_msg0to1.raw = P(0, 200, 4);
  task_handle_ipc1(0);
  CHECK(mock_log_contains("No handler for IPC msg #200"));
  uint32_t w; int acks = 0;
  while ( mock_fifo_take(&w) ) acks++;
  CHECK_EQ(acks, 3);                    /* unknown msg is acknowledged, too */
}

TEST(MSG_39, "ErrMsg text copied without NUL, uSize = strlen")
{
  do_init();
  memset(c0_buf1to0.buff, 'z', sizeof(c0_buf1to0.buff));
  Core1_SendErrMsg("Err: dup", fin_cb);
  mock_run_tasks(20);
  CHECK_EQ(c0_buf1to0.uSize, 8);
  CHECK(memcmp(c0_buf1to0.buff, "Err: dup", 8) == 0);
  CHECK_EQ(c0_buf1to0.buff[8], 'z');
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 1));
}

TEST(BOOT_01, "Core1_Read_BootInfo copies DMA channels from the fixed buffer")
{
  IPC_BootInfoT *b = (IPC_BootInfoT *)fixedmem;
  b->c1_uart_dma_chan = 5; b->c1_spi_dma_chan = 6;
  Core1_Read_BootInfo();
  CHECK_EQ(core1_bootinfo.c1_uart_dma_chan, 5);
  CHECK_EQ(core1_bootinfo.c1_spi_dma_chan, 6);
}

/*===========================================================================*/
static int map_fixed(void)
{
  fixedmem = mock_map_fixed(0x20041000, 0x100);
  if ( !fixedmem || fixedmem != (uint8_t *)ipc_fixedbuffptr ) {
    printf("cannot map memory at 0x20041000 (IPC_FIXEDBUFPOS), Core1 tests skipped\n");
    return 0;
  }
  return 1;
}

TEST_MAIN_BEGIN("IPC host tests, Core1 (RP2040_M0_1)")
  if ( !map_fixed() ) return 1;
  RUN(IPC_02);
  RUN(IPC_20); RUN(IPC_21); RUN(IPC_22); RUN(IPC_23);
  RUN(IPC_38a); RUN(IPC_38b); RUN(IPC_38c);
  RUN(IPC_53); RUN(IPC_60);
  RUN(MSG_01); RUN(MSG_02); RUN(MSG_17); RUN(MSG_21);
  RUN(MSG_31); RUN(MSG_34); RUN(MSG_35); RUN(MSG_36); RUN(MSG_38); RUN(MSG_39);
  RUN(BOOT_01);
TEST_MAIN_END()
