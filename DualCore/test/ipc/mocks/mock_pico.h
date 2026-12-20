/**
  ******************************************************************************
  * @file    test/ipc/mocks/mock_pico.h
  * @brief   Host test: minimal Pico SDK API used by the IPC, plus the state
  *          of the mocks, that tests may inspect and manipulate
  *
  * The FIFO is seen from the core under test: "rx" holds the words the other
  * core has sent, "tx" the words the core under test has pushed. Both have
  * the 8 entries of the RP2040 hardware.
  * Timers never run by themselves, a test fires them with mock_timer_fire().
  * Tasks notified by TaskNotify() are executed by mock_run_tasks().
  ******************************************************************************
  */
#ifndef MOCK_PICO_H
#define MOCK_PICO_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/*----- pico_sync: mutex ----------------------------------------------------*/
typedef struct {
  bool     locked;
  uint32_t owner;        /* core that holds the mutex */
  int      init_count;   /* number of mutex_init calls */
} mutex_t;

void mutex_init       (mutex_t *mtx);
bool mutex_try_enter  (mutex_t *mtx, uint32_t *owner_out);
void mutex_exit       (mutex_t *mtx);

/*----- pico_time: repeating timer ------------------------------------------*/
typedef struct repeating_timer repeating_timer_t;
typedef bool (*repeating_timer_callback_t)(repeating_timer_t *rt);
struct repeating_timer {
  int64_t                    delay_us;
  int32_t                    alarm_id;
  repeating_timer_callback_t callback;
  void                      *user_data;
};

bool add_repeating_timer_ms (int32_t delay_ms, repeating_timer_callback_t callback, void *user_data, repeating_timer_t *out);
bool cancel_repeating_timer (repeating_timer_t *timer);

/*----- pico_multicore ------------------------------------------------------*/
bool     multicore_fifo_rvalid        (void);
uint32_t multicore_fifo_pop_blocking  (void);
void     multicore_fifo_push_blocking (uint32_t data);
void     multicore_fifo_clear_irq     (void);
void     multicore_reset_core1        (void);
void     multicore_launch_core1_raw   (void (*entry)(void), uint32_t *sp, uint32_t vector_table);

/*----- hardware_irq / hardware_sync / hardware_dma -------------------------*/
#define SIO_IRQ_PROC0           15
#define SIO_IRQ_PROC1           16
#define SIO_FIFO_IRQ_NUM(core)  (SIO_IRQ_PROC0 + (core))
#define MOCK_NUM_IRQS           32

typedef void (*irq_handler_t)(void);
void     irq_set_exclusive_handler  (unsigned int num, irq_handler_t handler);
void     irq_set_enabled            (unsigned int num, bool enabled);
uint32_t save_and_disable_interrupts(void);
void     restore_interrupts         (uint32_t status);
int      dma_claim_unused_channel   (bool required);

/*===========================================================================
 = Mock state and helpers for the tests
 ===========================================================================*/
#define MOCK_FIFO_DEPTH  8
#define MOCK_MAX_TIMERS  4
#define MOCK_NUM_TASKS   32
#define MOCK_LOGSIZE     8192

typedef struct {
  uint32_t w[MOCK_FIFO_DEPTH];
  int      n;
} mock_fifo_t;

typedef void (*mock_task_fn)(uint32_t);

typedef struct {
  uint32_t      core;                 /* core the code under test runs on */
  int           seq;                  /* global call sequence counter     */

  /* FIFO */
  mock_fifo_t   rx, tx;
  int           push_calls;
  int           push_when_full;       /* real HW would block here         */
  int           pop_when_empty;       /* real HW would block here         */
  int           clear_irq_calls;
  int           push_seq;             /* seq of last push                 */
  void        (*on_push)(uint32_t w); /* hook, called after every push    */
  void        (*on_pop)(uint32_t w);  /* hook, called after every pop     */

  /* IRQ */
  irq_handler_t handler[MOCK_NUM_IRQS];
  bool          irq_enabled[MOCK_NUM_IRQS];
  int           irq_disable_depth;
  int           save_irq_calls, restore_irq_calls;
  void        (*on_restore)(void);    /* hook, called in restore_interrupts */

  /* mutex */
  int           mutex_enter_ok, mutex_enter_fail, mutex_exit_calls;
  int           mutex_exit_unlocked;  /* mutex_exit on a free mutex       */
  int           mutex_null_access;    /* real HW would fault here         */

  /* timer */
  repeating_timer_t *timer[MOCK_MAX_TIMERS];
  int           timer_add_calls, timer_cancel_calls;
  int           timer_add_active;     /* add on a timer that is still running */
  int           timer_cancel_inactive;/* cancel on a timer that is not running */
  int           timer_last_ms;
  int32_t       next_alarm_id;

  /* multicore launch */
  int           reset_core1_calls, launch_calls, launch_seq;
  void        (*launch_entry)(void);
  uint32_t     *launch_sp;
  uint32_t      launch_vt;

  /* dma */
  int           dma_next_channel, dma_claim_calls, dma_claim_seq;

  /* tasks (TaskNotify) */
  uint32_t      task_pending;
  int           task_notify_count[MOCK_NUM_TASKS];
  mock_task_fn  task_fn[MOCK_NUM_TASKS];
  int           task_run_count[MOCK_NUM_TASKS];
  void        (*before_task)(uint32_t num);   /* hook before a task runs */

  /* log */
  char          log[MOCK_LOGSIZE];
  size_t        loglen;
} mock_state_t;

extern mock_state_t MOCK;

void  mock_reset        (void);
void  mock_log          (const char *format, ...);
bool  mock_log_contains (const char *text);
void  mock_log_clear    (void);

void  mock_fifo_inject  (uint32_t w);   /* other core sends a word to us    */
bool  mock_fifo_take    (uint32_t *w);  /* fetch a word the code has pushed */

bool  mock_timer_active (const repeating_timer_t *t);
int   mock_timers_active(void);
bool  mock_timer_fire   (repeating_timer_t *t);   /* false, if not running */

void  mock_task_set     (uint32_t num, mock_task_fn fn);
int   mock_run_tasks    (int maxsteps);  /* returns number of executed tasks */

void *mock_map_fixed    (uintptr_t addr, size_t len);

#endif /* MOCK_PICO_H */
