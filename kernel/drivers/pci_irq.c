#include <seyrix/pci.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/lapic.h>
#include <seyrix/sync.h>
#include <seyrix/vmm.h>
#include <seyrix/boot.h>
#include <seyrix/pmm.h>
#include <seyrix/pci_routing.h>
#include <seyrix/ioapic.h>
#include <seyrix/log.h>
#define IRQ_HANDLES 32u
#define TABLE_VA UINT64_C(0xffffffffad000000)
struct pci_irq {
    struct pci_device pci;
    struct pci_mmio_range excluded[8];
    unsigned int excluded_count;
    unsigned int vector;
    unsigned int ioapic_chip, ioapic_entry;
    struct pci_intx_route route;
    irq_handler handler;
    void *context;
    bool ioapic;
    bool shared;
    struct pci_mapping table_mapping;
    enum pci_irq_mode mode;
    uint8_t msi, msix;
    volatile uint32_t *table;
    uint64_t mapping_pages, map_base;
    bool active, enabled, owned, published, quarantined, failed;
};
static struct pci_irq handles[IRQ_HANDLES];
static unsigned int used;
static uint64_t architecture_frames;
static bool valid(const struct pci_irq *h)
{
    for (unsigned int i=0;i<used;++i) { if (h==&handles[i]) { return h->active; } }
    return false;
}
static bool control(struct pci_irq *h,uint8_t at,uint16_t clear,uint16_t set)
{
    uint16_t value;
    return pci_config_read16(h->pci,at+2u,&value) &&
        pci_config_write16(h->pci,at+2u,(uint16_t)((value & ~clear)|set));
}
static bool region(struct pci_irq *h,uint32_t locator,uint64_t bytes,
                   struct pci_bar *bar,uint64_t *physical)
{
    if (!bar || !pci_probe_bar_size(h->pci,locator & 7,bar) || bar->io) { return false; }
    uint64_t offset=locator & ~7u;
    return pci_bar_region(bar,locator & 7,offset,bytes,physical);
}
static void unmap(struct pci_irq *h)
{
    if (h->table_mapping.active) { (void)pci_unmap_bar(&h->table_mapping); }
    h->table=0;
}
static bool msix_prepare(struct pci_irq *h,unsigned int index)
{
    uint32_t header=pci_read(h->pci,h->msix);
    unsigned int entries=((header>>16)&0x7ff)+1;
    uint64_t table,pba,bytes=entries*16u,pba_bytes=((entries+63u)/64u)*8u;
    uint32_t table_locator=pci_read(h->pci,(uint8_t)(h->msix+4));
    uint32_t pba_locator=pci_read(h->pci,(uint8_t)(h->msix+8));
    struct pci_bar table_bar,pba_bar;
    if (!region(h,table_locator,bytes,&table_bar,&table) ||
        !region(h,pba_locator,pba_bytes,&pba_bar,&pba) ||
        (table<pba+pba_bytes && pba<table+bytes)) { return false; }
    for (unsigned int i=0;i<h->excluded_count;++i) {
        uint64_t base=h->excluded[i].base,end=base+h->excluded[i].length;
        if ((table<end && base<table+bytes) || (pba<end && base<pba+pba_bytes)) { return false; }
    }
    h->map_base=TABLE_VA+index*UINT64_C(0x10000);
    if (!pci_map_bar(h->pci,table_locator & 7,&table_bar,table_locator & ~7u,bytes,h->map_base,&h->table_mapping)) { return false; }
    h->table=(volatile uint32_t *)h->table_mapping.pointer;
    for (unsigned int i=0;i<entries;++i) { h->table[i*4+3]|=1; }
    for (unsigned int i=0;i<entries;++i) { if (!(h->table[i*4+3]&1)) { unmap(h); return false; } }
    return true;
}
static bool disable(struct pci_irq *h)
{
    bool ok=true; uint16_t value;
    if (h->msix) {
        bool written=control(h,h->msix,0x8000,0x4000);
        ok=written && pci_config_read16(h->pci,h->msix+2u,&value) && (value & 0xc000)==0x4000;
    }
    if (h->msi) {
        bool written=control(h,h->msi,1,0);
        ok=written && pci_config_read16(h->pci,h->msi+2u,&value) && !(value & 1) && ok;
    }
    if (h->table) {
        h->table[3]|=1; __asm__ volatile("sfence":::"memory"); (void)h->table[3];
        ok=(h->table[3] & 1) && ok;
    }
    bool command=pci_config_read16(h->pci,4,&value);
    if (command) { command=pci_config_write16(h->pci,4,(uint16_t)(value|(1u<<10))); }
    ok=command && pci_config_read16(h->pci,4,&value) && (value & (1u<<10)) && ok;
    if (h->owned) { ok=(h->ioapic ? (h->shared ? ioapic_shared_mask(h->route.gsi,h,true) : ioapic_set_mask(h->route.gsi,h,true)) : irq_set_mask(h->vector,h,true)) && ok; }
    h->enabled=false; h->failed=!ok; return ok;
}
static bool same(struct pci_device a,struct pci_device b)
{
    return a.segment==b.segment && a.bus==b.bus && a.device==b.device && a.function==b.function;
}
static bool intx_claim(void *context)
{
    struct pci_irq *h=context; uint16_t status;
    /* PCI Status.Interrupt Status describes this function's asserted INTx.
     * Reading status has no W1C side effects. Never invoke inactive owners. */
    if (!h->enabled || !pci_config_read16(h->pci,6,&status) || !(status & 8)) { return false; }
    h->handler(h->context); return true;
}
bool pci_request_interrupt_ex(struct pci_device d,irq_handler handler,void *context,
                           unsigned int allowed,const struct pci_mmio_range *excluded,unsigned int count,struct pci_irq **out)
{
    if (out) { *out=0; }
    if (count>8 || (count && !excluded)) { return false; }
    for (unsigned int i=0;i<count;++i) { if (excluded[i].length>UINT64_MAX-excluded[i].base) { return false; } }
    if (!out || !handler || !allowed || (allowed & ~7u) || used==IRQ_HANDLES || irq_in_dispatch()) { return false; }
    *out=0; irq_state flags=arch_irq_save();
    for (unsigned int i=0;i<used;++i) { if (handles[i].active && same(handles[i].pci,d)) { arch_irq_restore(flags); return false; } }
    struct pci_irq *h=&handles[used]; *h=(struct pci_irq){.pci=d};
    h->handler=handler; h->context=context;
    h->excluded_count=count;
    for (unsigned int i=0;i<count;++i) { h->excluded[i]=excluded[i]; }
    uint64_t before=pmm_free_count();
    if (!pci_probe_capabilities(d,&h->msi,&h->msix)) { arch_irq_restore(flags); return false; }
    if (!disable(h)) { arch_irq_restore(flags); return false; }
    bool apic=(h->msi || h->msix) && lapic_init();
    bool table=apic && (allowed & PCI_IRQ_MSIX) && h->msix && msix_prepare(h,used);
    bool msi=apic && (allowed & PCI_IRQ_MSI) && h->msi;
    if ((table || msi) && irq_allocate_message(h,handler,context,&h->vector)) {
        h->owned=true; uint32_t address=lapic_msi_address();
        if (table) {
            h->table[0]=address; h->table[1]=0; h->table[2]=h->vector;
            __asm__ volatile("sfence":::"memory"); (void)h->table[2];
            table=h->table[0]==address && !h->table[1] && h->table[2]==h->vector && (h->table[3]&1);
            if (table) { control(h,h->msix,0,0xc000); table=(pci_read(d,h->msix)&(3u<<30))==(3u<<30); }
            if (table) { h->mode=PCI_IRQ_MSIX; }
            else { bool stopped=disable(h); unmap(h); if (!stopped) { msi=false; } }
        }
        if (!table && msi) {
            uint32_t header=pci_read(d,h->msi); bool wide=(header&(1u<<23))!=0;
            unsigned int data=h->msi+(wide ? 12u : 8u);
            bool ok=pci_config_write32(d,h->msi+4u,address);
            if (wide) { ok=pci_config_write32(d,h->msi+8u,0) && ok; }
            ok=pci_config_write16(d,data,(uint16_t)h->vector) && ok;
            if (header&(1u<<24)) {
                unsigned int mask_offset=h->msi+(wide ? 16u : 12u),messages=1u<<((header>>17)&7);
                uint32_t mask,valid_mask=messages==32 ? UINT32_MAX : ((1u<<messages)-1);
                ok=pci_config_read32(d,mask_offset,&mask) && ok;
                if (ok) { ok=pci_config_write32(d,mask_offset,mask|valid_mask); }
            }
            control(h,h->msi,0x71,0);
            uint16_t actual;
            if (ok && pci_read(d,(uint8_t)(h->msi+4))==address &&
                (!wide || !pci_read(d,(uint8_t)(h->msi+8))) &&
                pci_config_read16(d,data,&actual) && actual==h->vector &&
                !(pci_read(d,h->msi)&((7u<<20)|(1u<<16)))) { h->mode=PCI_IRQ_MSI; }
        }
        if (!h->mode && !h->quarantined) {
            bool stopped=disable(h);
            if (!stopped || !irq_release_vector(h->vector,h)) {
                /* Unexpected pending delivery cannot be safely recycled. */
                (void)irq_remove(h->vector,h); h->quarantined=true;
                ++used;
            }
            h->owned=false;
        }
    }
    if (!h->mode && !h->quarantined) {
        unmap(h); uint8_t pin;
        bool possible=(allowed&PCI_IRQ_INTX) && pci_config_read8(d,0x3d,&pin) && pin>=1 && pin<=4 && pci_resolve_intx(d,pin,&h->route);
        h->shared=possible && h->route.level && h->route.shared;
        bool routed=possible && ioapic_init() && (h->shared ? ioapic_request_shared(h->route.gsi,h->route.low,h->route.level,h,intx_claim,h,&h->vector) : ioapic_request(h->route.gsi,h->route.low,h->route.level,h,handler,context,&h->vector));
        if (routed) {
            unsigned int chips; const struct ioapic_info *info=ioapic_get_info(&chips);
            (void)ioapic_find_gsi(info,chips,h->route.gsi,&h->ioapic_chip,&h->ioapic_entry);
            h->mode=PCI_IRQ_INTX; h->owned=true; h->ioapic=true;
            log_hex("PCI INTx segment: ",d.segment); log_hex("PCI INTx bus: ",d.bus); log_hex("PCI INTx device/function: ",d.device*8u+d.function);
            log_hex("PCI INTx pin: ",pin); log_text("PCI INTx ACPI root: "); log_text(acpi_routing_path(h->route.root)); log_text("\nPCI INTx _PRT scope: "); log_text(acpi_routing_path(h->route.scope));
            log_text("\nPCI INTx source: "); log_text(h->route.source==UINT16_MAX ? "direct GSI" : acpi_routing_path(h->route.source)); log_text("\n");
            log_hex("PCI INTx GSI: ",h->route.gsi); log_hex("PCI INTx vector: ",h->vector);
            log_hex("PCI INTx level: ",h->route.level); log_hex("PCI INTx active low: ",h->route.low); log_text("PCI INTx IOAPIC routed\n");
        }
    }
    h->mapping_pages=before-pmm_free_count(); architecture_frames+=h->mapping_pages;
    if (h->mode) { h->active=true; ++used; *out=h; }
    arch_irq_restore(flags); return h->active;
}
bool pci_interrupt_disable(struct pci_irq *h)
{
    if (!valid(h) || irq_in_dispatch()) { return false; }
    irq_state flags=arch_irq_save(); bool ok=disable(h); arch_irq_restore(flags); return ok;
}
bool pci_interrupt_enable(struct pci_irq *h)
{
    if (!valid(h) || h->enabled || h->failed || irq_in_dispatch()) { return false; }
    irq_state flags=arch_irq_save(); bool ok=h->ioapic ? (h->shared ? ioapic_shared_mask(h->route.gsi,h,false) : ioapic_set_mask(h->route.gsi,h,false)) : irq_set_mask(h->vector,h,false);
    if (ok && h->mode==PCI_IRQ_MSIX) {
        h->table[3]&=~1u; __asm__ volatile("sfence":::"memory"); (void)h->table[3];
        control(h,h->msix,0x4000,0); ok=(pci_read(h->pci,h->msix)&(3u<<30))==(1u<<31);
    } else if (ok && h->mode==PCI_IRQ_MSI) {
        uint32_t header=pci_read(h->pci,h->msi);
        if (header&(1u<<24)) {
            unsigned int offset=h->msi+((header&(1u<<23)) ? 16u : 12u); uint32_t mask;
            ok=pci_config_read32(h->pci,offset,&mask) && pci_config_write32(h->pci,offset,mask & ~1u);
        }
        control(h,h->msi,0,1); ok=ok && (pci_read(h->pci,h->msi)&(1u<<16));
    } else if (ok) {
        uint16_t command;
        ok=pci_config_read16(h->pci,4,&command) && pci_config_write16(h->pci,4,(uint16_t)(command & ~(1u<<10))) &&
            pci_config_read16(h->pci,4,&command) && !(command & (1u<<10));
    }
    if (ok) { h->enabled=true; h->published=true; } else { disable(h); }
    arch_irq_restore(flags); return ok;
}
bool pci_release_interrupt(struct pci_irq *h)
{
    if (!valid(h) || irq_in_dispatch()) { return false; }
    irq_state flags=arch_irq_save();
    if (!disable(h)) { arch_irq_restore(flags); return false; }
    bool ok=h->ioapic ? (h->shared ? ioapic_shared_release(h->route.gsi,h) : ioapic_release(h->route.gsi,h)) : h->mode!=PCI_IRQ_INTX && irq_release_vector(h->vector,h);
    if (!ok && !h->ioapic) { ok=irq_remove(h->vector,h); h->quarantined=ok && h->mode!=PCI_IRQ_INTX; }
    if (ok && h->ioapic) {
        struct ioapic_shared_stats remaining;
        h->quarantined=h->published && (!h->shared || !ioapic_shared_accounting(h->route.gsi,&remaining));
    }
    if (ok) { unmap(h); h->active=false; h->owned=false; }
    arch_irq_restore(flags); return ok;
}
unsigned int pci_interrupt_vector(const struct pci_irq *h) { return valid(h) ? h->vector : UINT32_MAX; }
enum pci_irq_mode pci_interrupt_mode(const struct pci_irq *h) { return valid(h) ? h->mode : 0; }
uint64_t pci_interrupt_mapping_pages(const struct pci_irq *h) { return valid(h) ? h->mapping_pages : 0; }


void pci_interrupt_accounting(struct pci_irq_accounting *out)
{
    if (!out) { return; } *out=(struct pci_irq_accounting){.architecture_frames=architecture_frames};
    for (unsigned int i=0;i<used;++i) {
        if (handles[i].active) { ++out->live; out->table_pages+=handles[i].table_mapping.pages; }
        else { ++out->released; }
        if (handles[i].quarantined) { ++out->quarantined; }
    }
}

bool pci_request_interrupt(struct pci_device d,irq_handler handler,void *context,unsigned int allowed,struct pci_irq **out)
{
    return pci_request_interrupt_ex(d,handler,context,allowed,0,0,out);
}
bool pci_interrupt_quiesce(struct pci_device d)
{
    if (irq_in_dispatch()) { return false; }
    irq_state flags=arch_irq_save();
    for (unsigned int i=0;i<used;++i) { if (handles[i].active && same(handles[i].pci,d)) { arch_irq_restore(flags); return false; } }
    struct pci_irq temporary={.pci=d};
    bool ok=pci_probe_capabilities(d,&temporary.msi,&temporary.msix);
    if (ok) { ok=disable(&temporary); }
    arch_irq_restore(flags); return ok;
}
bool pci_interrupt_route(const struct pci_irq *h,struct pci_irq_route_info *out)
{
    if (!valid(h) || !out) { return false; }
    *out=(struct pci_irq_route_info){.device=h->pci,.vector=h->vector,.ioapic=h->ioapic};
    if (!h->ioapic) { return true; }
    out->gsi=h->route.gsi; out->source_index=h->route.source_index; out->pin=h->route.pin;
    out->acpi_root=h->route.root; out->acpi_scope=h->route.scope; out->acpi_source=h->route.source;
    out->low=h->route.low; out->level=h->route.level; out->shared=h->shared;
    out->ioapic_chip=h->ioapic_chip; out->ioapic_entry=h->ioapic_entry; return true;
}
void pci_interrupt_diagnostics(const struct pci_irq *h)
{
    if (!valid(h) || !h->ioapic) { return; }
    struct pci_irq_route_info route;
    if (pci_interrupt_route(h,&route)) { log_hex("Phase6B3 IOAPIC chip: ",route.ioapic_chip); log_hex("Phase6B3 IOAPIC entry: ",route.ioapic_entry); }
    struct ioapic_shared_stats s;
    if (h->shared && ioapic_shared_accounting(h->route.gsi,&s)) {
        log_hex("Phase6B3 INTx total: ",s.total); log_hex("Phase6B3 INTx claimed: ",s.claimed); log_hex("Phase6B3 INTx unclaimed: ",s.unclaimed);
        log_hex("Phase6B3 INTx EOI: ",s.eois); log_hex("Phase6B3 INTx handlers: ",s.handlers); log_hex("Phase6B3 INTx storm masked: ",s.storm_masked);
    }
}





