#include <stdio.h>

#include "pico.h"
#include "boards/pico.h"  
#include "pico/stdlib.h"

#include "system/status.h"
#include "system/profiling.h"
#include "system/ipc.h"
#include "system/ipc_msg.h"
#include "system/util.h"

#include "task/minitask.h"
#include "hardware/sync.h"

#include "dev/GC9A01.h"
#include "dev/uarts.h"

#include "../../GUI/gui_ops.h"
#include "xml_feeder.h"
#include "xml_parser_main.h"
//COP***** 037 *****
#include "link_usb.h"

// Pico W devices use a GPIO on the WIFI chip for the LED,
// so when building for Pico W, CYW43_WL_GPIO_LED_PIN will be defined
#ifdef CYW43_WL_GPIO_LED_PIN
#include "pico/cyw43_arch.h"
#endif

#ifndef PICO_DEFAULT_LED_PIN
  #error "No default LED pin!"
#endif


#ifndef LED_DELAY_MS
#define LED_DELAY_MS 250
#endif

#if DEBUG_MODE 
  uint32_t console_debuglevel;
  uint32_t fatfs_debuglevel;
#endif

void Init_DefineTasks(void);


/*
#include <stdlib.h>
int __putchar(int c, __printf_tag_ptr u) {
  (void)(u);
  return stdio_putchar(c);
}
*/

/* RHB***** 034 *****
 * Set I2C Addr to fallback initially, will be finally set by 
 * set_dynamic_i2c_address, if USE_UNIQUEID > 0
 */
uint8_t my_i2c_addr = FALLBACK_I2C_ADDR;

#if USE_UNIQUEID > 0
extern uint32_t  __fast_load_start__;
extern uint32_t  __fast_start__;
extern uint32_t  __fast_end__;


bool check_fastrun ( void ) {

uint32_t *src   = &__fast_load_start__;
uint32_t *dest  = &__fast_start__;

  while ( dest < &__fast_end__ ) {
    if ( *dest != *src ) {
      printf("diff at 0x%08x: src=%08x, dest=%08x\n", dest, *src, *dest);
      return false;
    } 
    dest++; src++;
  }
  puts("Fastrun segment ok");  
  return true;
}

#include "pico/unique_id.h"
void dump_unique_id(pico_unique_board_id_t *board_id) 
{
    printf("PICO Unique identifier:");
    for (int i = 0; i < PICO_UNIQUE_BOARD_ID_SIZE_BYTES; ++i) {
        printf(" %02x", board_id->id[i]);
    }
    printf("\n");
}

void print_unique_id(void)
{
    pico_unique_board_id_t board_id;

    pico_get_unique_board_id(&board_id);
    dump_unique_id(&board_id);
}

/******************************************************************************
 * RHB***** 034 *****
 * simply add up all bytes of unique ID do a modulo 0x70
 * avoid 0x00-0x07, 0x78-0x7f as addr 
 *****************************************************************************/
void set_dynamic_i2c_address(void)
{
    pico_unique_board_id_t board_id;

    pico_get_unique_board_id(&board_id);

    my_i2c_addr = 0;
    for (int i = 0; i < PICO_UNIQUE_BOARD_ID_SIZE_BYTES; ++i)
        my_i2c_addr += board_id.id[i];

    /* modulo 0x70, ie range is 00 .. 6f */
    my_i2c_addr %= 0x70;

    /* add 8, so range is 0x08..0x77 */
    my_i2c_addr += 8; 
}  
#endif



extern void LL_Blink(uint32_t nrofblinks, uint32_t delayms );
extern void HardFault_Handler(void);

#if ( USE_SPI1 > 0 || USE_SPI0 > 0 ) && USE_LVGL > 0
  void spi_init_all ( void )
  {
    #if USE_SPI0 > 0
      bool Init_Spi0 ( void );
      Init_Spi0();
    #endif  
    #if USE_SPI1 > 0
      bool Init_Spi1 ( void );
      Init_Spi1();
    #endif  
  }
#else
  #define spi_init_all() 
#endif

bool rx_chars_available(void);

#include "hardware/i2c.h"


  int main() 
{
    bool ret;

    IPC_Init_Core0();
    alarm_pool_init_default();

#if USE_UNIQUEID > 0
    check_fastrun ();
    set_dynamic_i2c_address();
#endif
 
    #if CORE0_UART == 0
      ret = uart0_init();
    #elif CORE0_UART == 1
      ret =uart1_init();      
    #else
      #error "No debug uart assigned"
    #endif
    if (!ret) LL_Blink(200,25);

    spi_init_all();

    GC9A01_hard_reset();

    ProfilerInitTo(JOB_TASK_INIT);

    Init_DefineTasks();
    TaskInitAll();

    /* Autostart Core1 */
    #if CORE1_AUTOSTART > 0 
      #if defined(CORE1_SIM)
         printf("Setup of Core1 SIM %s\n",Core0_Init_IPC_Comm(NULL,NULL) ? "ok" :"failed" );
      #else
         IPC_Start_Core1(1);
         /* Give Core1 some time to boot and init LVGL, at least 2s 
          * Be sure not to slow core1 boot down by additional debug blinks! */
         sleep_ms(3000);
         printf("Start & Setup of Core1 %s\n",Core0_Init_IPC_Comm(NULL,NULL) ? "ok" :"failed" );
      #endif
    #endif

#if USE_UNIQUEID > 0
    print_unique_id();
#endif
    printf("I2C Address is 0x%02x\n", my_i2c_addr);

    /* COP***** 037 *****
     * Start USB after Core1: Core1 switches clk_usb off for a short time, when it
     * initializes the clocks
     */
    link_usb_start();

    ProfilerSwitchTo(JOB_TASK_MAIN);  

#if USE_LVGL > 0
    // Trigger the refresh-loop of LVGL
    TaskNotify(TASK_LVGL1);
#endif

/* Initialize the GUI after LVGL is up and running  */
#if defined(RP2040_M0_1) || defined(CORE1_SIM)
    GUI_Init_Ops_Core1();
#endif
#if USE_GUI_INTERFACE
    // Initialize fonts on Core0
    TaskNotify(TASK_LVGL0);
#endif

    // pin_toggle_nowait( PICO_DEFAULT_LED_PIN, LED_DELAY_MS, 15 );
    while (true) {
        TaskRunAll();
        if (!TaskIsRunableTask() )  {
          ProfilerPush(JOB_SLEEP);
          __wfi();
          ProfilerPop();
        }
    }
}


