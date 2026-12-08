#include "types.h"
#include "util.h"
#include "console.h"
#include <stddef.h>

void *memset(void *dest, int value, size_t count)
{
    memory_set(dest, (unsigned char)value, count);
    return dest;
}

void memory_zero(void* ptr, uint64_t size)
{
    volatile uint8_t* bytes = (volatile uint8_t*)ptr;
    for (uint64_t i = 0; i < size; i++) {
        bytes[i] = 0;
    }
}

void memory_set(void* ptr, uint64_t size, uint8_t val)
{
    volatile uint8_t* bytes = (volatile uint8_t*)ptr;
    for (uint64_t i = 0; i < size; i++) {
        bytes[i] = val;
    }
}

void memory_copy(void* dst, const void* src, uint64_t size)
{
    volatile uint8_t* out = (volatile uint8_t*)dst;
    volatile const uint8_t* in = (volatile const uint8_t*)src;
    for (uint64_t i = 0; i < size; i++) {
        out[i] = in[i];
    }
}

void framebuffer_copy(void* dst, const void* src,
                      uint64_t size)
{
#ifdef PLATFORM_RPI
    /* Framebuffer and back buffer are aligned. Use wide stores to the
     * noncacheable scanout, with a tail for an odd pixel count. */
    typedef uint64_t framebuffer_word __attribute__((may_alias));
    volatile framebuffer_word* out = dst;
    const framebuffer_word* in = src;
    uint64_t words = size / sizeof(*out);
    for (uint64_t i = 0; i < words; i++) out[i] = in[i];
    memory_copy((void*)(out + words), in + words, size % sizeof(*out));
    __asm__ volatile("dsb st" ::: "memory");
#else
    uint64_t count = size / 4;

    __asm__ volatile(
        "cld\n\t"
        "rep movsl"
        : "+D"(dst), "+S"(src), "+c"(count)
        :
        : "memory", "cc"
    );

    __asm__ volatile("sfence" ::: "memory");
#endif
}

void str_copy(char* dest, char* src, bool add_null){
    int i=0;
    while(true){
        char value = src[i];
        if(value == 0) break;
        dest[i] = value;
        i++;
    }
    if(add_null){
        dest[i] = 0;
    }
}

bool str_start_comp(char* a, char* b){
    int i=0;
    while(true){
        if(b[i] == 0) return true;
        if(a[i] == 0) return false;
        if(a[i] != b[i]) return false;
        i++;
    }
}
bool byte_comp(char* a, char* b,uint64_t length){
    for(uint64_t i=0;i<length;i++){
        if(a[i] != b[i]) return false;
    }
    return true;
}

uint64_t int_div_round_up(uint64_t a, uint64_t b){
    return a / b + (a % b != 0);
}
void print_uint64(uint64_t val){
    char hex_chars[16] = {
        '0','1','2','3','4','5','6','7',
        '8','9','A','B','C','D','E','F'
    };

    con_write("0x", 0x07);

    int start = 0;
    if(val <= 0xFFFFFFFF){
        start = 16-8;
    }
    if(val <= 0xFFFF){
        start = 16-4;
    }
    if(val <= 0xFF){
        start = 16-2;
    }

    for(int i = start; i < 16; i++){
        int shift = (15 - i) * 4;
        uint8_t digit = (val >> shift) & 0x0F;

        char seq[2] = {
            hex_chars[digit],
            '\0'
        };

        con_write(seq, 0x07);
    }
}

void print_uint64_full(uint64_t val){
    char hex_chars[16] = {
        '0','1','2','3','4','5','6','7',
        '8','9','A','B','C','D','E','F'
    };

    con_write("0x", 0x07);

    for(int i = 0; i < 16; i++){
        int shift = (15 - i) * 4;
        uint8_t digit = (val >> shift) & 0x0F;

        char seq[2] = {
            hex_chars[digit],
            '\0'
        };

        con_write(seq, 0x07);
    }
}

void print_uint64_dec(uint64_t val)
{
    char buffer[21]; /* 20 decimal digits plus terminator. */
    int position = 20;
    buffer[position] = 0;
    do {
        buffer[--position] = '0' + val % 10;
        val /= 10;
    } while (val);
    con_write(buffer + position, 0x07);
}

uint64_t get_min(uint64_t a, uint64_t b){
    if(a < b){
        return a;
    }else{
        return b;
    }
}
uint64_t get_max(uint64_t a, uint64_t b){
    if(a > b){
        return a;
    }else{
        return b;
    }
}
