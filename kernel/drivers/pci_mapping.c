#include <seyrix/pci_mapping.h>
#include <seyrix/boot.h>
#include <seyrix/arch.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>

#define PCI_MAPPING_CLAIMS 128u
#define PCI_BORROW_HANDLES 128u
#define PCI_PAGE_SIZE UINT64_C(4096)
#define PCI_PAGE_MASK (PCI_PAGE_SIZE-1)

struct pci_mapping_claim {
    uint64_t physical_base, virtual_base, pages;
    uint32_t generation;
    uint16_t segment;
    uint8_t bus, device, function, bar_index;
    uint16_t borrowers;
    bool active, quarantined;
};

struct pci_borrow_handle {
    uint32_t generation, claim_generation;
    uint16_t claim_slot;
    bool active;
};

static struct pci_mapping_claim claims[PCI_MAPPING_CLAIMS];
static struct pci_borrow_handle borrow_handles[PCI_BORROW_HANDLES];
static uint64_t active_pages;

static bool overlaps(uint64_t a, uint64_t a_length, uint64_t b, uint64_t b_length)
{
    return a < b + b_length && b < a + a_length;
}

bool pci_map_bar(struct pci_device device, unsigned int index, const struct pci_bar *bar,
                 uint64_t offset, uint64_t length, uint64_t va, struct pci_mapping *out)
{
    if (!out || out->active) { return false; }
    *out=(struct pci_mapping){0};
    if (!bar || index>=6 || pci_resource_probe_quarantined(device) || bar->upper_half || !device.bars[index].assigned ||
        device.bars[index].upper_half || device.bars[index].base!=bar->base ||
        device.bars[index].wide!=bar->wide || device.bars[index].io!=bar->io ||
        device.bars[index].prefetchable!=bar->prefetchable ||
        !bar->assigned || !bar->size_known || bar->io || !bar->base ||
        !bar->size || bar->size>UINT64_MAX-bar->base || !length ||
        offset>bar->size || length>bar->size-offset || (va & PCI_PAGE_MASK) ||
        irq_in_dispatch()) { return false; }

    uint64_t start=bar->base+offset;
    uint64_t first=start & ~PCI_PAGE_MASK;
    uint64_t in_page=start-first;
    if (length>UINT64_MAX-in_page) { return false; }
    uint64_t span=in_page+length;
    if (span>UINT64_MAX-PCI_PAGE_MASK) { return false; }
    uint64_t mapped_bytes=(span+PCI_PAGE_MASK)&~PCI_PAGE_MASK;
    uint64_t pages=mapped_bytes/PCI_PAGE_SIZE;
    if (!pages || mapped_bytes>UINT64_MAX-first) { return false; }
    uint64_t physical_end=first+mapped_bytes;
    uint64_t bar_end=bar->base+bar->size;
    /* Page-table granularity must not expose bytes outside the BAR resource. */
    if (first<bar->base || physical_end>bar_end) { return false; }

    unsigned int bits=arch_physical_address_bits();
    if (bits<12 || bits>52 || physical_end>(UINT64_C(1)<<bits) ||
        va<UINT64_C(0xffff800000000000) || mapped_bytes>UINT64_MAX-va) { return false; }
    uint64_t virtual_end=va+mapped_bytes;
    if (virtual_end>UINT64_C(0xfffffffffffff000)) { return false; }

    for (uint64_t i=0;i<boot_info.count;++i) {
        const struct memory_region *r=&boot_info.regions[i];
        if (r->length>UINT64_MAX-r->base) { return false; }
        if (r->length && r->type!=MEMORY_RESERVED &&
            overlaps(first,mapped_bytes,r->base,r->length)) { return false; }
    }

    irq_state flags=arch_irq_save();
    unsigned int slot=PCI_MAPPING_CLAIMS, borrowed_slot=PCI_MAPPING_CLAIMS;
    bool virtual_overlap=false;
    for (unsigned int i=0;i<PCI_MAPPING_CLAIMS;++i) {
        if (!claims[i].active) {
            if (slot==PCI_MAPPING_CLAIMS) { slot=i; }
            continue;
        }
        uint64_t claim_bytes=claims[i].pages*PCI_PAGE_SIZE;
        if (overlaps(first,mapped_bytes,claims[i].physical_base,claim_bytes)) {
            if (claims[i].quarantined) { arch_irq_restore(flags); return false; }
            bool same_resource=claims[i].segment==device.segment && claims[i].bus==device.bus &&
                claims[i].device==device.device && claims[i].function==device.function &&
                claims[i].bar_index==index && first>=claims[i].physical_base &&
                physical_end<=claims[i].physical_base+claim_bytes;
            if (!same_resource || borrowed_slot!=PCI_MAPPING_CLAIMS) {
                arch_irq_restore(flags); return false;
            }
            borrowed_slot=i;
        } else if (overlaps(va,mapped_bytes,claims[i].virtual_base,claim_bytes)) {
            virtual_overlap=true;
        }
    }
    if (borrowed_slot!=PCI_MAPPING_CLAIMS) {
        struct pci_mapping_claim *claim=&claims[borrowed_slot];
        unsigned int token_slot=PCI_BORROW_HANDLES;
        for (unsigned int i=0;i<PCI_BORROW_HANDLES;++i) {
            if (!borrow_handles[i].active) { token_slot=i; break; }
        }
        if (claim->borrowers==UINT16_MAX || token_slot==PCI_BORROW_HANDLES) {
            arch_irq_restore(flags); return false;
        }
        struct pci_borrow_handle *token=&borrow_handles[token_slot];
        uint32_t token_generation=token->generation+1u;
        if (!token_generation) { token_generation=1; }
        *token=(struct pci_borrow_handle){
            .generation=token_generation,.claim_generation=claim->generation,
            .claim_slot=(uint16_t)borrowed_slot,.active=true
        };
        ++claim->borrowers;
        *out=(struct pci_mapping){
            .base=claim->virtual_base,.length=length,.pages=0,.table_frames=0,
            .physical_base=claim->physical_base,.mapped_pages=claim->pages,
            .claim_generation=claim->generation,.claim_slot=(uint16_t)borrowed_slot,
            .borrow_generation=token_generation,.borrow_slot=(uint16_t)token_slot,
            .pointer=(volatile uint8_t *)(uintptr_t)(claim->virtual_base+
                (first-claim->physical_base)+in_page),.active=true,.borrowed=true
        };
        arch_irq_restore(flags); return true;
    }
    if (virtual_overlap) { arch_irq_restore(flags); return false; }
    if (slot==PCI_MAPPING_CLAIMS) { arch_irq_restore(flags); return false; }

    uint64_t before=pmm_free_count(), mapped=0;
    for (;mapped<pages;++mapped) {
        if (!vmm_map_device_page(va+mapped*PCI_PAGE_SIZE,first+mapped*PCI_PAGE_SIZE)) {
            uint64_t rollback_failures=0;
            while (mapped) {
                --mapped;
                if (!vmm_unmap_page(va+mapped*PCI_PAGE_SIZE)) { ++rollback_failures; }
            }
            if (rollback_failures) {
                struct pci_mapping_claim *claim=&claims[slot];
                uint32_t generation=claim->generation+1u;
                if (!generation) { generation=1; }
                *claim=(struct pci_mapping_claim){
                    .physical_base=first,.virtual_base=va,.pages=pages,
                    .generation=generation,.segment=device.segment,.bus=device.bus,
                    .device=device.device,.function=device.function,.bar_index=(uint8_t)index,
                    .active=true,.quarantined=true
                };
                /* Count uncertain leaf mappings conservatively; the claim
                 * permanently reserves the entire physical and virtual span. */
                active_pages+=rollback_failures;
            }
            out->table_frames=before-pmm_free_count();
            arch_irq_restore(flags); return false;
        }
    }

    struct pci_mapping_claim *claim=&claims[slot];
    uint32_t generation=claim->generation+1u;
    if (!generation) { generation=1; }
    *claim=(struct pci_mapping_claim){
        .physical_base=first,.virtual_base=va,.pages=pages,
        .generation=generation,.segment=device.segment,.bus=device.bus,
        .device=device.device,.function=device.function,.bar_index=(uint8_t)index,
        .active=true
    };
    active_pages+=pages;
    *out=(struct pci_mapping){
        .base=va,.length=length,.pages=pages,.table_frames=before-pmm_free_count(),
        .physical_base=first,.mapped_pages=pages,.claim_generation=generation,
        .claim_slot=(uint16_t)slot,
        .pointer=(volatile uint8_t *)(uintptr_t)(va+in_page),.active=true
    };
    arch_irq_restore(flags);
    return true;
}

bool pci_unmap_bar(struct pci_mapping *m)
{
    if (!m || !m->active || irq_in_dispatch() || m->claim_slot>=PCI_MAPPING_CLAIMS) { return false; }
    irq_state flags=arch_irq_save();
    struct pci_mapping_claim *claim=&claims[m->claim_slot];
    if (!claim->active || claim->generation!=m->claim_generation ||
        claim->physical_base!=m->physical_base || claim->pages!=m->mapped_pages || claim->quarantined) {
        arch_irq_restore(flags); return false;
    }
    if (m->borrowed) {
        if (m->borrow_slot>=PCI_BORROW_HANDLES) { arch_irq_restore(flags); return false; }
        struct pci_borrow_handle *token=&borrow_handles[m->borrow_slot];
        if (!claim->borrowers || !token->active || token->generation!=m->borrow_generation ||
            token->claim_slot!=m->claim_slot || token->claim_generation!=m->claim_generation) {
            arch_irq_restore(flags); return false;
        }
        --claim->borrowers; m->active=false; m->pointer=0;
        token->active=false;
        arch_irq_restore(flags); return true;
    }
    if (claim->virtual_base!=m->base || !m->pages || m->pages>m->mapped_pages || claim->borrowers) {
        arch_irq_restore(flags); return false;
    }
    while (m->pages) {
        uint64_t index=m->pages-1;
        if (!vmm_unmap_page(m->base+index*PCI_PAGE_SIZE)) {
            arch_irq_restore(flags); return false;
        }
        --m->pages;
        --active_pages;
    }
    claim->active=false;
    m->active=false; m->pointer=0;
    arch_irq_restore(flags);
    return true;
}

uint64_t pci_bar_mapping_pages(void) { return active_pages; }
