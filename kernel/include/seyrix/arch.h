#ifndef SEYRIX_ARCH_H
#define SEYRIX_ARCH_H

#include <stdbool.h>

/* Early boot only: single CPU, interrupts disabled, no concurrent writers. */
void arch_disable_interrupts(void);
_Noreturn void arch_halt(void);
bool arch_serial_init(void);
bool arch_serial_write(const char *text);

#endif
