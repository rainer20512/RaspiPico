/**
  ******************************************************************************
  * @file    tusb_config.h
  * @brief   COP***** 037 *****
  *          TinyUSB configuration of Core0: device only, one CDC interface.
  *          The reset interface for picotool is a driver of its own, see
  *          XML/link_usb.c
  ******************************************************************************
  */
#ifndef _TUSB_CONFIG_H_
#define _TUSB_CONFIG_H_

/* the host test uses OPT_MCU_NONE */
#ifndef CFG_TUSB_MCU
  #define CFG_TUSB_MCU            OPT_MCU_RP2040
#endif

#define CFG_TUSB_OS               OPT_OS_NONE
#define CFG_TUSB_DEBUG            0
#define CFG_TUSB_RHPORT0_MODE     (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)

#define CFG_TUD_ENDPOINT0_SIZE    64
#define CFG_TUD_CDC               1
#define CFG_TUD_CDC_RX_BUFSIZE    256
#define CFG_TUD_CDC_TX_BUFSIZE    256
#define CFG_TUD_CDC_EP_BUFSIZE    64

/* same bugfixes as pico_stdio_usb. UFRAME_FIX (errata RP2040-E15) is needed for
 * the USB host of the Raspberry Pi 4 */
#define TUD_OPT_RP2040_USB_DEVICE_ENUMERATION_FIX   1
#define TUD_OPT_RP2040_USB_DEVICE_UFRAME_FIX        1

/* TinyUSB puts its interrupt path into section .time_critical, this is .fast in
 * RAM. The files of TinyUSB are compiled with optimization ( Core0.hzp ),
 * without it the inline functions called there would be in flash */
#endif /* _TUSB_CONFIG_H_ */
