#ifdef PLATFORM_RPI
#include "rpi.h"
#include "../../console.h"
#include "../../console_renderer.h"
#include "../../display_mgr.h"
#include "../../input_subsystem.h"
#include "../../process.h"
#include "../../util.h"

static kb_event shell_keyboard;

void rpi_program_graphics(void)
{
    process_t* process = process_get_current();
    if (!process->uses_graphics)
        con_write("ARM64 framebuffer mapped; Esc closes the graphics program\n", 0x07);
    process->uses_graphics = true;
}

static void program_key(uint8_t scan, char ascii, int down)
{
    if (down && (scan == 1 || ascii == 27 || ascii == 3)) {
        process_t* kernel = process_get_current();
        /* Close the most recently launched live graphics process. */
        for (process_t* task = kernel->prev; task != kernel; task = task->prev) {
            if (task->uses_graphics && task->state != PROCESS_TERMINATED) {
                task->state = PROCESS_TERMINATED;
                task->exit_code = 0;
                return;
            }
        }
    }
    shell_keyboard(scan, ascii, down);
}

void rpi_program_init(void)
{
    shell_keyboard = get_kb_handler();
    set_kb_handler(program_key);
}

void rpi_program_poll(void)
{
    process_t* kernel = process_get_current();
    bool runnable = false;
    bool graphics_active = false;
    bool graphics_exited = false;
    for (process_t* task = kernel->next; task != kernel;) {
        process_t* next = task->next;
        if (task->state == PROCESS_TERMINATED) {
            int64_t status = task->exit_code;
            graphics_exited |= task->uses_graphics;
            mmu_set_address_space(task->pml4);
            process_destroy(task);
            /* Teardown restores the kernel's address space. */
            con_write("ARM64 program exited: ", 0x07);
            print_uint64(status);
            con_write("\n", 0x07);
        } else {
            runnable |= task->state == PROCESS_READY;
            graphics_active |= task->uses_graphics;
        }
        task = next;
    }

    if (graphics_exited && !graphics_active) {
        console_state_t console;
        con_export_state(&console);
        fb_t fb = get_fb();
        memory_zero(fb.fb, (uint64_t)fb.w * fb.h * sizeof(*fb.fb));
        cr_set_FB(fb.fb, fb.w, fb.h, fb.visible_width);
        con_import_state(&console);
    }

    if (runnable) {
        /* Switch out of EL1 only after input and process teardown finish. */
        __asm__ volatile("svc #1" ::: "memory");
    }
}
#endif
