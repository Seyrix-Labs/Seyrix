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
/* Atomically allocate one frame only when free frames will remain at or above
 * `minimum_free_pages`; intended for clients with a hard PMM safety reserve. */
uint64_t pmm_alloc_page_preserving(uint64_t minimum_free_pages);
uint64_t pmm_alloc_pages_below(unsigned int pages, uint64_t exclusive_limit);
bool pmm_free_page(uint64_t physical);
/* Pin counts are saturating 2-bit references (0..3). A free request on a
 * pinned page is deferred until its final unpin. Pinning requires an allocated
 * PMM frame; DMA owners may atomically drop one pin and their page ownership. */
bool pmm_pin_page(uint64_t physical);
bool pmm_unpin_page(uint64_t physical);
bool pmm_unpin_and_free_page(uint64_t physical);
uint64_t pmm_free_count(void);
void pmm_self_test(void);
#endif
