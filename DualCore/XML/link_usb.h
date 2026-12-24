/**
  ******************************************************************************
  * @file    link_usb.h
  * @brief   COP***** 037 *****
  *          USB serial link to the Raspi, alternative to I2C
  ******************************************************************************
  */
#ifndef _LINK_USB_H_
#define _LINK_USB_H_
#include "config/config.h"

#if USE_USB_LINK > 0
  /* connect to / disconnect from the USB host. Task context only. clk_usb must
   * not be touched while USB is connected, so stop USB before Core1 is started */
  void link_usb_start(void);
  void link_usb_stop (void);
  /* called by task_handle_xml, when input was consumed: a frame that could not
   * be accepted is tried again */
  void link_usb_kick (void);
#else
  #define link_usb_start()
  #define link_usb_stop()
  #define link_usb_kick()
#endif

#endif /* _LINK_USB_H_ */
