#ifndef SEYRIX_DMA_H
#define SEYRIX_DMA_H
#include <stdbool.h>
#include <stdint.h>
/* Coherent x86 DMA, contiguous PMM pages, zeroed HHDM supervisor/NX alias.
 * Quarantine is permanent until reset/reboot; release only after device quiesce. */
struct dma_region { uint64_t physical; void *address; unsigned int pages; bool quarantined; };
bool dma_alloc_pages_below(struct dma_region *, unsigned int, uint64_t);
bool dma_alloc_pages(struct dma_region *, unsigned int);
bool dma_release(struct dma_region *);
void dma_quarantine(struct dma_region *);
uint64_t dma_live_pages(void);
uint64_t dma_quarantined_pages(void);
#endif
