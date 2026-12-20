/**
  ******************************************************************************
  * @file    test/ipc/test_core0.c
  * @brief   Host tests for the IPC, Core0 view (RP2040_M0_0)
  *
  * The IPC sources are included directly ("unity build"), so the tests can
  * also check static data like SEND_msg0to1, ipcfsm or wait_timer.
  * The test itself plays Core1: it takes the words Core0 pushed to the FIFO,
  * injects answers into the RX FIFO and calls core0_sio_irq_handler().
  * Test IDs refer to analyse/IPC-Testfaelle.md
  ******************************************************************************
  */

/* Core1 vector table for IPC-10, see #ifndef CORE1_VECTORTABLE in ipc.c */
#include <stdint.h>
static uint32_t test_c1vectors[2] = { 0x20040000, 0x10100101 };
#define CORE1_VECTORTABLE ((uintptr_t)test_c1vectors)

#include "../../common/src/system/ipc.c"
#include "../../common/src/system/ipc_fsm.c"
#include "../../common/src/system/ipc_msg.c"

#include "mock_pico.h"
#include "mock_app.h"
#include "test.h"

/*----- helpers -------------------------------------------------------------*/
static int  ack_calls;  static bool ack_last;
static int  fin_calls;  static bool fin_last;
static void ack_cb(bool b) { ack_calls++; ack_last = b; }
static void fin_cb(bool b) { fin_calls++; fin_last = b; }

static void test_setup(void)
{
  mock_reset();
  mock_app_reset();
  MOCK.core = 0;
  memset(&ipcfsm, 0, sizeof(ipcfsm));
  memset(&wait_timer, 0, sizeof(wait_timer));
  memset(&RECV_msg1to0, 0, sizeof(RECV_msg1to0));
  memset(&buf0to1, 0, sizeof(buf0to1));
  memset(&buf1to0, 0, sizeof(buf1to0));
  memset(ipc_fixedbuff, 0, sizeof(ipc_fixedbuff));
  onAck = NULL;
  actual_fsm = NULL;
  LVGL_VersinfoStr0 = NULL;
  REF_item_list = NULL;
  REF_Dp_list = NULL;
  ack_calls = fin_calls = 0;
  ack_last = fin_last = false;
  memset(&m0to1, 0, sizeof(m0to1));
  memset(&m1to0, 0, sizeof(m1to0));
  IPC_Init_Core0();
  mock_task_set(TASK_FSM,  task_handle_fsm);
  mock_task_set(TASK_IPC0, task_handle_ipc0);
}

static uint32_t P(uint8_t flags, uint8_t id, uint16_t sid)
{
  IPC_PacketT p;
  p.cooked.flags = flags; p.cooked.MsgID = id; p.cooked.SendID = sid;
  return p.raw;
}

static IPC_PacketT W(uint32_t raw) { IPC_PacketT p; p.raw = raw; return p; }

static void irq0(void) { core0_sio_irq_handler(); }

/* Core1 answers the last pushed word with an ACK */
static IPC_PacketT core1_acks(bool withPayload)
{
  uint32_t w = 0;
  CHECK(mock_fifo_take(&w));
  IPC_PacketT p = W(w);
  p.cooked.flags = MSG_FLAG_ACK | (withPayload ? MSG_FLAG_PLD : 0);
  mock_fifo_inject(p.raw);
  irq0();
  mock_run_tasks(20);
  return W(w);
}

/*===========================================================================
 = 2.1 Init
 ===========================================================================*/
TEST(IPC_01, "IPC_Init_Core0: mutexes, IRQ handler, first SendID 1")
{
  CHECK_EQ(m0to1.init_count, 1);
  CHECK_EQ(m1to0.init_count, 1);
  CHECK(MOCK.handler[SIO_FIFO_IRQ_NUM(0)] == core0_sio_irq_handler);
  CHECK(MOCK.irq_enabled[SIO_FIFO_IRQ_NUM(0)]);
  IPC_SignalCore0to1(IPC_MSG_0TO1_ECHO, false, NULL);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(W(w).cooked.SendID, 1);
}

TEST(IPC_04, "IPC_Init_Core0 twice: SendID restarts at 1")
{
  SEND_msg0to1 = 17;
  IPC_Init_Core0();
  CHECK_EQ(SEND_msg0to1, 1);
  CHECK_EQ(m0to1.init_count, 2);
}

/*===========================================================================
 = 2.2 Start Core1
 ===========================================================================*/
TEST(IPC_10, "IPC_Start_Core1(1): launch params by value, boot info before launch")
{
  IPC_Start_Core1(1);
  CHECK_EQ(MOCK.reset_core1_calls, 1);
  CHECK_EQ(MOCK.launch_calls, 1);
  CHECK_EQ((uintptr_t)MOCK.launch_entry, 0x10100101);
  CHECK_EQ((uintptr_t)MOCK.launch_sp, 0x20040000);
  CHECK_EQ(MOCK.launch_vt, (uint32_t)(uintptr_t)test_c1vectors);
  CHECK_EQ(MOCK.dma_claim_calls, 2);
  CHECK(MOCK.dma_claim_seq < MOCK.launch_seq);
  IPC_BootInfoT *bi = (IPC_BootInfoT *)ipc_fixedbuff;
  CHECK_EQ(bi->c1_uart_dma_chan, 3);
  CHECK_EQ(bi->c1_spi_dma_chan, 4);
}

TEST(IPC_11, "IPC_Start_Core1(0): reset only")
{
  IPC_Start_Core1(0);
  CHECK_EQ(MOCK.reset_core1_calls, 1);
  CHECK_EQ(MOCK.launch_calls, 0);
  CHECK_EQ(MOCK.dma_claim_calls, 0);
}

/*===========================================================================
 = 2.3 Mutex
 ===========================================================================*/
TEST(IPC_20, "Claim free mutex: true, mutex locked")
{
  CHECK(IPC_Core0_ClaimMutexNoWait(true));
  CHECK(m0to1.locked);
}

TEST(IPC_21, "Claim locked mutex: false + debug text")
{
  m0to1.locked = true;
  CHECK(!IPC_Core0_ClaimMutexNoWait(true));
  CHECK(mock_log_contains("Core0 IPC-Mutex could not be claimed"));
}

TEST(IPC_22, "Release mutex: mutex_exit, true")
{
  IPC_Core0_ClaimMutexNoWait(true);
  CHECK(IPC_Core0_ClaimMutexNoWait(false));
  CHECK_EQ(MOCK.mutex_exit_calls, 1);
  CHECK(!m0to1.locked);
}

/*===========================================================================
 = 2.4 Receive: ACK and request separated
 ===========================================================================*/
TEST(IPC_30, "Request: stored, TASK_IPC0 notified, no onAck")
{
  onAck = ack_cb;
  mock_fifo_inject(P(MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 5));
  irq0();
  CHECK_EQ(RECV_msg1to0.raw, P(MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 5));
  CHECK_EQ(MOCK.task_notify_count[TASK_IPC0], 1);
  CHECK_EQ(ack_calls, 0);
}

TEST(IPC_31, "ACK matching ID, no PLD: onAck(true), ID+1, no handler")
{
  onAck = ack_cb;
  RECV_msg1to0.raw = 0x12345678;
  mock_fifo_inject(P(MSG_FLAG_ACK, IPC_MSG_1TO0_ERRMSGSTR, 1));
  irq0();
  CHECK_EQ(ack_calls, 1); CHECK(ack_last);
  CHECK_EQ(SEND_msg0to1, 2);
  CHECK_EQ(APP.putsl_calls, 0);
  CHECK_EQ(RECV_msg1to0.raw, 0x12345678);
}

TEST(IPC_32, "ACK matching ID with PLD: Core0_Handle_Msg called once")
{
  onAck = ack_cb;
  buf1to0.uSize = 3; memcpy(buf1to0.buff, "abc", 3);
  mock_fifo_inject(P(MSG_FLAG_ACK | MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 1));
  irq0();
  CHECK_EQ(APP.putsl_calls, 1);
  CHECK_EQ(ack_calls, 1); CHECK(ack_last);
}

TEST(IPC_33, "ACK wrong ID: onAck(false), ID unchanged, debug text")
{
  onAck = ack_cb;
  mock_fifo_inject(P(MSG_FLAG_ACK, 2, 7));
  irq0();
  CHECK_EQ(ack_calls, 1); CHECK(!ack_last);
  CHECK_EQ(SEND_msg0to1, 1);
  CHECK(mock_log_contains("wrong Ack"));
}

TEST(IPC_34, "Request then ACK in one IRQ: request kept")
{
  onAck = ack_cb;
  mock_fifo_inject(P(0, IPC_MSG_1TO0_ECHO, 9));
  mock_fifo_inject(P(MSG_FLAG_ACK, 2, 1));
  irq0();
  CHECK_EQ(RECV_msg1to0.raw, P(0, IPC_MSG_1TO0_ECHO, 9));
  CHECK_EQ(ack_calls, 1); CHECK(ack_last);
  CHECK_EQ(MOCK.task_notify_count[TASK_IPC0], 1);
}

TEST(IPC_35, "ACK then request in one IRQ: same result")
{
  onAck = ack_cb;
  mock_fifo_inject(P(MSG_FLAG_ACK, 2, 1));
  mock_fifo_inject(P(0, IPC_MSG_1TO0_ECHO, 9));
  irq0();
  CHECK_EQ(RECV_msg1to0.raw, P(0, IPC_MSG_1TO0_ECHO, 9));
  CHECK_EQ(ack_calls, 1); CHECK(ack_last);
  CHECK_EQ(MOCK.task_notify_count[TASK_IPC0], 1);
}

TEST(IPC_36, "Request, task not run, ACK in second IRQ: request kept")
{
  onAck = ack_cb;
  mock_fifo_inject(P(0, IPC_MSG_1TO0_ECHO, 9));
  irq0();
  mock_fifo_inject(P(MSG_FLAG_ACK, 2, 1));
  irq0();
  CHECK_EQ(RECV_msg1to0.raw, P(0, IPC_MSG_1TO0_ECHO, 9));
}

TEST(IPC_37, "ACK with onAck == NULL: no crash, ID incremented")
{
  onAck = NULL;
  mock_fifo_inject(P(MSG_FLAG_ACK, 2, 1));
  irq0();
  CHECK_EQ(SEND_msg0to1, 2);
}

/*===========================================================================
 = 2.5 FIFO loop in IRQ
 ===========================================================================*/
TEST(IPC_40, "Spurious IRQ, empty FIFO: nothing happens, clear_irq once")
{
  irq0();
  CHECK_EQ(MOCK.clear_irq_calls, 1);
  CHECK_EQ(MOCK.pop_when_empty, 0);
  CHECK_EQ(MOCK.task_pending, 0);
}

TEST(IPC_41, "8 mixed words: all handled, FIFO empty, clear_irq once")
{
  onAck = ack_cb;
  mock_fifo_inject(P(MSG_FLAG_ACK, 2, 1));     /* valid      */
  mock_fifo_inject(P(0, 3, 4));                /* request    */
  for ( int i = 0; i < 6; i++ ) mock_fifo_inject(P(MSG_FLAG_ACK, 2, 100 + i)); /* late ACKs */
  CHECK_EQ(MOCK.rx.n, 8);
  irq0();
  CHECK_EQ(MOCK.rx.n, 0);
  CHECK_EQ(ack_calls, 7);
  CHECK_EQ(SEND_msg0to1, 2);
  CHECK_EQ(MOCK.task_notify_count[TASK_IPC0], 1);
  CHECK_EQ(MOCK.clear_irq_calls, 1);
}

TEST(IPC_42, "Two requests in one IRQ: second overwrites first (protocol must prevent)")
{
  mock_fifo_inject(P(0, 3, 4));
  mock_fifo_inject(P(0, 9, 5));
  irq0();
  CHECK_EQ(RECV_msg1to0.raw, P(0, 9, 5));
  NOTE("known limit: only one request per direction may be in flight (006)");
}

static int ipc43_once;
static void ipc43_pop(uint32_t w) { (void)w; if ( !ipc43_once++ ) mock_fifo_inject(P(MSG_FLAG_ACK, 2, 1)); }
TEST(IPC_43, "Word arriving during the loop is handled in the same IRQ")
{
  onAck = ack_cb;
  ipc43_once = 0;
  MOCK.on_pop = ipc43_pop;
  mock_fifo_inject(P(0, 3, 4));
  irq0();
  CHECK_EQ(ack_calls, 1);
  CHECK_EQ(MOCK.rx.n, 0);
  CHECK_EQ(MOCK.clear_irq_calls, 1);
}

/*===========================================================================
 = 2.6 Send and ACK
 ===========================================================================*/
static bool ipc50_ack_was_set;
static void ipc50_push(uint32_t w) { (void)w; ipc50_ack_was_set = (onAck == ack_cb); }
TEST(IPC_50, "Signal(7, PLD, cb): packet content, onAck set before push")
{
  MOCK.on_push = ipc50_push;
  IPC_SignalCore0to1(7, true, ack_cb);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(W(w).cooked.MsgID, 7);
  CHECK_EQ(W(w).cooked.flags, MSG_FLAG_PLD);
  CHECK_EQ(W(w).cooked.SendID, 1);
  CHECK(ipc50_ack_was_set);
}

TEST(IPC_51, "Signal without payload: no flags")
{
  IPC_SignalCore0to1(7, false, ack_cb);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(W(w).cooked.flags, 0);
}

TEST(IPC_52, "AckCore0to1: ACK flag added, rest unchanged")
{
  IPC_AckCore0to1(W(P(MSG_FLAG_PLD, 9, 0x1234)));
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_ACK | MSG_FLAG_PLD, 9, 0x1234));
}

TEST(IPC_54, "TX FIFO full: push would block (documented)")
{
  for ( int i = 0; i < 8; i++ ) multicore_fifo_push_blocking(i);
  IPC_SignalCore0to1(7, false, ack_cb);
  CHECK_EQ(MOCK.push_when_full, 1);
  NOTE("push_blocking blocks when Core1 does not read: never call Signal/Ack from IRQ context");
}

/*===========================================================================
 = 2.7 Send ID
 ===========================================================================*/
TEST(IPC_60, "Signal, Abandon, Signal: second message has ID+1")
{
  uint32_t w1, w2;
  IPC_SignalCore0to1(7, false, ack_cb); mock_fifo_take(&w1);
  IPC_Core0_AbandonSendID();
  IPC_SignalCore0to1(7, false, ack_cb); mock_fifo_take(&w2);
  CHECK_EQ(W(w2).cooked.SendID, W(w1).cooked.SendID + 1);
}

TEST(IPC_61, "Late ACK after Abandon: onAck(false), ID stays n+1")
{
  IPC_SignalCore0to1(7, false, ack_cb);
  IPC_Core0_AbandonSendID();
  mock_fifo_inject(P(MSG_FLAG_ACK, 7, 1));
  irq0();
  CHECK_EQ(ack_calls, 1); CHECK(!ack_last);
  CHECK_EQ(SEND_msg0to1, 2);
}

TEST(IPC_62, "Abandon, next msg, ACK(n) then ACK(n+1): false, then true")
{
  IPC_SignalCore0to1(7, false, ack_cb);
  IPC_Core0_AbandonSendID();
  IPC_SignalCore0to1(7, false, ack_cb);
  mock_fifo_inject(P(MSG_FLAG_ACK, 7, 1));
  irq0();
  CHECK_EQ(ack_calls, 1); CHECK(!ack_last);
  mock_fifo_inject(P(MSG_FLAG_ACK, 7, 2));
  irq0();
  CHECK_EQ(ack_calls, 2); CHECK(ack_last);
  CHECK_EQ(SEND_msg0to1, 3);
}

TEST(IPC_63, "SendID wraps 0xFFFF -> 0x0000, ACK compare still works")
{
  SEND_msg0to1 = 0xFFFF;
  onAck = ack_cb;
  mock_fifo_inject(P(MSG_FLAG_ACK, 7, 0xFFFF));
  irq0();
  CHECK(ack_last);
  CHECK_EQ(SEND_msg0to1, 0);
  mock_fifo_inject(P(MSG_FLAG_ACK, 7, 0));
  irq0();
  CHECK(ack_last);
  CHECK_EQ(SEND_msg0to1, 1);
  NOTE("SendID 0 is used after the wrap around, no special meaning of 0");
}

/*===========================================================================
 = 3.1 FSM basics
 ===========================================================================*/
static int fsm_sm_calls;
static void dummy_sm(IPC_FmsT *f) { (void)f; fsm_sm_calls++; }
static bool dummy_send(void *a, IPC_ResultCB cb) { (void)a; (void)cb; return true; }

TEST(FSM_01, "Zero initialised FSM is not busy")
{
  IPC_FmsT f; memset(&f, 0, sizeof(f));
  CHECK(!FSM_IsBusy(&f));
}

TEST(FSM_02, "After FSM_Init: busy, defaults")
{
  IPC_FmsT f; memset(&f, 0x55, sizeof(f));
  FSM_Init(&f, (void *)1, dummy_send, dummy_sm);
  CHECK(FSM_IsBusy(&f));
  CHECK_EQ(f.fsm_status, SM_STATE_INITIALIZED);
  CHECK_EQ(f.current_state, 0);
  CHECK_EQ(f.fsm_result, SM_FINALSTATE_FAIL);
  CHECK_EQ(f.wait_retries, 1);
  CHECK(f.cb == NULL);
}

TEST(FSM_03, "FSM_Start: running, TASK_FSM notified, state 0")
{
  IPC_FmsT f;
  FSM_Init(&f, NULL, dummy_send, dummy_sm);
  FSM_Start(&f);
  CHECK_EQ(f.fsm_status, SM_STATE_RUNNING);
  CHECK_EQ(MOCK.task_notify_count[TASK_FSM], 1);
  CHECK_EQ(f.current_state, 0);
}

TEST(FSM_04, "FSM_Start on terminated FSM: no start, debug text")
{
  IPC_FmsT f;
  FSM_Init(&f, NULL, dummy_send, dummy_sm);
  f.fsm_status = SM_STATE_TERMINATED;
  FSM_Start(&f);
  CHECK_EQ(f.fsm_status, SM_STATE_TERMINATED);
  CHECK_EQ(MOCK.task_notify_count[TASK_FSM], 0);
  CHECK(mock_log_contains("not in state initialized"));
}

TEST(FSM_05, "FSM_Terminate: not busy, callback with result")
{
  IPC_FmsT f;
  FSM_Init(&f, NULL, dummy_send, dummy_sm);
  FSM_SetCB(&f, fin_cb);
  FSM_SetResult(&f, SM_FINALSTATE_OK);
  FSM_Terminate(&f);
  CHECK(!FSM_IsBusy(&f));
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
  FSM_Init(&f, NULL, dummy_send, dummy_sm);
  FSM_SetCB(&f, fin_cb);
  FSM_Terminate(&f);
  CHECK_EQ(fin_calls, 2); CHECK(!fin_last);
}

TEST(FSM_06, "FSM_Terminate without callback: no crash")
{
  IPC_FmsT f;
  FSM_Init(&f, NULL, dummy_send, dummy_sm);
  FSM_Terminate(&f);
  CHECK(!FSM_IsBusy(&f));
}

TEST(FSM_07, "FSM_SetWaitRetries(0) is raised to 1")
{
  IPC_FmsT f;
  FSM_Init(&f, NULL, dummy_send, dummy_sm);
  FSM_SetWaitRetries(&f, 0);
  CHECK_EQ(f.wait_retries, 1);
  FSM_SetWaitRetries(&f, 7);
  CHECK_EQ(f.wait_retries, 7);
}

TEST(FSM_08, "task_handle_fsm on terminated FSM: state machine not called")
{
  IPC_FmsT f;
  fsm_sm_calls = 0;
  FSM_Init(&f, NULL, dummy_send, dummy_sm);
  FSM_Start(&f);
  FSM_Terminate(&f);
  task_handle_fsm(0);
  CHECK_EQ(fsm_sm_calls, 0);
  CHECK(mock_log_contains("not in state \"running\""));
}

/*===========================================================================
 = 3.2 Busy and start
 ===========================================================================*/
typedef bool (*sendfn_t)(void *, IPC_ResultCB);
static uint8_t msg01_elem[8] = { 4, 0, 1, 2 };     /* uSize 4 in first word */

TEST(MSG_01, "All 7 Core0 send functions accepted when IPC is free")
{
  sendfn_t fn[] = { Core0_Init_IPC_Comm, Core0_SendEcho, Core0_Qry_Versioninfo, Core0_Qry_GUIinfo,
                    Core0_Send_Gui_Elem, Core0_Send_Datapoint, Core0_Send_GUIreset };
  for ( unsigned i = 0; i < sizeof(fn) / sizeof(fn[0]); i++ ) {
    test_setup();
    CHECK(fn[i](msg01_elem, fin_cb));
    CHECK(IPC_Busy());
    mock_run_tasks(20);
    CHECK_EQ(MOCK.tx.n, 1);
    core1_acks(false);
    CHECK(!IPC_Busy());
    CHECK_EQ(fin_calls, 1); CHECK(fin_last);
  }
}

TEST(MSG_02, "All send functions rejected while busy, running FSM unchanged")
{
  sendfn_t fn[] = { Core0_Init_IPC_Comm, Core0_SendEcho, Core0_Qry_Versioninfo, Core0_Qry_GUIinfo,
                    Core0_Send_Gui_Elem, Core0_Send_Datapoint, Core0_Send_GUIreset };
  CHECK(Core0_SendEcho((void *)0x1234, fin_cb));
  mock_run_tasks(20);
  IPC_FmsT before = ipcfsm;
  int pushes = MOCK.push_calls;
  for ( unsigned i = 0; i < sizeof(fn) / sizeof(fn[0]); i++ ) CHECK(!fn[i](msg01_elem, ack_cb));
  CHECK(memcmp(&before, &ipcfsm, sizeof(ipcfsm)) == 0);
  CHECK_EQ(MOCK.push_calls, pushes);
  CHECK(mock_log_contains("IPC busy, message rejected"));
}

static int msg03_status_at_restore;
static void msg03_restore(void) { msg03_status_at_restore = ipcfsm.fsm_status; }
TEST(MSG_03, "Busy check and FSM claim under interrupt lock")
{
  MOCK.on_restore = msg03_restore;
  CHECK(Core0_SendEcho(NULL, NULL));
  CHECK_EQ(MOCK.save_irq_calls, 1);
  CHECK_EQ(MOCK.restore_irq_calls, 1);
  CHECK_EQ(MOCK.irq_disable_depth, 0);
  CHECK_EQ(msg03_status_at_restore, SM_STATE_INITIALIZED);
}

TEST(MSG_04, "Core0_Init_IPC_Comm uses IPC_INIT_WAITRETRIES")
{
  CHECK(Core0_Init_IPC_Comm(NULL, NULL));
  CHECK_EQ(ipcfsm.wait_retries, IPC_INIT_WAITRETRIES);
}

static int msg05_second;
static void msg05_fin(bool b) { fin_cb(b); if ( fin_calls == 1 ) msg05_second = Core0_Qry_GUIinfo(NULL, fin_cb); }
TEST(MSG_05, "Callback of FSM_Terminate may start the next message")
{
  msg05_second = 0;
  CHECK(Core0_SendEcho(NULL, msg05_fin));
  mock_run_tasks(20);
  core1_acks(false);
  CHECK(msg05_second);
  CHECK_EQ(MOCK.tx.n, 1);
  uint32_t w; mock_fifo_take(&w);
  CHECK_EQ(W(w).cooked.MsgID, IPC_MSG_0TO1_QRY_GUIINFO);
}

TEST(MSG_06, "IPC_Core0_TxBuf: buffer when free, NULL when busy, aligned")
{
  void *p = IPC_Core0_TxBuf();
  CHECK(p == buf0to1.buff);
  CHECK_EQ(((uintptr_t)p) & 3, 0);
  Core0_SendEcho(NULL, NULL);
  CHECK(IPC_Core0_TxBuf() == NULL);
}

/*===========================================================================
 = 3.3 State machine
 ===========================================================================*/
TEST(MSG_10, "Normal flow: mutex, timer, OK, callback(true)")
{
  CHECK(Core0_SendEcho(NULL, fin_cb));
  mock_run_tasks(20);
  CHECK(m0to1.locked);
  CHECK(mock_timer_active(&wait_timer));
  core1_acks(false);
  CHECK(!m0to1.locked);
  CHECK_EQ(mock_timers_active(), 0);
  CHECK_EQ(ipcfsm.fsm_result, SM_FINALSTATE_OK);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
}

static bool msg11_state_ok, msg11_timer_ok;
static void msg11_push(uint32_t w) { (void)w; msg11_state_ok = ipcfsm.current_state == IPC_STATE_WAITACK; msg11_timer_ok = mock_timer_active(&wait_timer); }
TEST(MSG_11, "SEND: WAITACK and ACK timer set before the push")
{
  MOCK.on_push = msg11_push;
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  CHECK(msg11_state_ok);
  CHECK(msg11_timer_ok);
}

static void msg12_push(uint32_t w)
{
  IPC_PacketT p = W(w);
  MOCK.on_push = NULL;
  mock_fifo_take(&w);
  p.cooked.flags = MSG_FLAG_ACK;
  mock_fifo_inject(p.raw);
  irq0();                      /* ACK IRQ while still inside sendfunc */
}
TEST(MSG_12, "ACK arrives inside the push: OK, no timeout")
{
  MOCK.on_push = msg12_push;
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
  CHECK_EQ(mock_timers_active(), 0);
  CHECK_EQ(MOCK.timer_cancel_inactive, 0);
}

TEST(MSG_13, "GOTACK cancels exactly the running ACK timer")
{
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  core1_acks(false);
  CHECK_EQ(MOCK.timer_cancel_calls, 1);
  CHECK_EQ(MOCK.timer_cancel_inactive, 0);
  CHECK_EQ(MOCK.timer_add_active, 0);
}

static bool failing_send(void *a, IPC_ResultCB cb) { (void)a; (void)cb; return false; }
TEST(MSG_14, "sendfunc fails: timer cancelled, FAIL, mutex released")
{
  CHECK(IPC_StartFsm(NULL, failing_send, fin_cb, 0));
  mock_run_tasks(20);
  CHECK_EQ(mock_timers_active(), 0);
  CHECK(!m0to1.locked);
  CHECK_EQ(fin_calls, 1); CHECK(!fin_last);
  CHECK(!IPC_Busy());
}

TEST(MSG_15, "Mutex busy at START, free after wait: message sent")
{
  m0to1.locked = true;
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  CHECK_EQ(MOCK.push_calls, 0);
  CHECK(mock_timer_active(&wait_timer));
  m0to1.locked = false;
  CHECK(mock_timer_fire(&wait_timer));
  mock_run_tasks(20);
  CHECK_EQ(MOCK.push_calls, 1);
  core1_acks(false);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
}

TEST(MSG_16, "Mutex busy at START and after wait: FAIL, mutex not released")
{
  m0to1.locked = true;
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  CHECK(mock_timer_fire(&wait_timer));
  mock_run_tasks(20);
  CHECK_EQ(MOCK.push_calls, 0);
  CHECK_EQ(MOCK.mutex_exit_calls, 0);
  CHECK(m0to1.locked);
  CHECK_EQ(fin_calls, 1); CHECK(!fin_last);
}

TEST(MSG_17, "No ACK, retries 1: two timeouts, Abandon, FAIL, mutex free")
{
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  CHECK(mock_timer_fire(&wait_timer));     /* 1st timeout: retry */
  mock_run_tasks(20);
  CHECK(IPC_Busy());
  CHECK(mock_timer_active(&wait_timer));
  CHECK(mock_timer_fire(&wait_timer));     /* 2nd timeout: fail  */
  mock_run_tasks(20);
  CHECK(!IPC_Busy());
  CHECK_EQ(SEND_msg0to1, 2);               /* abandoned */
  CHECK(!m0to1.locked);
  CHECK_EQ(fin_calls, 1); CHECK(!fin_last);
  CHECK(mock_log_contains("Timeout when waiting for ACK"));
}

TEST(MSG_18, "No ACK at first timeout, ACK afterwards: OK, no Abandon")
{
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  mock_timer_fire(&wait_timer);
  mock_run_tasks(20);
  core1_acks(false);
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
  CHECK_EQ(SEND_msg0to1, 2);
  CHECK_EQ(mock_timers_active(), 0);
}

TEST(MSG_19, "ACK with wrong ID: ignored, WAITACK, timer keeps running")
{
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  mock_fifo_inject(P(MSG_FLAG_ACK, IPC_MSG_0TO1_ECHO, 0x0BAD));
  irq0();
  mock_run_tasks(20);
  CHECK_EQ(ipcfsm.current_state, IPC_STATE_WAITACK);
  CHECK(mock_timer_active(&wait_timer));
  CHECK(IPC_Busy());
  CHECK(mock_log_contains("wrong ACK ignored"));
  core1_acks(false);                        /* the right one still works */
  CHECK_EQ(fin_calls, 1); CHECK(fin_last);
}

TEST(MSG_20, "Unknown state: debug text with number, FSM terminated")
{
  Core0_SendEcho(NULL, fin_cb);
  ipcfsm.current_state = 99;
  FSM_Ipc(&ipcfsm);
  CHECK(mock_log_contains("unknown state #99"));
  CHECK(!IPC_Busy());
}

TEST(MSG_21, "End of message on Core0 notifies TASK_XML")
{
  Core0_SendEcho(NULL, fin_cb);
  mock_run_tasks(20);
  CHECK_EQ(MOCK.task_notify_count[TASK_XML], 0);
  core1_acks(false);
  CHECK_EQ(MOCK.task_notify_count[TASK_XML], 1);
}

/*===========================================================================
 = 3.4 Message content
 ===========================================================================*/
TEST(MSG_30, "task_handle_ipc0: ACK with PLD if handler made payload, else without")
{
  buf1to0.uSize = 2; strcpy((char *)buf1to0.buff, "A");
  RECV_msg1to0.raw = P(MSG_FLAG_PLD, IPC_MSG_1TO0_ECHO, 3);     /* Echo -> payload */
  task_handle_ipc0(0);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_ACK | MSG_FLAG_PLD, IPC_MSG_1TO0_ECHO, 3));
  CHECK_EQ(buf0to1.buff[0], 'B');
  RECV_msg1to0.raw = P(MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 4); /* no payload */
  task_handle_ipc0(0);
  CHECK(mock_fifo_take(&w));
  CHECK_EQ(w, P(MSG_FLAG_ACK, IPC_MSG_1TO0_ERRMSGSTR, 4));
}

TEST(MSG_32, "ERRMSGSTR, 20 chars without NUL: output_putsl gets exactly 20")
{
  memset(buf1to0.buff, 'x', sizeof(buf1to0.buff));
  memcpy(buf1to0.buff, "Error 0123456789abc!", 20);
  buf1to0.uSize = 20;
  RECV_msg1to0.raw = P(MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 1);
  task_handle_ipc0(0);
  CHECK_EQ(APP.putsl_calls, 1);
  CHECK_EQ(APP.putsl_len, 20);
  CHECK(strcmp(APP.putsl_text, "Error 0123456789abc!") == 0);
}

TEST(MSG_33, "ERRMSGSTR with uSize 0 and 128")
{
  buf1to0.uSize = 0;
  RECV_msg1to0.raw = P(MSG_FLAG_PLD, IPC_MSG_1TO0_ERRMSGSTR, 1);
  task_handle_ipc0(0);
  CHECK_EQ(APP.putsl_len, 0);
  memset(buf1to0.buff, 'y', IPC_BUFSIZE);
  buf1to0.uSize = IPC_BUFSIZE;
  task_handle_ipc0(0);
  CHECK_EQ(APP.putsl_len, IPC_BUFSIZE);
  CHECK_EQ(strlen(APP.putsl_text), IPC_BUFSIZE);
}

TEST(MSG_35, "INIT: fixed buffer holds m1to0, buf0to1, buf1to0")
{
  Core0_Init_IPC_Comm(NULL, fin_cb);
  mock_run_tasks(20);
  IPC_EssentialT *e = (IPC_EssentialT *)ipc_fixedbuff;
  CHECK(e->m1to0 == &m1to0);
  CHECK(e->pbuf0to1 == &buf0to1);
  CHECK(e->pbuf1to0 == &buf1to0);
  CHECK(sizeof(IPC_EssentialT) <= IPC_FIXEDBUFSIZE);
  uint32_t w; CHECK(mock_fifo_take(&w));
  CHECK_EQ(W(w).cooked.MsgID, IPC_MSG_0TO1_INIT);
  CHECK_EQ(W(w).cooked.flags, MSG_FLAG_PLD);
}

TEST(MSG_36, "QRY_VERSNINFO / QRY_GUIINFO answers evaluated on Core0")
{
  static const char ver[] = "9.4.0";
  const char *pv = ver;
  Core0_Qry_Versioninfo(NULL, fin_cb);
  mock_run_tasks(20);
  memcpy(buf1to0.buff, &pv, sizeof(pv));
  buf1to0.uSize = sizeof(pv);
  core1_acks(true);
  CHECK(LVGL_VersinfoStr0 == ver);

  List_Elem_T    *il = (List_Elem_T *)0x20031000;
  DPList_Elem_T **dl = (DPList_Elem_T **)0x20032000;
  Core0_Qry_GUIinfo(NULL, fin_cb);
  mock_run_tasks(20);
  memcpy(buf1to0.buff, &il, sizeof(il));
  memcpy(buf1to0.buff + sizeof(il), &dl, sizeof(dl));
  core1_acks(true);
  CHECK(REF_item_list == il);
  CHECK(REF_Dp_list == dl);
  CHECK_EQ(fin_calls, 2);
}

TEST(MSG_37, "Gui_Elem/Datapoint: no copy from buf0to1 itself, copy otherwise")
{
  uint8_t *tx = IPC_Core0_TxBuf();
  *(uint16_t *)tx = 6; tx[2] = 0xAA;
  CHECK(Core0_Send_Gui_Elem(tx, fin_cb));
  mock_run_tasks(20);
  CHECK_EQ(APP.memcpy_calls, 0);
  CHECK_EQ(buf0to1.uSize, 6);
  core1_acks(false);

  static uint8_t other[8] __attribute__((aligned(4))) = { 5, 0, 0x11, 0x22, 0x33 };
  CHECK(Core0_Send_Datapoint(other, fin_cb));
  mock_run_tasks(20);
  CHECK_EQ(APP.memcpy_calls, 1);
  CHECK_EQ(buf0to1.uSize, 5);
  CHECK_EQ(buf0to1.buff[4], 0x33);
  uint32_t w; mock_fifo_take(&w);
  CHECK_EQ(W(w).cooked.MsgID, IPC_MSG_0TO1_DATAPOINT);
}

/*===========================================================================*/
TEST_MAIN_BEGIN("IPC host tests, Core0 (RP2040_M0_0)")
  RUN(IPC_01); RUN(IPC_04);
  RUN(IPC_10); RUN(IPC_11);
  RUN(IPC_20); RUN(IPC_21); RUN(IPC_22);
  RUN(IPC_30); RUN(IPC_31); RUN(IPC_32); RUN(IPC_33); RUN(IPC_34); RUN(IPC_35); RUN(IPC_36); RUN(IPC_37);
  RUN(IPC_40); RUN(IPC_41); RUN(IPC_42); RUN(IPC_43);
  RUN(IPC_50); RUN(IPC_51); RUN(IPC_52); RUN(IPC_54);
  RUN(IPC_60); RUN(IPC_61); RUN(IPC_62); RUN(IPC_63);
  RUN(FSM_01); RUN(FSM_02); RUN(FSM_03); RUN(FSM_04); RUN(FSM_05); RUN(FSM_06); RUN(FSM_07); RUN(FSM_08);
  RUN(MSG_01); RUN(MSG_02); RUN(MSG_03); RUN(MSG_04); RUN(MSG_05); RUN(MSG_06);
  RUN(MSG_10); RUN(MSG_11); RUN(MSG_12); RUN(MSG_13); RUN(MSG_14); RUN(MSG_15); RUN(MSG_16);
  RUN(MSG_17); RUN(MSG_18); RUN(MSG_19); RUN(MSG_20); RUN(MSG_21);
  RUN(MSG_30); RUN(MSG_32); RUN(MSG_33); RUN(MSG_35); RUN(MSG_36); RUN(MSG_37);
TEST_MAIN_END()
