#include <seyrix/boot.h>
#include <seyrix/dma.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
struct boot_info boot_info;
static uint8_t memory[256*4096] __attribute__((aligned(4096)));
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state s) { (void)s; }
void log_hex(const char *s,uint64_t n) { (void)s; (void)n; }
void log_text(const char *s) { (void)s; }
_Noreturn void kernel_panic(const char *s) { (void)s; __builtin_trap(); }
__declspec(dllexport) int dma_host_validate(void)
{
    boot_info.hhdm=(uint64_t)memory-4096; boot_info.count=1;
    boot_info.regions[0]=(struct memory_region){.base=4096,.length=sizeof(memory),.type=MEMORY_USABLE};
    pmm_init(); uint64_t before=pmm_free_count();
    CHECK(!pmm_alloc_page_preserving(before) && pmm_free_count()==before);
    uint64_t reserved_floor=pmm_alloc_page_preserving(before-1);
    CHECK(reserved_floor && pmm_free_count()==before-1 &&
          !pmm_alloc_page_preserving(before-1) && pmm_free_page(reserved_floor) &&
          pmm_free_count()==before);
    uint64_t pinned=pmm_alloc_page();
    CHECK(pinned && pmm_pin_page(pinned) && pmm_pin_page(pinned) && pmm_pin_page(pinned));
    CHECK(!pmm_pin_page(pinned) && pmm_free_page(pinned) && !pmm_free_page(pinned) &&
          !pmm_pin_page(pinned) && pmm_free_count()==before-1);
    CHECK(pmm_unpin_page(pinned) && pmm_free_count()==before-1);
    CHECK(pmm_unpin_page(pinned) && pmm_free_count()==before-1 && pmm_unpin_page(pinned) &&
          !pmm_unpin_page(pinned) && pmm_free_count()==before);
    struct dma_region a={0},b={0};
    CHECK(!dma_alloc_pages(&a,0) && !dma_alloc_pages(&a,257));
    CHECK(!dma_alloc_pages_below(&a,2,0x3000) && pmm_free_count()==before);
    CHECK(dma_alloc_pages_below(&a,3,0x6000) && a.physical==0x2000 &&
          a.device_address==a.physical && a.pages==3 && a.ownership==DMA_OWNERSHIP_CPU);
    CHECK(!dma_device_complete(&a) && !dma_device_quiesced(&(struct dma_region){0}));
    CHECK(pmm_free_count()==before-3 && dma_live_pages()==3);
    CHECK(pmm_free_page(a.physical) && !pmm_pin_page(a.physical) && pmm_free_count()==before-3);
    /* Owner teardown defers reclamation; the DMA pin still protects the frame. */
    struct dma_region stale_region=a;
    CHECK(dma_device_publish(&a) && a.ownership==DMA_OWNERSHIP_DEVICE && !dma_device_publish(&a));
    CHECK(!dma_release(&a) && !dma_release(&stale_region));
    CHECK(dma_device_complete(&a) && a.ownership==DMA_OWNERSHIP_CPU && !dma_device_complete(&a));
    CHECK(!dma_alloc_pages(&a,1));
    uint8_t *p=a.address;
    for (unsigned int i=0;i<3*4096;++i) { CHECK(!p[i]); p[i]=0xaa; }
    CHECK(dma_release(&a) && !dma_release(&a) && !dma_release(&stale_region) && pmm_free_count()==before);
    CHECK(dma_alloc_pages_below(&a,3,0x6000)); p=a.address;
    for (unsigned int i=0;i<3*4096;++i) { CHECK(!p[i]); }
    CHECK(dma_release(&a));
    uint64_t first=pmm_alloc_page(),second=pmm_alloc_page(); CHECK(first && second);
    CHECK(pmm_free_page(first));
    CHECK(dma_alloc_pages_below(&b,2,0x7000) && b.physical!=first && b.physical!=second);
    CHECK(dma_release(&b) && pmm_free_page(second) && pmm_free_count()==before);
    CHECK(dma_alloc_pages_below(&a,1,UINT64_C(0x100000000)) &&
          a.physical+a.pages*4096<=UINT64_C(0x100000000) && a.device_address==a.physical);
    CHECK(dma_device_publish(&a)); dma_quarantine(&a); dma_quarantine(&a);
    uint64_t quarantined_physical=a.physical;
    CHECK(a.ownership==DMA_OWNERSHIP_QUARANTINED && !dma_release(&a) &&
          pmm_free_page(quarantined_physical) && pmm_free_count()==before-1 &&
          dma_quarantined_pages()==1 && dma_live_pages()==1 &&
          dma_pinned_pages()==1 && pmm_free_count()==before-1);

    uint64_t sg_phys[2]={pmm_alloc_page(),pmm_alloc_page()};
    CHECK(sg_phys[0] && sg_phys[1]);
    struct dma_sg_entry entries[2]={{.physical_address=sg_phys[0]},{.physical_address=sg_phys[1]}};
    struct dma_sg_list sg={.entries=entries,.capacity=2};
    CHECK(dma_sg_pin_pages(&sg,2,UINT64_C(0x100000000)) &&
          sg.count==2 && entries[0].device_address==sg_phys[0] && entries[1].device_address==sg_phys[1]);
    CHECK(pmm_free_page(sg_phys[0]) && pmm_free_count()==before-3 && dma_pinned_pages()==3);
    struct dma_sg_list stale_sg=sg;
    CHECK(dma_sg_device_publish(&sg) && !dma_sg_unpin(&sg));
    CHECK(dma_sg_device_complete(&sg) && dma_sg_unpin(&sg) && !dma_sg_unpin(&stale_sg));
    CHECK(!pmm_free_page(sg_phys[0]) && pmm_free_page(sg_phys[1]) && dma_pinned_pages()==1);

    uint64_t uncertain_page=pmm_alloc_page(); CHECK(uncertain_page);
    struct dma_sg_entry uncertain_entry={.physical_address=uncertain_page};
    struct dma_sg_list uncertain={.entries=&uncertain_entry,.capacity=1};
    CHECK(!dma_sg_pin_pages(&uncertain,1,uncertain_page)); /* exclusive address ceiling */
    CHECK(dma_sg_pin_pages(&uncertain,1,UINT64_MAX) && dma_sg_device_publish(&uncertain));
    dma_sg_quarantine(&uncertain);
    CHECK(uncertain.ownership==DMA_OWNERSHIP_QUARANTINED && !dma_sg_unpin(&uncertain) &&
          pmm_free_page(uncertain_page) && pmm_free_count()==before-2 &&
          dma_quarantined_pages()==2 && dma_pinned_pages()==2);
    uint64_t mutated_page=pmm_alloc_page();
    struct dma_sg_entry mutated_entry={.physical_address=mutated_page};
    struct dma_sg_list mutated={.entries=&mutated_entry,.capacity=1};
    CHECK(mutated_page && dma_sg_pin_pages(&mutated,1,UINT64_MAX) && dma_sg_device_publish(&mutated));
    mutated_entry.device_address+=PAGE_SIZE;
    CHECK(!dma_sg_device_complete(&mutated) && mutated.ownership==DMA_OWNERSHIP_QUARANTINED &&
          !dma_sg_unpin(&mutated) && pmm_free_page(mutated_page) && pmm_free_count()==before-3 &&
          dma_quarantined_pages()==3 && dma_pinned_pages()==3);
    return 0;
}
