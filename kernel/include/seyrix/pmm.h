#ifndef SEYRIX_PMM_H
#define SEYRIX_PMM_H
#include <stdbool.h>
#include <stdint.h>
#define PAGE_SIZE UINT64_C(4096)
/* Single-CPU operations guard their bitmap/accounting with irqsave.
 * Add a shared lock before SMP use. pmm_init is boot-only with IF clear.
 * Physical address 0 signals allocation failure; free returns false on misuse.
 * Only allocated PMM frames can be freed; permanent reservations cannot. */
void pmm_init(void);
uint64_t pmm_alloc_page(void);
uint64_t pmm_alloc_pages_below(unsigned int pages, uint64_t exclusive_limit);
bool pmm_free_page(uint64_t physical);
uint64_t pmm_free_count(void);
void pmm_self_test(void);
#endif
