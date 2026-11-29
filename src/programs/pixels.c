#include "syscall.h"
#include "pixels_image.h"

static uint8_t pixels[PIXELS_WIDTH * PIXELS_HEIGHT * 3ULL];

int main(void)
{
    static const char path[] = "/BIN/PIXELS.RAW";
    uint64_t file = sys_open(path);
    uint64_t size;
    if (file == VFS_BAD_FD || sys_get_size(file, &size) || size != sizeof(pixels) ||
        sys_read(file, 0, pixels, size)) {
        if (file != VFS_BAD_FD) sys_close(file);
        static const char error[] = "Could not read /BIN/PIXELS.RAW\n";
        sys_write(error, sizeof(error) - 1);
        return 1;
    }
    sys_close(file);

    fb_t display;
    if (sys_gfx(&display) || !display.visible_width || !display.h) return 1;

    /* Fit the image inside the visible area while retaining its aspect ratio. */
    uint32_t width = display.visible_width;
    uint32_t height = display.h;
    if ((uint64_t)width * PIXELS_HEIGHT > (uint64_t)height * PIXELS_WIDTH)
        width = (uint64_t)height * PIXELS_WIDTH / PIXELS_HEIGHT;
    else
        height = (uint64_t)width * PIXELS_HEIGHT / PIXELS_WIDTH;
    if (!width || !height) return 1;

    uint32_t left = (display.visible_width - width) / 2;
    uint32_t top = (display.h - height) / 2;
    uint32_t blue_shift = 16 - display.red_shift;
    volatile uint32_t* framebuffer = display.fb;
    static const char message[] = "Drawing /BIN/PIXELS.RAW\n";
    sys_write(message, sizeof(message) - 1);
    for (uint32_t y = 0; y < display.h; y++) {
        for (uint32_t x = 0; x < display.visible_width; x++)
            framebuffer[(uint64_t)y * display.w + x] = 0;
    }
    for (uint32_t y = 0; y < height; y++) {
        uint64_t source_y = (uint64_t)y * PIXELS_HEIGHT / height;
        for (uint32_t x = 0; x < width; x++) {
            uint64_t source_x = (uint64_t)x * PIXELS_WIDTH / width;
            const uint8_t* rgb = pixels + (source_y * PIXELS_WIDTH + source_x) * 3;
            framebuffer[(uint64_t)(top + y) * display.w + left + x] =
                (uint32_t)rgb[0] << display.red_shift | (uint32_t)rgb[1] << 8 |
                (uint32_t)rgb[2] << blue_shift;
        }
    }
    for (;;) sys_yield();
}
