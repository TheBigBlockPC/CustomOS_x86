#ifndef SYSCALL_H
#define SYSCALL_H
#include "types.h"

void syscall_init(void);
void syscall_set_stack(uint64_t stack_top);
uint64_t syscall_dispatch(uint64_t number, uint64_t arg0, uint64_t arg1);
#endif
