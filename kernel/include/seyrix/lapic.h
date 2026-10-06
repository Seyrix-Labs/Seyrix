#ifndef SEYRIX_LAPIC_H
#define SEYRIX_LAPIC_H
#include <stdbool.h>
#include <stdint.h>
/* Lazy generic BSP-only LAPIC; PIC remains the legacy interrupt backend. */
bool lapic_init(void);
uint32_t lapic_id(void);
bool lapic_is_x2apic(void);
bool lapic_x2apic_supported(void);
bool lapic_set_tpr(uint8_t priority);
bool lapic_vector_pending(unsigned int vector);
uint64_t lapic_eoi_count(void);
uint32_t lapic_msi_address(void);
void lapic_eoi(void);
#endif
