#ifndef RPI_I2C_H
#define RPI_I2C_H

#include "../../types.h"

/* BSC1 on GPIO2/3. Calls are synchronous and must be serialized by the caller. */
void rpi_i2c_init(void);
bool rpi_i2c_read(uint8_t address, uint8_t* data, uint32_t size);
bool rpi_i2c_write(uint8_t address, const uint8_t* data, uint32_t size);

#endif
