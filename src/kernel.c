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
#include "vfs.h"
#include "elf64.h"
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
enum shell_mode { SHELL, VFS_SHELL, FAT_SHELL };
static enum shell_mode mode;
static uint64_t fs_pos;
static vfs_node_t* working_directory;

static void vfs_exec(vfs_node_t* directory, const char* path)
{
    vfs_node_t* file = vfs_resolve(directory, path);
    if (!file) {
        char executable[VFS_PATH_MAX + 1];
        uint64_t length = 0;
        while (path[length] && length < VFS_PATH_MAX - 4) length++;
        if (!path[length]) {
            memory_copy(executable, path, length);
            memory_copy(executable + length, ".ELF", 5);
            file = vfs_resolve(directory, executable);
        }
    }
    uint64_t size = vfs_getsize(file);
    if (!file || (file->flags & VFS_TYPE_MASK) != VFS_FILE || !size ||
        size > 32 * 1024 * 1024 || size / PAGE_SIZE + 32 >= mem_get_free_page_count()) {
        con_write("Program missing or invalid size\n", 0x04);
        return;
    }
    char* program = vm_alloc(size, 0, VM_FLAGS_DEFAULT);
    if (vfs_read(file, 0, program, size) == VFS_READ_OK) parse_ELF(program, size);
    else con_write("Program read failed\n", 0x04);
    vm_free(program);
}

static void vfs_cat(const char* path)
{
    vfs_node_t* file = vfs_resolve(working_directory, path);
    if (!file || (file->flags & VFS_TYPE_MASK) != VFS_FILE) {
        con_write("File missing\n", 0x04);
        return;
    }
    char data[1025];
    uint64_t size = vfs_getsize(file);
    for (uint64_t offset = 0; offset < size;) {
        uint64_t bytes = get_min(size - offset, sizeof(data) - 1);
        if (vfs_read(file, offset, data, bytes) != VFS_READ_OK) {
            con_write("File read failed\n", 0x04);
            return;
        }
        data[bytes] = 0;
        con_write(data, 0x07);
        offset += bytes;
    }
}

static void parse_kernel_shell(char* input)
{
    if (str_start_comp(input, "fs") && !input[2]) {
        working_directory = vfs_root();
        vfs_retain(working_directory);
        mode = VFS_SHELL;
    } else if (str_start_comp(input, "fat") && !input[3]) {
        if (!fs_root()) {
            con_write("No mounted filesystem\n", 0x04);
            return;
        }
        fs_pos = fs_root();
        mode = FAT_SHELL;
    } else if (str_start_comp(input, "C_PF")) {
        *(volatile char*)0xFFFFFFFFFF = 0;
    } else if (str_start_comp(input, "C_DZ")) {
#ifdef PLATFORM_RPI
        /* AArch64 division by zero returns zero. Use a synchronous trap. */
        __asm__ volatile("brk #0");
#else
        int a = 0;
        int b = 0;
        int c = a/b;
#endif
    } else {
        vfs_exec(vfs_lookup(vfs_root(), "BIN"), input);
    }
}

static void parse_fs_shell(char* input)
{
    if (str_start_comp(input, "exit") && !input[4]) {
        vfs_release(working_directory);
        working_directory = 0;
        mode = SHELL;
    } else if (str_start_comp(input, "ls") && !input[2]) {
        if (mode == FAT_SHELL) {
            fs_ls(fs_pos);
            return;
        }
        for (uint64_t i = 0, count = vfs_getsize(working_directory); i < count; i++) {
            vfs_node_t* entry = vfs_readdir(working_directory, i);
            if (!entry) break;
            con_write(entry->name, 0x07);
            con_write((entry->flags & VFS_TYPE_MASK) == VFS_DIRECTORY ? "/\n" : "\n", 0x07);
        }
    } else if (str_start_comp(input, "cd ")) {
        if (mode == FAT_SHELL) {
            uint64_t cluster = fs_cd(fs_pos, input + 3);
            if (cluster) fs_pos = cluster;
            else con_write("FS: invalid path", 0x04);
            return;
        }
        vfs_node_t* directory = vfs_resolve(working_directory, input + 3);
        if (!directory || (directory->flags & VFS_TYPE_MASK) != VFS_DIRECTORY ||
            !vfs_retain(directory)) {
            con_write("FS: invalid path", 0x04);
            return;
        }
        vfs_release(working_directory);
        working_directory = directory;
    } else if (str_start_comp(input, "cat ")) {
        if (mode == FAT_SHELL) fs_cat(fs_pos, input + 4);
        else vfs_cat(input + 4);
    } else if (str_start_comp(input, "exec ")) {
        if (mode == FAT_SHELL) fs_exec(fs_pos, input + 5);
        else vfs_exec(working_directory, input + 5);
    } else {
        con_write("FS: invalid command", 0x04);
    }
}

void on_input(char* input){
    /* The shell shares VFS and block buffers with user syscalls. The timer
     * can still present, but cannot switch tasks during a shell operation. */
    scheduler_pause_kernel(true);
    if (mode == SHELL) parse_kernel_shell(input);
    else parse_fs_shell(input);
    con_write(mode == SHELL ? "\n> " : "\nFS > ", 0x07);
    tty_allow_input();
    scheduler_pause_kernel(false);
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
    vfs_init();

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
    while(1){
        poll_events();
#ifdef PLATFORM_RPI
        rpi_program_poll();
#endif
        if(hpet_millis() > next_cursor_update){
            next_cursor_update = hpet_millis()+500;
            cursor_visible = !cursor_visible;
            set_draw_cursor(cursor_visible);
        }
    }
}
