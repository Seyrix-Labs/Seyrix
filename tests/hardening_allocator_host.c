/* A sparse physical inventory with free RAM on both sides of 4 GiB. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/memory/pmm.c"
#include "../kernel/drivers/usb/xhci.c"
struct boot_info boot_info;
static unsigned char available_bits[131080],used_bits[131080],low_page[4096];
static bool host_if=true;
static unsigned int guards;
irq_state arch_irq_save(void) {irq_state f=host_if?512:0;host_if=false;++guards;return f;}
void arch_irq_restore(irq_state f) {host_if=(f&512)!=0;}
_Noreturn void kernel_panic(const char *s) {fprintf(stderr,"panic:%s\n",s);abort();}
#define CHECK(x) do{if(!(x)){fprintf(stderr,"hardening_allocator_host:%d\n",__LINE__);return 1;}}while(0)
int main(void)
{
    eligible=available_bits;allocated=used_bits;frame_count=1048584;free_frames=2;next_frame=1048576;
    bit_set(eligible,1,true);bit_set(eligible,1048576,true);
    boot_info.hhdm=(uint64_t)(uintptr_t)low_page-PAGE_SIZE;
    struct xhci_controller c={0};memset(low_page,0xa5,sizeof(low_page));
    CHECK(xhci_dma_page(&c)==PAGE_SIZE && c.page_count==1 && host_if);
    for(unsigned int i=0;i<4096;++i)CHECK(!low_page[i]);
    CHECK(pmm_free_count()==1 && pmm_alloc_pages_below(1,UINT64_C(0x100000000))==0 && host_if);
    CHECK(pmm_alloc_page()==UINT64_C(0x100000000) && host_if);
    CHECK(!pmm_alloc_page() && host_if && !pmm_free_page(3) && host_if);
    CHECK(pmm_free_page(UINT64_C(0x100000000)) && pmm_free_page(PAGE_SIZE) && pmm_free_count()==2 && host_if);
    host_if=false;CHECK(pmm_alloc_pages_below(1,8192)==PAGE_SIZE && !host_if);CHECK(pmm_free_page(PAGE_SIZE) && !host_if);
    CHECK(!pmm_alloc_pages_below(0,UINT64_MAX) && !host_if && guards>10);
    puts("PASS: production PMM irqsave/restoration and xHCI DMA32 chooses low RAM despite high next cursor.");return 0;
}
