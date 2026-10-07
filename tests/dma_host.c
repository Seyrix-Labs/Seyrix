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
    struct dma_region a={0},b={0};
    CHECK(!dma_alloc_pages(&a,0) && !dma_alloc_pages(&a,257));
    CHECK(!dma_alloc_pages_below(&a,2,0x3000) && pmm_free_count()==before);
    CHECK(dma_alloc_pages_below(&a,3,0x6000) && a.physical==0x2000 && a.pages==3);
    CHECK(pmm_free_count()==before-3 && dma_live_pages()==3);
    CHECK(!dma_alloc_pages(&a,1));
    uint8_t *p=a.address;
    for (unsigned int i=0;i<3*4096;++i) { CHECK(!p[i]); p[i]=0xaa; }
    CHECK(dma_release(&a) && !dma_release(&a) && pmm_free_count()==before);
    CHECK(dma_alloc_pages_below(&a,3,0x6000)); p=a.address;
    for (unsigned int i=0;i<3*4096;++i) { CHECK(!p[i]); }
    CHECK(dma_release(&a));
    uint64_t first=pmm_alloc_page(),second=pmm_alloc_page(); CHECK(first && second);
    CHECK(pmm_free_page(first));
    CHECK(dma_alloc_pages_below(&b,2,0x7000) && b.physical!=first && b.physical!=second);
    CHECK(dma_release(&b) && pmm_free_page(second) && pmm_free_count()==before);
    CHECK(dma_alloc_pages_below(&a,1,UINT64_C(0x100000000)) && a.physical+a.pages*4096<=UINT64_C(0x100000000));
    dma_quarantine(&a); dma_quarantine(&a);
    CHECK(!dma_release(&a) && dma_quarantined_pages()==1 && dma_live_pages()==1 && pmm_free_count()==before-1);
    return 0;
}
