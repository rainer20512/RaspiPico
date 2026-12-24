/**
  ******************************************************************************
  * @file    test/usb/usb_host.h
  * @brief   Host test: simulated USB controller, interrupts and USB host
  ******************************************************************************
  */
#ifndef USB_HOST_H
#define USB_HOST_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* device side */
extern bool     usb_connected;              /* pull-up of the device is on    */
extern int      usb_boot_calls;             /* rom_reset_usb_boot_extra       */
extern int      usb_watchdog_calls;
extern bool     usb_worker_masked;          /* worker interrupt is blocked    */

/* bus */
void usb_bus_reset  ( void );
void usb_suspend    ( void );
/* control transfer. retval number of data bytes or -1 for STALL */
int  usb_ctrl       ( uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data, uint16_t len );
/* bus reset, address, configuration */
bool usb_enumerate  ( void );
void usb_set_dtr    ( bool dtr );
void usb_set_baud   ( uint32_t baud );

/* bulk data: queue bytes to the device, they are sent as far as it accepts them */
void     usb_send   ( const void *data, size_t len );
size_t   usb_unsent ( void );
void     usb_drop   ( void );               /* cable removed: forget the queue */
extern bool    usb_reading;                 /* host reads the IN endpoint      */
extern uint8_t usb_rx[65536];               /* bytes read by the host          */
extern size_t  usb_rx_len;

/* run interrupts and bus transfers until nothing happens any more */
void usb_pump       ( void );
/* let time pass, alarms are executed */
void usb_wait_ms    ( uint32_t ms );

#endif
