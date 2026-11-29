#ifndef RPI_H
#define RPI_H
#include "../../types.h"
#include "../../memory.h"

#define RPI_PERIPHERALS 0xfe000000ULL
#define RPI_GICD 0xff841000ULL
#define RPI_GICC 0xff842000ULL
static inline volatile uint32_t* rpi_reg(uint64_t physical)
{
    return (volatile uint32_t*)(HHDM_BASE + physical);
}
uint64_t rpi_micros(void);
void rpi_delay_us(uint64_t us);
bool rpi_property(uint32_t* message);
uint32_t rpi_clock_rate(uint32_t clock);
bool rpi_xhci_firmware_init(void);
void rpi_platform_init(void);
void rpi_timer_init(void);
void rpi_uart_init(void);
int rpi_uart_read(void);
void rpi_uart_write(char c);
void rpi_program_init(void);
void rpi_program_poll(void);
void rpi_program_graphics(void);
bool rpi_user_translate(uint64_t va, bool write, uint64_t* pa);
void rpi_enable_caches(void);
void rpi_sync_code(void* address, uint64_t length);
void rpi_dma_map(uint64_t physical);
void rpi_dma_unmap(uint64_t physical);
#endif
