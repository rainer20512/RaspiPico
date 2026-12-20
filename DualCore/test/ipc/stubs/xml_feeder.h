/**
  ******************************************************************************
  * @file    test/ipc/stubs/xml_feeder.h
  * @brief   Host test replacement for XML/xml_feeder.h (no I2C slave SDK)
  ******************************************************************************
  */
#ifndef _XML_FEEDER_H_
#define _XML_FEEDER_H_

#include "config/config.h"

void output_putsl (const char *in, uint8_t len);

#endif /* _XML_FEEDER_H_ */
