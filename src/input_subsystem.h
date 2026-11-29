#ifndef INPUT_SUBSYSTEM_H
#define INPUT_SUBSYSTEM_H
#include "types.h"
typedef void (*kb_event)(uint8_t scancode, char ascii, int k_down);
void set_kb_handler(kb_event handler);
#ifdef PLATFORM_RPI
kb_event get_kb_handler(void);
#endif
void poll_events();
#endif
