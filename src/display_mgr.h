#ifndef DISPLAY_MGR_H
#define DISPLAY_MGR_H

#include "types.h"

typedef struct {
    uint16_t w; /* Row stride in pixels, including padding. */
    uint16_t h;
    uint16_t visible_width; /* Visible pixels per row, excluding padding. */
    uint8_t red_shift;
    uint8_t reserved;
    uint32_t* fb;
} fb_t;

void dp_set_FB(uint32_t *fb_base, uint16_t row_stride, uint16_t h, uint16_t w);
void dp_set_pixel_order(bool red_low);

#ifdef BUILD_KERNEL
void setup_double_buffer();
void move_fb();
#endif

void present();
fb_t get_fb();

#endif
