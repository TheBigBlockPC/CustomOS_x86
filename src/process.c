#include "types.h"
#include "interrupts/interrupts.h"
#include "paging.h"
#include "tss.h"
#include "syscall.h"
#include "util.h"
#include "panic.h"
#include "vmm.h"
#include "process.h"
#include "user_memory.h"
#include "vfs.h"
#include "elf64.h"
#include "memory.h"
#include "console.h"

static volatile bool reschedule_requested = false;
static volatile bool kernel_paused;
static bool sched_initialized = false;
static process_t* current_process = 0;
void scheduler_request(void)
{
    reschedule_requested = true;
}

bool scheduler_requested(void)
{
    return reschedule_requested;
}

void scheduler_pause_kernel(bool paused)
{
    kernel_paused = paused;
}

static process_t* scheduler_get_next(void)
{
    if (!current_process)
        return 0;

    process_t* candidate = current_process->next;

    do {
        if (candidate->state == PROCESS_READY)
            return candidate;

        candidate = candidate->next;

    } while (candidate != current_process->next);

    return 0;
}

exception_frame_t* scheduler_switch(
    exception_frame_t* frame)
{
    if(!sched_initialized) return frame;
    if(!current_process) panic("");
    if (kernel_paused && !current_process->pid) return frame;
    reschedule_requested = false;
    current_process->context = frame;
    if(
        current_process->state != PROCESS_TERMINATED &&
        current_process->state != PROCESS_BLOCKED
    ) current_process->state = PROCESS_READY;

    process_t* next = scheduler_get_next();
    if (!next) panic("Scheduler: no runnable process");

    current_process = next;
    next->state = PROCESS_RUNNING;
    if (next->context == frame)
        return frame;

    mmu_set_address_space(next->pml4);

#ifndef PLATFORM_RPI
    tss_get_pointer()->rsp0 =
        next->kernel_stack_top;

    syscall_set_stack(next->kernel_stack_top);
#endif
    return next->context;
}

static process_t kernel_process;
static process_t* process_list = 0;

static uint64_t next_pid = 1;

void process_init(void)
{
    //kernel_process = (process_t){0};
    memory_set(&kernel_process,sizeof(process_t),0);
    kernel_process.pid = 0;
    kernel_process.state = PROCESS_RUNNING;

    kernel_process.pml4 =
        mmu_get_default_address_space();

    kernel_process.kernel_stack = 0;

#ifndef PLATFORM_RPI
    kernel_process.kernel_stack_top =
        tss_get_pointer()->rsp0;
#endif

    kernel_process.context = 0;

    // Circular doubly linked list.
    kernel_process.next = &kernel_process;
    kernel_process.prev = &kernel_process;

    process_list = &kernel_process;
    current_process = &kernel_process;
    sched_initialized = true;
}

#define KERNEL_STACK_SIZE 0x4000

process_t* process_create(void)
{
    process_t* process = vm_alloc(
        sizeof(process_t), 0, 0
    );

    if (!process)
        return 0;

    memory_zero(process, sizeof(process_t));

    process->pid = next_pid++;
    process->state = PROCESS_CREATED;

    process->pml4 = mmu_create_address_space();

    process->kernel_stack = vm_alloc(
        KERNEL_STACK_SIZE,
        VM_PAGE_ALIGNED,
        VM_FLAGS_FULL_PAGES
    );

    process->kernel_stack_top =
        (uint64_t)process->kernel_stack +
        KERNEL_STACK_SIZE;

    um_init(process);
    return process;
}

void process_init_context(
    process_t* process,
    uint64_t entry,
    uint64_t user_stack_top)
{
    exception_frame_t* frame =
        (exception_frame_t*)(
            process->kernel_stack_top -
            sizeof(exception_frame_t)
        );

    memory_zero(frame, sizeof(exception_frame_t));

#ifdef PLATFORM_RPI
    frame->pc = entry;
    frame->sp_el0 = user_stack_top;
    frame->pstate = 0x340; /* EL0t, IRQ unmasked. */
#else
    frame->rip = entry;
    frame->rsp = user_stack_top;

    frame->cs = 0x1B;
    frame->ss = 0x23;

    frame->rflags = 0x202;

#endif
    process->context = frame;
}

void process_make_ready(process_t* process)
{
    process_t* last = kernel_process.prev;

    process->next = &kernel_process;
    process->prev = last;

    last->next = process;
    kernel_process.prev = process;

    process->state = PROCESS_READY;
}

process_t* process_get_current(){
    return current_process;
}

void* proc_allocate_kernel(uint64_t size,uint64_t usr_base,uint64_t flags){
    uint64_t n_pages = int_div_round_up(size,PAGE_SIZE_4K);
    void* buffer = vm_alloc(size,VM_PAGE_ALIGNED,VM_FLAGS_FULL_PAGES);
    for(uint64_t i=0;i<n_pages;i++){
        uint64_t offset = i * PAGE_SIZE_4K;
        uint64_t phys = 0;
        uint64_t va = ((uint64_t)buffer) + offset;
        virt_to_phys(va,&phys);
        mmu_map_4k(usr_base+offset,phys,flags);
    }
    return buffer;
}

void process_create_user_stack(process_t* process){
    process->user_stack_kernel = proc_allocate_kernel(process->user_stack_size,process->user_stack_base,PAGE_RW | PAGE_USER | PAGE_NX);
}

void process_destroy(process_t* process){
    fd_close_all(&process->files);
    if(process->prev){
        process->prev->next = process->next;
        process->next->prev = process->prev;
    }
    if(process->kernel_stack){
        vm_free(process->kernel_stack);
    }
    if(process->user_stack_kernel){
        //unmap_range(process->user_stack_base,process->user_stack_size);
        vm_free(process->user_stack_kernel);
    }
    um_heap_dealloc(process);
    dealloc_segments(process);
    list_destroy(&process->heap_allocations);
    if(process->pml4){
        mmu_destroy_adress_spece(process->pml4);
    }
    list_destroy(&process->segment_allocations);
    vm_free(process);
}

void process_exec(vfs_node_t* directory, const char* path)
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
        size > 32 * 1024 * 1024 || size / PAGE_SIZE_4K + 32 >= mem_get_free_page_count()) {
        con_write("Program missing or invalid size\n", 0x04);
        return;
    }
    char* program = vm_alloc(size, 0, VM_FLAGS_DEFAULT);
    if (vfs_read(file, 0, program, size) == VFS_READ_OK) exec_ELF(program, size);
    else con_write("Program read failed\n", 0x04);
    vm_free(program);
}