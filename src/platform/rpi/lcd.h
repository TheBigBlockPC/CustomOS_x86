#ifndef RPI_LCD_H
#define RPI_LCD_H

#include "../../types.h"

#define RPI_LCD_COLUMNS 20
#define RPI_LCD_ROWS 4
#define RPI_LCD_TEXT_SIZE (RPI_LCD_COLUMNS * RPI_LCD_ROWS)
#define RPI_LCD_CGRAM_SIZE 64

bool rpi_lcd_init(void);
void rpi_lcd_read(bool cgram, uint64_t offset, void* buffer, uint64_t size);
bool rpi_lcd_write(bool cgram, uint64_t offset, const void* buffer, uint64_t size);

#endif
