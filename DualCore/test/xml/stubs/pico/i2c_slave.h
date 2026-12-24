/* Host test replacement for the Pico SDK headers pico/i2c_slave.h and hardware/i2c.h */
#ifndef _PICO_I2C_SLAVE_H_
#define _PICO_I2C_SLAVE_H_
#include <stdint.h>
#include <stddef.h>

typedef struct i2c_inst { int dummy; } i2c_inst_t;

/* only the registers used by link_i2c.c */
typedef struct {
    volatile uint32_t enable;
    volatile uint32_t raw_intr_stat;
    volatile uint32_t txflr;
} i2c_hw_t;
#define I2C_IC_RAW_INTR_STAT_TX_ABRT_BITS   0x00000040u
#define I2C_IC_RAW_INTR_STAT_STOP_DET_BITS  0x00000200u
i2c_hw_t *i2c_get_hw ( i2c_inst_t *i2c );
extern i2c_inst_t mock_i2c1;
#define i2c1    (&mock_i2c1)

typedef enum i2c_slave_event_t {
    I2C_SLAVE_RECEIVE,
    I2C_SLAVE_REQUEST,
    I2C_SLAVE_FINISH,
} i2c_slave_event_t;

typedef void (*i2c_slave_handler_t)(i2c_inst_t *i2c, i2c_slave_event_t event);

void    i2c_slave_init       ( i2c_inst_t *i2c, uint8_t address, i2c_slave_handler_t handler );
uint8_t i2c_read_byte_raw    ( i2c_inst_t *i2c );
void    i2c_write_byte_raw   ( i2c_inst_t *i2c, uint8_t value );
size_t  i2c_get_write_available ( i2c_inst_t *i2c );
size_t  i2c_get_read_available  ( i2c_inst_t *i2c );

#endif
