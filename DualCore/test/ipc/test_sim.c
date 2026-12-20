/**
  ******************************************************************************
  * @file    test/ipc/test_sim.c
  * @brief   Host tests for the IPC in CORE1_SIM mode (RP2040_M0_0 + CORE1_SIM)
  *
  * Both sides run in one process, like CORE1_SIM on the Pico. On the target
  * the linker places .ipc_fixed at IPC_FIXEDBUFPOS (0x20041000). On the host
  * ipc_fixedbuff is an ordinary array, so the test copies it to the mapped
  * address before Core1's task runs (mock hook before_task).
  * Test IDs refer to analyse/IPC-Testfaelle.md
  ******************************************************************************
  */
#include "../../common/src/system/ipc.c"
#include "../../common/src/system/ipc_fsm.c"
#include "../../common/src/system/ipc_msg.c"

#include "mock_pico.h"
#include "mock_app.h"
#include "test.h"

static uint8_t *fixedmem;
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

/* emulates the linker placement of .ipc_fixed at IPC_FIXEDBUFPOS */
static void sync_fixedbuf(uint32_t num)
{
  if ( num == TASK_IPC1 ) memcpy(fixedmem, ipc_fixedbuff, IPC_FIXEDBUFSIZE);
}

static void test_setup(void)
{
  mock_reset();
  mock_app_reset();
  MOCK.core = 0;
  memset(&ipcfsm, 0, sizeof(ipcfsm));
  memset(&wait_timer, 0, sizeof(wait_timer));
  memset(&RECV_msg1to0, 0, sizeof(RECV_msg1to0));
  memset(&RECV_msg0to1, 0, sizeof(RECV_msg0to1));
  memset(&buf0to1, 0, sizeof(buf0to1));
  memset(&buf1to0, 0, sizeof(buf1to0));
  memset(&m0to1, 0, sizeof(m0to1));
  memset(&m1to0, 0, sizeof(m1to0));
  memset(ipc_fixedbuff, 0, sizeof(ipc_fixedbuff));
  memset(fixedmem, 0, IPC_FIXEDBUFSIZE);
  pm1to0 = NULL; pbuf0to1 = NULL; pbuf1to0 = NULL;
  onAck = NULL;
  actual_fsm = NULL;
  LVGL_VersinfoStr0 = NULL; REF_item_list = NULL; REF_Dp_list = NULL;
  ack_calls = fin_calls = 0;
  ack_last = fin_last = false;
  IPC_Init_Core0();
  IPC_Init_Core1();
  MOCK.before_task = sync_fixedbuf;
  mock_task_set(TASK_FSM,  task_handle_fsm);
  mock_task_set(TASK_IPC0, task_handle_ipc0);
  mock_task_set(TASK_IPC1, task_handle_ipc1);
}

static void do_init(void)
{
  CHECK(Core0_Init_IPC_Comm(NULL, fin_cb));
  mock_run_tasks(50);
  fin_calls = 0;
}

/*===========================================================================*/
TEST(IPC_03, "IPC_Init_Core1 under SIM: no Core1 IRQ handler")
{
  CHECK(MOCK.handler[SIO_FIFO_IRQ_NUM(1)] == NULL);
  CHECK(!MOCK.irq_enabled[SIO_FIFO_IRQ_NUM(1)]);
  CHECK(MOCK.handler[SIO_FIFO_IRQ_NUM(0)] == core0_sio_irq_handler);
}

TEST(IPC_70, "SignalCore0to1 under SIM: no FIFO push, RECV_msg0to1, TASK_IPC1")
{
  IPC_SignalCore0to1(IPC_MSG_0TO1_ECHO, true, ack_cb);
  CHECK_EQ(MOCK.push_calls, 0);
  CHECK_EQ(RECV_msg0to1.raw, P(MSG_FLAG_PLD, IPC_MSG_0TO1_ECHO, 1));
  CHECK_EQ(MOCK.task_notify_count[TASK_IPC1], 1);
}

TEST(IPC_71, "AckCore1to0 under SIM: handled directly, RECV_msg1to0 untouched")
{
  IPC_PacketT p; p.raw = P(0, IPC_MSG_0TO1_GUIRESET, 1);
  onAck = ack_cb;
  RECV_msg1to0.raw = 0xCAFEBABE;
  IPC_AckCore1to0(p);
  CHECK_EQ(MOCK.push_calls, 0);
  CHECK_EQ(ack_calls, 1); CHECK(ack_last);
  CHECK_EQ(RECV_msg1to0.raw, 0xCAFEBABE);
  CHECK_EQ(SEND_msg0to1, 2);
}

TEST(SIM_01, "INIT end to end: Core1 gets mutex and buffers of Core0")
{
  CHECK(Core0_Init_IPC_Comm(NULL, fin_cb));
  mock_run_tasks(50);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
  CHECK(pm1to0 == &m1to0);
  CHECK(pbuf0to1 == &buf0to1);
  CHECK(pbuf1to0 == &buf1to0);
  CHECK(!IPC_Busy());
  CHECK(!m0to1.locked);
  CHECK_EQ(mock_timers_active(), 0);
}

TEST(IPC_72, "Echo Core0 -> Core1 -> Core0: text comes back incremented")
{
  do_init();
  CHECK(Core0_SendEcho(NULL, fin_cb));
  mock_run_tasks(50);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
  const char *orig = "The quick brown fox jumped over the crazy dog";
  bool ok1 = true, ok2 = true;
  for ( size_t i = 0; orig[i]; i++ ) {
    if ( buf1to0.buff[i] != (uint8_t)(orig[i] + 1) ) ok1 = false;   /* Core1 echo  */
    if ( buf0to1.buff[i] != (uint8_t)(orig[i] + 2) ) ok2 = false;   /* Core0 again */
  }
  CHECK(ok1);
  CHECK(ok2);
}

TEST(SIM_02, "QRY_VERSNINFO and QRY_GUIINFO end to end")
{
  do_init();
  CHECK(Core0_Qry_Versioninfo(NULL, fin_cb));
  mock_run_tasks(50);
  CHECK(LVGL_VersinfoStr0 == LVGL_VersinfoStr1);
  CHECK(Core0_Qry_GUIinfo(NULL, fin_cb));
  mock_run_tasks(50);
  CHECK(REF_item_list == GUI_item_list);
  CHECK(REF_Dp_list == &GUI_Dp_list);
  CHECK_EQ(fin_calls, 2); CHECK(fin_last);
}

TEST(SIM_03, "GUI element packed into TxBuf reaches Core1 without copy")
{
  do_init();
  uint8_t *tx = IPC_Core0_TxBuf();
  CHECK(tx != NULL);
  *(uint16_t *)tx = 10; tx[2] = 0x5A;
  CHECK(Core0_Send_Gui_Elem(tx, fin_cb));
  mock_run_tasks(50);
  CHECK_EQ(APP.lvgl_obj_calls, 1);
  CHECK(APP.lvgl_obj_data == buf0to1.buff);
  CHECK_EQ(APP.lvgl_obj_len, 10);
  CHECK_EQ(APP.memcpy_calls, 0);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
}

TEST(SIM_04, "Datapoint and GUI reset end to end")
{
  do_init();
  static uint8_t dp[8] __attribute__((aligned(4))) = { 6, 0, 1, 2, 3, 4 };
  CHECK(Core0_Send_Datapoint(dp, fin_cb));
  mock_run_tasks(50);
  CHECK_EQ(APP.dp_update_calls, 1);
  CHECK_EQ(APP.dp_update_len, 6);
  CHECK(Core0_Send_GUIreset(NULL, fin_cb));
  mock_run_tasks(50);
  CHECK_EQ(APP.gui_reset_calls, 1);
  CHECK_EQ(fin_calls, 2); CHECK(fin_last);
}

TEST(SIM_05, "Core0 and simulated Core1 share one FSM: second sender rejected")
{
  do_init();
  CHECK(Core0_SendEcho(NULL, fin_cb));
  CHECK(!Core1_SendErrMsg("err", fin_cb));
  mock_run_tasks(50);
  CHECK_EQ(fin_calls, 1);
  NOTE("known limit of CORE1_SIM: one FSM for both directions");
}

TEST(SIM_06, "Core1 -> Core0 error message under SIM reaches output_putsl")
{
  do_init();
  CHECK(Core1_SendErrMsg("Err: dup", fin_cb));
  mock_run_tasks(50);
  CHECK_EQ(MOCK.push_calls, 0);         /* 015: no FIFO in SIM mode */
  CHECK_EQ(APP.putsl_calls, 1);
  CHECK_EQ(APP.putsl_len, 8);
  CHECK(strcmp(APP.putsl_text, "Err: dup") == 0);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
  CHECK_EQ(SEND_msg1to0, 2);
  CHECK_EQ(mock_timers_active(), 0);
  CHECK(!IPC_Busy());
}

TEST(SIM_07, "SignalCore1to0 / AckCore0to1 under SIM: no FIFO push")
{
  IPC_SignalCore1to0(IPC_MSG_1TO0_ERRMSGSTR, true, ack_cb);
  CHECK_EQ(MOCK.push_calls, 0);
  CHECK_EQ(RECV_msg1to0.raw, P(MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 1));
  CHECK_EQ(MOCK.task_notify_count[TASK_IPC0], 1);
  RECV_msg0to1.raw = 0xCAFEBABE;
  IPC_PacketT p; p.raw = P(0, IPC_MSG_1TO0_ERRMSGSTR, 1);
  IPC_AckCore0to1(p);
  CHECK_EQ(MOCK.push_calls, 0);
  CHECK_EQ(ack_calls, 1); CHECK(ack_last);
  CHECK_EQ(RECV_msg0to1.raw, 0xCAFEBABE);
  CHECK_EQ(SEND_msg1to0, 2);
}

TEST(SIM_08, "9 error messages in a row under SIM: all delivered, nothing blocks")
{
  do_init();
  for ( int i = 0; i < 9; i++ ) {
    CHECK(Core1_SendErrMsg("e", fin_cb));
    mock_run_tasks(50);
  }
  CHECK_EQ(APP.putsl_calls, 9);
  CHECK_EQ(fin_calls, 9);
  CHECK_EQ(MOCK.push_when_full, 0);
}

/*===========================================================================*/
TEST_MAIN_BEGIN("IPC host tests, CORE1_SIM (RP2040_M0_0 + CORE1_SIM)")
  fixedmem = mock_map_fixed(0x20041000, 0x100);
  if ( !fixedmem || fixedmem != (uint8_t *)ipc_fixedbuffptr ) {
    printf("cannot map memory at 0x20041000 (IPC_FIXEDBUFPOS), SIM tests skipped\n");
    return 1;
  }
  RUN(IPC_03); RUN(IPC_70); RUN(IPC_71);
  RUN(SIM_01); RUN(IPC_72); RUN(SIM_02); RUN(SIM_03); RUN(SIM_04); RUN(SIM_05); RUN(SIM_06); RUN(SIM_07); RUN(SIM_08);
TEST_MAIN_END()
