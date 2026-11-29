#ifdef PLATFORM_RPI
#include "rpi.h"
#include "../../console.h"
#include "../../process.h"
#include "../../syscall.h"
#include "../../util.h"

_Static_assert(__builtin_offsetof(exception_frame_t, sp_el0) == 248, "SP offset");
_Static_assert(__builtin_offsetof(exception_frame_t, q) == 304, "SIMD offset");
_Static_assert(sizeof(exception_frame_t) == 560, "exception frame size");

/* BCM2711 ARM-local peripherals use the CPU's 0xff800000 alias. */
#define GICD_CTLR       0x000
#define GICD_ICENABLER0 0x180
#define GICD_ICPENDR0   0x280
#define GICD_ISENABLER0 0x100
#define GICD_IPRIORITYR 0x400
#define GICC_CTLR       0x000
#define GICC_PMR        0x004
#define GICC_IAR        0x00c
#define GICC_EOIR       0x010
#define PHYSICAL_TIMER_PPI 30

static uint64_t timer_period;
static uint64_t next_tick;
extern void on_timer(void);
extern __attribute__((noreturn)) void rpi_exception_panic(uint64_t, uint64_t, uint64_t);

static uint64_t counter(void)
{
    uint64_t ticks;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(ticks));
    return ticks;
}

static void arm_timer(void)
{
    uint64_t now = counter();
    next_tick += timer_period;
    if (next_tick <= now) next_tick = now + timer_period;
    __asm__ volatile("msr cntp_cval_el0, %0; isb" :: "r"(next_tick) : "memory");
}

void rpi_timer_init(void)
{
    const uint32_t mask = 1u << PHYSICAL_TIMER_PPI;
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntfrq_el0; msr cntp_ctl_el0, xzr" : "=r"(frequency));
    timer_period = frequency / 60;
    next_tick = counter();

    *rpi_reg(RPI_GICD + GICD_ICENABLER0) = mask;
    *rpi_reg(RPI_GICD + GICD_ICPENDR0) = mask;
    *(volatile uint8_t*)(HHDM_BASE + RPI_GICD + GICD_IPRIORITYR + PHYSICAL_TIMER_PPI) = 0x80;
    *rpi_reg(RPI_GICC + GICC_PMR) = 0xff;
    *rpi_reg(RPI_GICD + GICD_CTLR) = 1;
    *rpi_reg(RPI_GICC + GICC_CTLR) = 1;
    *rpi_reg(RPI_GICD + GICD_ISENABLER0) = mask;
    arm_timer();
    __asm__ volatile("msr cntp_ctl_el0, %0; dsb sy; isb; msr daifclr, #2"
                     :: "r"(1ULL) : "memory");
}

exception_frame_t* rpi_irq_handler(exception_frame_t* frame)
{
    uint32_t iar = *rpi_reg(RPI_GICC + GICC_IAR);
    uint32_t irq = iar & 0x3ff;
    if (irq >= 1020) return frame;
    if (irq == PHYSICAL_TIMER_PPI) {
        arm_timer();
        on_timer();
    }
    __asm__ volatile("dsb sy" ::: "memory");
    *rpi_reg(RPI_GICC + GICC_EOIR) = iar;

    /* Defer switches while EL1 is modifying shared kernel state. */
    if (irq == PHYSICAL_TIMER_PPI && !(frame->pstate & 15) && scheduler_requested())
        return scheduler_switch(frame);
    return frame;
}

exception_frame_t* rpi_sync_handler(exception_frame_t* frame)
{
    uint64_t esr, far;
    __asm__ volatile("mrs %0, esr_el1; mrs %1, far_el1" : "=r"(esr), "=r"(far));
    bool user = !(frame->pstate & 15);
    if ((esr >> 26) == 0x15) {
        uint16_t immediate = esr;
        if (!user && immediate == 1) return scheduler_switch(frame);
        if (user && immediate == 0) {
            frame->x[0] = syscall_dispatch(frame->x[8], frame->x[0], frame->x[1]);
            return scheduler_requested() ? scheduler_switch(frame) : frame;
        }
    }
    if (!user) rpi_exception_panic(esr, frame->pc, far);

    con_write("ARM64 program fault ESR/PC/FAR: ", 0x04);
    print_uint64(esr); con_write(" ", 0x07);
    print_uint64(frame->pc); con_write(" ", 0x07);
    print_uint64(far); con_write("\n", 0x07);
    process_t* process = process_get_current();
    process->state = PROCESS_TERMINATED;
    process->exit_code = -1;
    return scheduler_switch(frame);
}
#endif
