#ifndef SEYRIX_ARCH_H
#define SEYRIX_ARCH_H

#include <stdbool.h>
#include <stdint.h>
unsigned int arch_physical_address_bits(void);

/* Early boot only: single CPU, interrupts disabled, no concurrent writers. */
void arch_disable_interrupts(void);
_Noreturn void arch_halt(void);
bool arch_serial_init(void);
bool arch_serial_write(const char *text);
bool arch_serial_try_read(uint8_t *value);
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
bool arch_fault_control_read(uint8_t *value);
#endif

#endif
