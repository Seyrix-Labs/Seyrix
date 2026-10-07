#include <seyrix/dma.h>
#include <seyrix/boot.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>
static uint64_t live_pages, quarantined_pages;
bool dma_alloc_pages_below(struct dma_region *r,unsigned int pages,uint64_t limit)
{
    if (!r || r->physical || !pages || pages>256) { return false; }
    irq_state flags=arch_irq_save();
    uint64_t p=pmm_alloc_pages_below(pages,limit);
    if (p) {
        *r=(struct dma_region){.physical=p,.address=(void *)(boot_info.hhdm+p),.pages=pages};
        unsigned char *bytes=r->address;
        for (uint64_t i=0;i<(uint64_t)pages*PAGE_SIZE;++i) { bytes[i]=0; }
        live_pages+=pages;
    }
    arch_irq_restore(flags); return p!=0;
}
bool dma_alloc_pages(struct dma_region *r,unsigned int pages) { return dma_alloc_pages_below(r,pages,UINT64_MAX); }
bool dma_release(struct dma_region *r)
{
    if (!r || !r->physical || r->quarantined) { return false; }
    irq_state flags=arch_irq_save();
    for (unsigned int i=0;i<r->pages;++i) { if (!pmm_free_page(r->physical+(uint64_t)i*PAGE_SIZE)) { kernel_panic("DMA ownership"); } }
    live_pages-=r->pages; *r=(struct dma_region){0}; arch_irq_restore(flags); return true;
}
void dma_quarantine(struct dma_region *r)
{
    irq_state flags=arch_irq_save();
    if (r && r->physical && !r->quarantined) { r->quarantined=true; quarantined_pages+=r->pages; }
    arch_irq_restore(flags);
}
uint64_t dma_live_pages(void) { return live_pages; }
uint64_t dma_quarantined_pages(void) { return quarantined_pages; }
