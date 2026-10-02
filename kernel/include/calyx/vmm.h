#ifndef CALYX_VMM_H
#define CALYX_VMM_H
#include <stdbool.h>
#include <stdint.h>
struct page_mapping { uint64_t physical; bool writable, executable; };
/* Supervisor 4 KiB mappings. No replacement or W+X. Caller owns mapped frames.
 * Active page tables remain permanently owned by VMM, never free their frames.
 * Single CPU/IF=0 only; SMP needs locks and TLB shootdowns. */
bool vmm_map_page(uint64_t virtual_address, uint64_t physical, bool writable, bool executable);
bool vmm_unmap_page(uint64_t virtual_address);
bool vmm_query_page(uint64_t virtual_address, struct page_mapping *mapping);
void vmm_init(void);
void vmm_self_test(void);
uint64_t vmm_stack_init(void);
#define KERNEL_STACK_GUARD UINT64_C(0xffffffff90000000)
#endif
