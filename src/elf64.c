#include "types.h"
#include "util.h"
#include "console.h"
#include "elf64.h"
#include "paging.h"
#include "process.h"
#include "user_memory.h"

#define USER_STACK_VA 0x3200000ULL

typedef struct {
    char magic[4];
    uint8_t mode;
    uint8_t endian;
    uint8_t header_ver;
    uint8_t os_abi;
    uint8_t abi_version;
    uint8_t unused[7];

    uint16_t type;
    uint16_t isa;
    uint32_t elf_version;

    uint64_t program_entry_address;
    uint64_t program_header_offset;
    uint64_t section_header_offset;

    uint32_t flags;

    uint16_t elf_header_size;
    uint16_t program_header_entry_size;
    uint16_t program_header_count;
    uint16_t section_header_entry_size;
    uint16_t section_header_count;
    uint16_t section_header_string_index;
} ELF_header_t;

_Static_assert(sizeof(ELF_header_t) == 64,
               "Invalid ELF64 header size");

typedef struct {
    uint32_t type;
    uint32_t flags;
    uint64_t file_offset;
    uint64_t virtual_address;
    uint64_t physical_address;
    uint64_t file_size;
    uint64_t memory_size;
    uint64_t alignment;
} ELF_program_header_t;

_Static_assert(sizeof(ELF_program_header_t) == 56,
               "Invalid ELF64 program header size");

               #define PT_LOAD 1

#define PF_X 0x01
#define PF_W 0x02
#define PF_R 0x04

uint64_t elf_to_page_flags(uint32_t flags) {
    uint64_t result = PAGE_USER;

    if(flags & PF_W)
        result |= PAGE_RW;

    if(!(flags & PF_X))
        result |= PAGE_NX;

    return result;
}


static uint64_t last_top = 0;
bool load_segment(
    process_t* process,
    const char* data,
    const ELF_program_header_t* ph
) {
    if(ph->memory_size == 0)
        return true;
    uint64_t start = ph->virtual_address;
    uint64_t size = ph->memory_size;
    uint64_t file_offset = ph->file_offset;
    uint64_t flags = elf_to_page_flags(ph->flags);
    uint64_t page_aligned_start = start & ~(PAGE_SIZE_4K-1);

    if(page_aligned_start < last_top){
        return false;
    }
    last_top = (start+size+PAGE_SIZE_4K-1) & ~(PAGE_SIZE_4K-1);

    uint64_t padding = start-page_aligned_start;
    um_create_segment(process,page_aligned_start,(void*)(data+file_offset),size,ph->file_size,flags,padding);
    return true;
}

bool load_program_headers(
    process_t* process,
    const char* data,
    uint64_t size,
    const ELF_header_t* header
) {
    if(header->program_header_entry_size !=
       sizeof(ELF_program_header_t))
        return false;
    
    uint64_t offset = header->program_header_offset;
    uint64_t count = header->program_header_count;

    if(offset > size || count == 0)
        return false;

    if(count > (size - offset) /
               sizeof(ELF_program_header_t))
        return false;

    bool valid_entry = false;
#ifdef PLATFORM_RPI
    uint64_t total_memory = 0;
#endif

    for(uint64_t i = 0; i < count; i++) {
        ELF_program_header_t* ph = (ELF_program_header_t*)(data + offset + i*sizeof(ELF_program_header_t));
        if(ph->type == 2 || ph->type == 3 || ph->type == 7)
            return false;
        
        if(ph->type != PT_LOAD)
            continue;
        
        if(ph->file_size > ph->memory_size)
            return false;
        
        if(ph->file_offset > size ||
           ph->file_size > size - ph->file_offset)
            return false;
        
        const uint64_t user_limit = 0x0000800000000000ULL;

        if(ph->virtual_address < 0x1000 ||
           ph->virtual_address >= user_limit ||
           ph->memory_size >
               user_limit - ph->virtual_address ||
           (ph->virtual_address < USER_STACK_VA + PAGE_SIZE_4K &&
            USER_STACK_VA < ph->virtual_address + ph->memory_size))
            return false;
#ifdef PLATFORM_RPI
        /* Keep a single ELF from exhausting this port's bounded RAM pool. */
        uint64_t needed = ph->memory_size + (ph->virtual_address & 4095) + 4095;
        needed &= ~4095ULL;
        if (needed > 32 * 1024 * 1024 - total_memory ||
            (ph->flags & (PF_W | PF_X)) == (PF_W | PF_X))
            return false;
        total_memory += needed;
#endif
        
        if((ph->virtual_address & 0xFFF) !=
           (ph->file_offset & 0xFFF))
            return false;
        
        if(ph->alignment > 1) {
            if(ph->alignment & (ph->alignment - 1))
                return false;

            if((ph->virtual_address & (ph->alignment - 1)) !=
               (ph->file_offset & (ph->alignment - 1)))
                return false;
        }
        // Entry point must be inside executable memory.
        if((ph->flags & PF_X) &&
           header->program_entry_address >=
               ph->virtual_address &&
           header->program_entry_address <
               ph->virtual_address + ph->memory_size) {

            valid_entry = true;
        }

        if(!load_segment(process,data, ph))
            return false;
    }
    return valid_entry;
}

void parse_ELF(char* data,uint64_t filesize){
    last_top = 0;
    if (filesize < sizeof(ELF_header_t)) {
        con_write("ERROR: truncated ELF header\n",0x01);
        return;
    }
    ELF_header_t* header = (ELF_header_t*)data;
    if(!byte_comp((char*)(&(header->magic)),"\x7F" "ELF",4)){
        con_write("ERROR: no a ELF\n",0x01);
        return;
    }
    if(header->mode != 2){
        con_write("ERROR: non 64 bit ELF not supported\n",0x01);
        return;
    }
    if(header->endian != 1 || header->header_ver != 1 || header->elf_version != 1 ||
       header->elf_header_size != sizeof(ELF_header_t)) {
        con_write("ERROR: invalid ELF header\n",0x01);
        return;
    }
    if(header->type != 2){
        con_write("ERROR: non executable ELF\n",0x01);
        print_uint64(header->type);
        con_write("\n",0x02);
        return;
    }
#ifdef PLATFORM_RPI
    const uint16_t machine = 183; /* EM_AARCH64 */
#else
    const uint16_t machine = 0x3E;
#endif
    if(header->isa != machine){
        con_write("ERROR: incompatible instructionset\n",0x01);
        print_uint64(header->isa);
        con_write("\n",0x02);
        return;
    }
#ifdef ELF_DEBUG
    con_write("Entry: ",0x02);
    print_uint64(header->program_entry_address);
    con_write("\nProgram header: ",0x02);
    print_uint64(header->program_header_offset);
    con_write("\nProgram header entry size: ",0x02);
    print_uint64(header->program_header_entry_size);
    con_write("\nProgram header entry count: ",0x02);
    print_uint64(header->program_header_count);
    con_write("\nSection header: ",0x02);
    print_uint64(header->section_header_offset);
    con_write("\nSection header entry size: ",0x02);
    print_uint64(header->section_header_entry_size);
    con_write("\nSection header entry count: ",0x02);
    print_uint64(header->section_header_count);
    con_write("\nSection header strings index: ",0x02);
    print_uint64(header->section_header_string_index);
    con_write("\nELF header size: ",0x02);
    print_uint64(header->elf_header_size);
    con_write("\n",0x02);
#endif

    process_t* process = process_create();

    if (!process)
        return;

    // Preserve the currently active address space.
    page_table_t* previous =
        process_get_current()->pml4;

    // Temporarily activate the new address space.
    mmu_set_address_space(process->pml4);

    if (!load_program_headers(process, data, filesize, header)) {
        process_destroy(process);
        mmu_set_address_space(previous);
        con_write("ERROR: invalid ELF segments\n",0x01);
        return;
    }

    // Initialize process-specific user memory.
    process->user_stack_base = USER_STACK_VA;
    process->user_stack_size = PAGE_SIZE_4K;

    // Allocate and map the user stack.
    process_create_user_stack(process);

    // Prepare the initial CPU context.
    process_init_context(
        process,
        header->program_entry_address,
        process->user_stack_base +
            process->user_stack_size
    );

    // Restore the previous address space.
    mmu_set_address_space(previous);

    // The scheduler can now execute the process.
    process_make_ready(process);
}
