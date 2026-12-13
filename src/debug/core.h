#ifndef CUSTOMOS_DEBUG_CORE_H
#define CUSTOMOS_DEBUG_CORE_H
#include "../types.h"
struct debug_scanout {
    uint32_t address, stride, red_low;
};
extern volatile struct debug_scanout debug_scanout;
#endif
