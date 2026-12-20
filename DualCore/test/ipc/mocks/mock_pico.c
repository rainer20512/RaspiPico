/**
  ******************************************************************************
  * @file    test/ipc/mocks/mock_pico.c
  * @brief   Host test: implementation of the Pico SDK mocks, TaskNotify and
  *          the task loop. See mock_pico.h
  ******************************************************************************
  */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#include "mock_pico.h"
#include "task/minitask.h"

#if defined(_WIN32)
  #include <windows.h>
#else
  #include <sys/mman.h>
#endif

mock_state_t MOCK;

void mock_reset(void)
{
  memset(&MOCK, 0, sizeof(MOCK));
  MOCK.next_alarm_id    = 1;
  MOCK.dma_next_channel = 3;
}

/*----- log -----------------------------------------------------------------*/
void mock_log(const char *format, ...)
{
  va_list ap;
  size_t room = MOCK_LOGSIZE - MOCK.loglen;
  if ( getenv("IPC_TEST_VERBOSE") ) {
    va_start(ap, format);
    printf("      | ");
    vprintf(format, ap);
    va_end(ap);
  }
  if ( room <= 1 ) return;
  va_start(ap, format);
  int n = vsnprintf(MOCK.log + MOCK.loglen, room, format, ap);
  va_end(ap);
  if ( n > 0 ) MOCK.loglen += ((size_t)n < room ? (size_t)n : room - 1);
}

bool mock_log_contains(const char *text) { return strstr(MOCK.log, text) != NULL; }
void mock_log_clear(void)                { MOCK.log[0] = 0; MOCK.loglen = 0; }

/*----- mutex ---------------------------------------------------------------*/
void mutex_init(mutex_t *mtx)
{
  if ( !mtx ) { MOCK.mutex_null_access++; return; }
  mtx->locked = false;
  mtx->owner  = 0;
  mtx->init_count++;
}

bool mutex_try_enter(mutex_t *mtx, uint32_t *owner_out)
{
  if ( !mtx ) { MOCK.mutex_null_access++; return false; }
  if ( mtx->locked ) {
    if ( owner_out ) *owner_out = mtx->owner;
    MOCK.mutex_enter_fail++;
    return false;
  }
  mtx->locked = true;
  mtx->owner  = MOCK.core;
  MOCK.mutex_enter_ok++;
  return true;
}

void mutex_exit(mutex_t *mtx)
{
  if ( !mtx ) { MOCK.mutex_null_access++; return; }
  MOCK.mutex_exit_calls++;
  if ( !mtx->locked ) MOCK.mutex_exit_unlocked++;
  mtx->locked = false;
}

/*----- timer ---------------------------------------------------------------*/
static int timer_slot(const repeating_timer_t *t)
{
  for ( int i = 0; i < MOCK_MAX_TIMERS; i++ ) if ( MOCK.timer[i] == t ) return i;
  return -1;
}

bool add_repeating_timer_ms(int32_t delay_ms, repeating_timer_callback_t callback, void *user_data, repeating_timer_t *out)
{
  MOCK.timer_add_calls++;
  MOCK.timer_last_ms = delay_ms;
  if ( timer_slot(out) >= 0 ) {
    /* real SDK: a second alarm is created, the first one can't be cancelled anymore */
    MOCK.timer_add_active++;
  } else {
    int i = timer_slot(NULL);
    if ( i < 0 ) { MOCK.timer_add_active++; return false; }
    MOCK.timer[i] = out;
  }
  out->delay_us  = (int64_t)delay_ms * 1000;
  out->callback  = callback;
  out->user_data = user_data;
  out->alarm_id  = MOCK.next_alarm_id++;
  return true;
}

bool cancel_repeating_timer(repeating_timer_t *timer)
{
  MOCK.timer_cancel_calls++;
  int i = timer_slot(timer);
  if ( i < 0 ) { MOCK.timer_cancel_inactive++; return false; }
  MOCK.timer[i] = NULL;
  timer->alarm_id = 0;
  return true;
}

bool mock_timer_active(const repeating_timer_t *t) { return timer_slot(t) >= 0; }

int mock_timers_active(void)
{
  int n = 0;
  for ( int i = 0; i < MOCK_MAX_TIMERS; i++ ) if ( MOCK.timer[i] ) n++;
  return n;
}

bool mock_timer_fire(repeating_timer_t *t)
{
  int i = timer_slot(t);
  if ( i < 0 ) return false;
  /* like the SDK: a callback returning false ends the timer. The slot is   */
  /* freed before the call, so the callback may add the same timer again.   */
  MOCK.timer[i] = NULL;
  if ( t->callback(t) ) {
    if ( timer_slot(t) < 0 ) { int j = timer_slot(NULL); if ( j >= 0 ) MOCK.timer[j] = t; }
  }
  return true;
}

/*----- FIFO ----------------------------------------------------------------*/
bool multicore_fifo_rvalid(void) { return MOCK.rx.n > 0; }

uint32_t multicore_fifo_pop_blocking(void)
{
  if ( MOCK.rx.n == 0 ) { MOCK.pop_when_empty++; return 0; }
  uint32_t w = MOCK.rx.w[0];
  memmove(&MOCK.rx.w[0], &MOCK.rx.w[1], sizeof(uint32_t) * (MOCK_FIFO_DEPTH - 1));
  MOCK.rx.n--;
  if ( MOCK.on_pop ) MOCK.on_pop(w);
  return w;
}

void multicore_fifo_push_blocking(uint32_t data)
{
  MOCK.push_calls++;
  MOCK.push_seq = ++MOCK.seq;
  if ( MOCK.tx.n >= MOCK_FIFO_DEPTH ) {
    MOCK.push_when_full++;   /* word is dropped here, real HW blocks */
  } else {
    MOCK.tx.w[MOCK.tx.n++] = data;
  }
  if ( MOCK.on_push ) MOCK.on_push(data);
}

void multicore_fifo_clear_irq(void) { MOCK.clear_irq_calls++; }

void mock_fifo_inject(uint32_t w)
{
  if ( MOCK.rx.n < MOCK_FIFO_DEPTH ) MOCK.rx.w[MOCK.rx.n++] = w;
  else MOCK.push_when_full++;
}

bool mock_fifo_take(uint32_t *w)
{
  if ( MOCK.tx.n == 0 ) return false;
  *w = MOCK.tx.w[0];
  memmove(&MOCK.tx.w[0], &MOCK.tx.w[1], sizeof(uint32_t) * (MOCK_FIFO_DEPTH - 1));
  MOCK.tx.n--;
  return true;
}

void multicore_reset_core1(void) { MOCK.reset_core1_calls++; }

void multicore_launch_core1_raw(void (*entry)(void), uint32_t *sp, uint32_t vector_table)
{
  MOCK.launch_calls++;
  MOCK.launch_seq   = ++MOCK.seq;
  MOCK.launch_entry = entry;
  MOCK.launch_sp    = sp;
  MOCK.launch_vt    = vector_table;
}

/*----- IRQ / sync / dma ----------------------------------------------------*/
void irq_set_exclusive_handler(unsigned int num, irq_handler_t handler)
{
  if ( num < MOCK_NUM_IRQS ) MOCK.handler[num] = handler;
}

void irq_set_enabled(unsigned int num, bool enabled)
{
  if ( num < MOCK_NUM_IRQS ) MOCK.irq_enabled[num] = enabled;
}

uint32_t save_and_disable_interrupts(void)
{
  MOCK.save_irq_calls++;
  return (uint32_t)(MOCK.irq_disable_depth++);
}

void restore_interrupts(uint32_t status)
{
  MOCK.restore_irq_calls++;
  if ( MOCK.on_restore ) MOCK.on_restore();
  MOCK.irq_disable_depth = (int)status;
}

int dma_claim_unused_channel(bool required)
{
  (void)required;
  MOCK.dma_claim_calls++;
  MOCK.dma_claim_seq = ++MOCK.seq;
  return MOCK.dma_next_channel++;
}

/*----- minitask ------------------------------------------------------------*/
void TaskNotify(uint32_t num)
{
  if ( num >= MOCK_NUM_TASKS ) return;
  MOCK.task_pending |= (1u << num);
  MOCK.task_notify_count[num]++;
}

void mock_task_set(uint32_t num, mock_task_fn fn)
{
  if ( num < MOCK_NUM_TASKS ) MOCK.task_fn[num] = fn;
}

/* like TaskRunAll: lowest bit number = highest priority */
int mock_run_tasks(int maxsteps)
{
  int steps = 0;
  while ( MOCK.task_pending && steps < maxsteps ) {
    uint32_t num = 0;
    while ( !(MOCK.task_pending & (1u << num)) ) num++;
    MOCK.task_pending &= ~(1u << num);
    if ( MOCK.before_task ) MOCK.before_task(num);
    if ( MOCK.task_fn[num] ) {
      MOCK.task_run_count[num]++;
      MOCK.task_fn[num](num);
    }
    steps++;
  }
  return steps;
}

/*----- memory at fixed address (IPC_FIXEDBUFPOS on Core1) -------------------*/
void *mock_map_fixed(uintptr_t addr, size_t len)
{
#if defined(_WIN32)
  /* VirtualAlloc needs 64k granularity for the start address */
  uintptr_t base = addr & ~(uintptr_t)0xFFFF;
  void *p = VirtualAlloc((void *)base, (addr - base) + len, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if ( p != (void *)base ) return NULL;
  return (void *)addr;
#else
  uintptr_t base = addr & ~(uintptr_t)0xFFF;
  size_t    size = ((addr - base) + len + 0xFFF) & ~(size_t)0xFFF;
  void *p = mmap((void *)base, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if ( p == MAP_FAILED ) return NULL;
  if ( p != (void *)base ) { munmap(p, size); return NULL; }
  return (void *)addr;
#endif
}
