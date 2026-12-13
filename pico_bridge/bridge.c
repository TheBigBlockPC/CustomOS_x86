#include "hardware/uart.h"
#include "pico/stdlib.h"
#include "tusb.h"

enum {
    UART_TX_PIN = 0,
    UART_RX_PIN = 1,
    RESET_PIN = 2,
    RESET_PULSE_MS = 100,
};

static bool reset_active;
static absolute_time_t reset_deadline;

void tud_cdc_send_break_cb(uint8_t interface, uint16_t duration_ms)
{
    if (interface != 0 || !duration_ms || reset_active) return;
    gpio_put(RESET_PIN, 1);
    reset_deadline = make_timeout_time_ms(RESET_PULSE_MS);
    reset_active = true;
}

static void forward_uart(void)
{
    uint8_t bytes[64];
    size_t count = 0;
    while (count < sizeof(bytes) && uart_is_readable(uart0))
        bytes[count++] = uart_getc(uart0);
    if (count && tud_cdc_connected()) {
        tud_cdc_write(bytes, count);
        tud_cdc_write_flush();
    }

    while (uart_is_writable(uart0) && tud_cdc_available())
        uart_putc_raw(uart0, tud_cdc_read_char());
}

int main(void)
{
    gpio_init(RESET_PIN);
    gpio_put(RESET_PIN, 0);
    gpio_set_dir(RESET_PIN, GPIO_OUT);

    uart_init(uart0, 115200);
    uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
    gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);
    gpio_pull_up(UART_RX_PIN);

    const tusb_rhport_init_t usb = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
    tusb_init(0, &usb);
    for (;;) {
        tud_task_ext(0, false);
        if (reset_active && time_reached(reset_deadline)) {
            gpio_put(RESET_PIN, 0);
            reset_active = false;
        }
        forward_uart();
    }
}
