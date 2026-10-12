#ifndef SEYRIX_VMM_H
#define SEYRIX_VMM_H
#include <stdbool.h>
#include <stdint.h>
struct page_mapping { uint64_t physical; bool writable, executable, user; };
/* Supervisor 4 KiB mappings. No replacement or W+X. Caller owns mapped frames.
 * Kernel page tables remain permanently owned by VMM, never free their frames.
 * Single CPU/IF=0 only; SMP needs locks and TLB shootdowns. */
bool vmm_map_page(uint64_t virtual_address, uint64_t physical, bool writable, bool executable);
/* Supervisor writable/NX uncached device page; single CPU, IF=0. */
bool vmm_map_device_page(uint64_t virtual_address, uint64_t physical);
bool vmm_unmap_page(uint64_t virtual_address);
bool vmm_query_page(uint64_t virtual_address, struct page_mapping *mapping);
/* Validate an HHDM range in Limine tables before boot_info/owned root exist. */
bool vmm_boot_range(uint64_t address, uint64_t size, uint64_t hhdm, bool writable);
void vmm_init(void);
void vmm_self_test(void);
uint64_t vmm_stack_init(void);
uint64_t vmm_space_create(void);
bool vmm_user_map(uint64_t space, uint64_t address, uint64_t physical, bool writable, bool executable);
/* User unmap releases empty private tables; caller still owns the leaf frame.
 * Protect is privileged and rejects W+X. Both require single CPU/IF=0. */
bool vmm_user_unmap(uint64_t space, uint64_t address);
bool vmm_user_protect(uint64_t space, uint64_t address, bool writable, bool executable);
bool vmm_user_query(uint64_t space, uint64_t address, struct page_mapping *mapping);
void vmm_space_destroy(uint64_t space);
void vmm_activate(uint64_t space);
uint64_t vmm_kernel_root(void);
uint64_t vmm_active_root(void);
/* Cumulative successful page-table allocations; use deltas only when no
 * temporary address spaces are being created/destroyed in the interval. */
uint64_t vmm_table_allocations(void);
#define USER_MIN UINT64_C(0x400000)
#define USER_END UINT64_C(0x80000000)
#define KERNEL_STACK_GUARD UINT64_C(0xffffffff90000000)
#endif
