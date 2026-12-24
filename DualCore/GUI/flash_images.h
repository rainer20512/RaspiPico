/**
  ******************************************************************************
  * @file    flash_images.h
  * @brief   Images loaded at runtime into flash segment IMAGES by "picoload"
  *          The layout of the segment is described in
  *          fronius/src/common/pimg_format.h
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef _FLASH_IMAGES_H_
#define _FLASH_IMAGES_H_
#include "config/config.h"

#if USE_GUI_INTERFACE > 0
#if defined(RP2040_M0_1) || defined(CORE1_SIM)
    void GUI_Init_FlashImages_Core1(void);
#endif
#endif /* USE_GUI_INTERFACE */
#endif /* _FLASH_IMAGES_H_ */
