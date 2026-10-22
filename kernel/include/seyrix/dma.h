#ifndef SEYRIX_DMA_H
#define SEYRIX_DMA_H
#include <stdbool.h>
#include <stdint.h>

enum dma_ownership_state {
    DMA_OWNERSHIP_NONE=0,
    DMA_OWNERSHIP_CPU=1,
    DMA_OWNERSHIP_DEVICE=2,
    DMA_OWNERSHIP_QUARANTINED=3
};

/* Contiguous, zeroed PMM allocation. `physical` is the CPU-side frame address;
 * `device_address` is what the device consumes. Without a verified IOMMU they
 * are equal (identity DMA), so this API provides no device isolation. */
struct dma_region {
    uint64_t physical, device_address;
    void *address;
    uint32_t pages, generation;
    uint16_t slot;
    enum dma_ownership_state ownership;
    bool quarantined;
};

/* Scatter/gather pages are caller-owned, stable kernel memory while pinned.
 * Input each entry's physical_address; pin fills device_address. Identity DMA
 * means the two values are equal today, without implying IOMMU translation. */
struct dma_sg_entry { uint64_t physical_address, device_address; };
struct dma_sg_list {
    struct dma_sg_entry *entries;
    uint32_t count, capacity, generation;
    uint16_t slot;
    enum dma_ownership_state ownership;
};

bool dma_alloc_pages_below(struct dma_region *, unsigned int, uint64_t);
bool dma_alloc_pages(struct dma_region *, unsigned int);
/* Device access begins before publishing any address/descriptor to hardware.
 * Completion transfers a completed transaction back to CPU ownership; a
 * persistent queue stays device-owned until dma_device_quiesced succeeds. */
bool dma_device_publish(struct dma_region *);
bool dma_device_complete(struct dma_region *);
bool dma_device_quiesced(struct dma_region *);
bool dma_release(struct dma_region *);
void dma_quarantine(struct dma_region *);

bool dma_sg_pin_pages(struct dma_sg_list *, uint32_t count,
                      uint64_t exclusive_device_address_limit);
bool dma_sg_device_publish(struct dma_sg_list *);
bool dma_sg_device_complete(struct dma_sg_list *);
bool dma_sg_device_quiesced(struct dma_sg_list *);
bool dma_sg_unpin(struct dma_sg_list *);
void dma_sg_quarantine(struct dma_sg_list *);

uint64_t dma_live_pages(void);
uint64_t dma_pinned_pages(void);
uint64_t dma_quarantined_pages(void);
#endif
