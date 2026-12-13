#include "lcd.h"
#include "i2c.h"
#include "rpi.h"
#include "../../util.h"

/* Backpack pinout P0=RS, P1=RW (held low), P2=E, P3=backlight, P4..7=D4..7. */
#define LCD_RS        (1u << 0)
#define LCD_ENABLE    (1u << 2)
#define LCD_BACKLIGHT (1u << 3)
#define LCD_SET_CGRAM 0x40
#define LCD_SET_DDRAM 0x80
#define LCD_BYTE_STATES 6

static const uint8_t row_address[RPI_LCD_ROWS] = {0x00, 0x40, 0x14, 0x54};
static uint8_t address;
static bool synchronized;
static uint8_t text[RPI_LCD_TEXT_SIZE];
static uint8_t glyphs[RPI_LCD_CGRAM_SIZE];

static void encode_nibble(uint8_t* states, uint8_t nibble, uint8_t mode)
{
    uint8_t pins = (nibble << 4) | LCD_BACKLIGHT | mode;
    states[0] = pins;
    states[1] = pins | LCD_ENABLE;
    states[2] = pins;
}

static void encode_byte(uint8_t* states, uint8_t data, uint8_t mode)
{
    encode_nibble(states, data >> 4, mode);
    encode_nibble(states + 3, data & 0x0f, mode);
}

static bool send_nibble(uint8_t nibble)
{
    uint8_t states[3];
    encode_nibble(states, nibble, 0);
    return rpi_i2c_write(address, states, sizeof(states));
}

static bool send_command(uint8_t command)
{
    uint8_t states[LCD_BYTE_STATES];
    encode_byte(states, command, 0);
    return rpi_i2c_write(address, states, sizeof(states));
}

static bool write_span(uint8_t command, const uint8_t* bytes, uint64_t size)
{
    /* At 100 kHz the expander writes also provide the LCD setup and hold
     * times and the execution delay for these commands and data bytes. */
    uint8_t states[LCD_BYTE_STATES * (1 + RPI_LCD_CGRAM_SIZE)];
    encode_byte(states, command, 0);
    for (uint64_t i = 0; i < size; i++)
        encode_byte(states + LCD_BYTE_STATES * (i + 1), bytes[i], LCD_RS);
    return rpi_i2c_write(address, states, LCD_BYTE_STATES * (size + 1));
}

static bool write_text(uint64_t offset, const uint8_t* bytes, uint64_t size)
{
    while (size) {
        uint64_t row = offset / RPI_LCD_COLUMNS;
        uint64_t column = offset % RPI_LCD_COLUMNS;
        uint64_t span = get_min(size, RPI_LCD_COLUMNS - column);
        if (!write_span(LCD_SET_DDRAM | (row_address[row] + column), bytes, span))
            return false;
        offset += span;
        bytes += span;
        size -= span;
    }
    return true;
}

static bool restore_display(void)
{
    uint8_t idle = LCD_BACKLIGHT;
    if (!rpi_i2c_write(address, &idle, 1)) return false;
    rpi_delay_us(50000);
    if (!send_nibble(3)) return false;
    rpi_delay_us(4500);
    if (!send_nibble(3)) return false;
    rpi_delay_us(150);
    if (!send_nibble(3) || !send_nibble(2)) return false;
    if (!send_command(0x28) || !send_command(0x08) || !send_command(0x01)) return false;
    rpi_delay_us(2200);
    /* Increment the address, then replay the last successful file contents. */
    return send_command(0x06) && write_span(LCD_SET_CGRAM, glyphs, sizeof(glyphs)) &&
           write_text(0, text, sizeof(text)) && send_command(0x0c);
}

bool rpi_lcd_init(void)
{
    rpi_i2c_init();
    uint8_t pins;
    if (rpi_i2c_read(0x27, &pins, 1)) address = 0x27;
    else if (rpi_i2c_read(0x3f, &pins, 1)) address = 0x3f;
    else return false;

    for (unsigned i = 0; i < sizeof(text); i++) text[i] = ' ';
    synchronized = restore_display();
    return synchronized;
}

void rpi_lcd_read(bool cgram, uint64_t offset, void* buffer, uint64_t size)
{
    const uint8_t* file = cgram ? glyphs : text;
    memory_copy(buffer, file + offset, size);
}

bool rpi_lcd_write(bool cgram, uint64_t offset, const void* buffer, uint64_t size)
{
    uint64_t length = cgram ? sizeof(glyphs) : sizeof(text);
    if (!address || offset > length || size > length - offset) return false;
    if (!size) return true;
    if (!synchronized && !restore_display()) return false;

    synchronized = cgram ? write_span(LCD_SET_CGRAM | offset, buffer, size) :
                           write_text(offset, buffer, size);
    if (!synchronized) return false;
    uint8_t* file = cgram ? glyphs : text;
    memory_copy(file + offset, buffer, size);
    return true;
}
