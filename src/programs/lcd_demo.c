#include "syscall.h"

int main(void)
{
    static const uint8_t glyphs[] = {
        0x00, 0x0a, 0x1f, 0x1f, 0x1f, 0x0e, 0x04, 0x00, /* Heart */
        0x04, 0x04, 0x0e, 0x1f, 0x0e, 0x04, 0x04, 0x00, /* Spark */
    };
    static const char blank[] =
        "                    "
        "                    "
        "                    "
        "                    ";
    static const char title[] = "CustomOS LCD";
    static const uint8_t across_rows[] = {'[', 0, 1, ']', ' ', 'W', 'r', 'a', 'p'};
    static const uint8_t custom_text[] = {0, ' ', 'G', 'l', 'y', 'p', 'h', 's', ' ', 1};
    static const char footer[] = "20x4";

    uint64_t text = sys_open("/dev/lcd/text");
    uint64_t cgram = sys_open("/dev/lcd/cgram");
    int status = 1;
    if (text == VFS_BAD_FD || cgram == VFS_BAD_FD) {
        static const char message[] = "LCD_DEMO: no 20x4 LCD detected\n";
        sys_write(message, sizeof(message) - 1);
    } else if (sys_file_write(cgram, 0, glyphs, sizeof(glyphs)) ||
               sys_file_write(text, 0, blank, sizeof(blank) - 1) ||
               sys_file_write(text, 2, title, sizeof(title) - 1) ||
               sys_file_write(text, 18, across_rows, sizeof(across_rows)) ||
               sys_file_write(text, 45, custom_text, sizeof(custom_text)) ||
               sys_file_write(text, 76, footer, sizeof(footer) - 1)) {
        static const char message[] = "LCD_DEMO: LCD write failed\n";
        sys_write(message, sizeof(message) - 1);
    } else {
        static const char message[] = "LCD_DEMO: displayed custom glyphs and positioned text\n";
        sys_write(message, sizeof(message) - 1);
        status = 0;
    }

    if (cgram != VFS_BAD_FD) sys_close(cgram);
    if (text != VFS_BAD_FD) sys_close(text);
    return status;
}
