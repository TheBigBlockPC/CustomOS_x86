#include "types.h"
#include "console.h"
#include "input_subsystem.h"
#include "tty.h"
#include "paging.h"
#include "memory.h"
#include "interrupts/interrupts.h"
#include "gdt/gdt.h"
#include "acpi.h"
#include "pcie.h"
#include "util.h"
#include "block_storage.h"
#include "filesystem.h"
#include "panic.h"
#include "vmm.h"
#include "hpet.h"
#include "syscall.h"
#include "tss.h"
#include "display_mgr.h"
#include "interrupts/apic.h"
#include "interrupts/lapic_timer.h"
#include "drivers/usb/usb.h"
#include "process.h"
#ifdef PLATFORM_RPI
#include "platform/rpi/rpi.h"
#endif
enum Mode {
    BASE,
    FILESYSTEM
};

static uint64_t bin_folder = 0;

enum Mode k_sehll_state = BASE;

void parse_kernel_shell(char* input){
    if(str_start_comp(input,"fs")){
        if (!fs_root()) {
            con_write("No mounted filesystem\n", 0x04);
            return;
        }
        k_sehll_state = FILESYSTEM;
        return;
    }

    if(str_start_comp(input,"C_PF")){
        volatile char* INVALLID_ADDR = (char*)0xFFFFFFFFFF;
        *INVALLID_ADDR=0;
        return;
    }
    if(str_start_comp(input,"C_DZ")){
#ifdef PLATFORM_RPI
        /* AArch64 division by zero returns zero. Use a synchronous trap. */
        __asm__ volatile("brk #0");
#else
        int a = 0;
        int b = 0;
        int c = a/b;
#endif
        return;
    }
    if (bin_folder) fs_exec(bin_folder,input);
    else con_write("No program directory\n", 0x04);
}
uint64_t fs_pos = 0;
void parse_fs_shell(char* input){
    if(str_start_comp(input,"exit")){
        k_sehll_state = BASE;
    }else if(str_start_comp(input,"ls")){
        fs_ls(fs_pos);
    }else if(str_start_comp(input,"cd ")){
        uint64_t prev_fs_pos = fs_pos;
        fs_pos = fs_cd(fs_pos,(input+3));
        if(fs_pos == 0){
            con_write("FS: INVALLID PATH",0x01);
            fs_pos  = prev_fs_pos;
        }
    }else if(str_start_comp(input,"cat ")){
        fs_cat(fs_pos,(input+4));
    }else if(str_start_comp(input,"exec ")){
        fs_exec(fs_pos,(input+5));
    }else{
        con_write("FS: INVALLID COMMAND",0x01);
    }
}

static uint64_t auto_demo_timer = 0;
static void shell_prompt(void)
{
    con_write(k_sehll_state == BASE ? "\n> " : "\nFS > ", 0x07);
    tty_allow_input();
}
void on_input(char* input){
    auto_demo_timer = 999999999;
    //con_write("Echo: ",0x07);
    //con_write(input,0x01);
    //con_write("\n",0x07);
    if(k_sehll_state == BASE){
        parse_kernel_shell(input);
    }
    else if(k_sehll_state == FILESYSTEM){
        parse_fs_shell(input);
    }

    shell_prompt();
}

void on_timer(void){
    present();
    scheduler_request();
}

void k_main(){
    con_write("kernel running\n",0x07);

#ifdef PLATFORM_RPI
    rpi_platform_init();
#else
    gdt_init();
    gdt_set_tss();
    tss_load();

    interrupts_init();

    setup_default_exceptionhanders();
    prefill_PML4();

    setup_hhdm();

    move_fb();
    set_mmu();
    page_table_t* test = mmu_create_address_space();
    mmu_set_address_space(test);
    mmu_destroy_adress_spece(test);
    con_write("setting PML4 sucsessful",0x02);
#endif
    vmm_init();
    
#ifndef PLATFORM_RPI
    init_acpi();
    apic_init();
    hpet_init();
#endif
    pci_init();
    usb_init();

#ifndef PLATFORM_RPI
    if (!lapic_timer_start(0x34, 60, on_timer))
        panic("LAPIC timer failed");
    asm volatile("sti" ::: "memory");
#endif

    setup_double_buffer();
    block_storage_init();
#ifndef PLATFORM_RPI
    syscall_init();
#endif
    process_init();
#ifdef PLATFORM_RPI
    rpi_timer_init();
#else
    interrupts_set_isr(SCHEDULER_VECTOR, scheduler_request);
#endif

    fs_init();
    fs_pos = fs_root();

    tty_init();
#ifdef PLATFORM_RPI
    rpi_program_init();
#endif
    tty_set_send_event(&on_input);
    tty_allow_input();

    uint64_t start = hpet_millis();
    present();
    uint64_t end = hpet_millis();
    con_write("Present call transfer: ",0x02);
    print_uint64_dec(end-start);
    con_write("ms\n",0x02);

    tty_print("> ");
    uint64_t next_cursor_update = hpet_millis()+250;
    bool cursor_visible = false;
    /*__asm__ volatile (
        "syscall"
    );*/
    auto_demo_timer = hpet_millis() + 3000;
    uint64_t fs_pos = fs_root();
    if (fs_pos) bin_folder = fs_cd(fs_pos,"BIN");
    while(1){
        poll_events();
#ifdef PLATFORM_RPI
        rpi_program_poll();
#endif
        if(hpet_millis() > next_cursor_update){
            next_cursor_update = hpet_millis()+500;
            cursor_visible = !cursor_visible;
            set_draw_cursor(cursor_visible);
            //hpet_debug();
            //present();
        }

        if(hpet_millis() > auto_demo_timer){
            //
            //fs_exec(fs_pos,"C_HELLO");
        }
    }
    
    return;
}
