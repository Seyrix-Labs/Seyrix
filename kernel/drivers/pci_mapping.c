#include <seyrix/pci_mapping.h>
#include <seyrix/boot.h>
#include <seyrix/arch.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>
static uint64_t active_pages;
bool pci_map_bar(struct pci_device d,unsigned int index,uint64_t offset,
                 uint64_t length,uint64_t va,struct pci_mapping *out)
{
    struct pci_bar bar;
    if (!out || out->active || !length || (va & 4095) || irq_in_dispatch() ||
        !pci_get_bar(d,index,&bar) || bar.io || offset>bar.size || length>bar.size-offset) { return false; }
    uint64_t start=bar.base+offset, first=start & ~UINT64_C(4095);
    if (length>UINT64_MAX-start-4095) { return false; }
    uint64_t end=(start+length+4095)&~UINT64_C(4095);
    unsigned int bits=arch_physical_address_bits();
    if (bits<12 || bits>52 || end>(UINT64_C(1)<<bits)) { return false; }
    if (end-first>UINT64_MAX-va || va<UINT64_C(0xffff800000000000)) { return false; }
    for (uint64_t i=0;i<boot_info.count;++i) {
        const struct memory_region *r=&boot_info.regions[i];
        if (r->base<end && first<r->base+r->length && r->type!=MEMORY_RESERVED) { return false; }
    }
    *out=(struct pci_mapping){0};
    irq_state flags=arch_irq_save(); uint64_t before=pmm_free_count(), pages=0;
    for (uint64_t p=first;p<end;p+=4096) {
        if (!vmm_map_device_page(va+pages*4096,p)) {
            while (pages) { --pages; (void)vmm_unmap_page(va+pages*4096); }
            out->table_frames=before-pmm_free_count();
            arch_irq_restore(flags); return false;
        }
        ++pages;
    }
    active_pages+=pages;
    *out=(struct pci_mapping){.base=va,.length=length,.pages=pages,.table_frames=before-pmm_free_count(),
        .pointer=(volatile uint8_t *)(va+start-first),.active=true};
    arch_irq_restore(flags); return true;
}
bool pci_unmap_bar(struct pci_mapping *m)
{
    if (!m || !m->active || irq_in_dispatch()) { return false; }
    irq_state flags=arch_irq_save();
    while (m->pages) { if (!vmm_unmap_page(m->base+(m->pages-1)*4096)) { arch_irq_restore(flags); return false; } --m->pages; --active_pages; }
    m->active=false; m->pointer=0; arch_irq_restore(flags); return true;
}

uint64_t pci_bar_mapping_pages(void) { return active_pages; }



