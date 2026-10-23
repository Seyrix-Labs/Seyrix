#include <seyrix/pci.h>
#include <seyrix/sync.h>
#include <seyrix/vmm.h>
#include <seyrix/arch.h>
#include <seyrix/boot.h>
#include <seyrix/log.h>
#define CONFIG_VA UINT64_C(0xffffffffac000000)
#define CONFIG_PAGES 511u
#define SCRATCH_VA (CONFIG_VA+UINT64_C(0x1ff000))
static uint64_t pages[CONFIG_PAGES];
static unsigned int page_count;
static uint64_t scratch_page;
static bool exhausted;
#if defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
static uint64_t diagnostic_config_write_attempts;
static uint64_t diagnostic_bar_probe_attempts;
uint64_t pci_diagnostic_config_write_attempts(void) { return diagnostic_config_write_attempts; }
uint64_t pci_diagnostic_bar_probe_attempts(void) { return diagnostic_bar_probe_attempts; }
void pci_diagnostic_note_bar_probe_attempt(void) { ++diagnostic_bar_probe_attempts; }
#endif
static uint32_t port_read(uint16_t port, unsigned int width)
{
    uint32_t value;
    if (width == 1) { uint8_t v; __asm__ volatile("inb %1,%0":"=a"(v):"Nd"(port):"memory"); value=v; }
    else if (width == 2) { uint16_t v; __asm__ volatile("inw %1,%0":"=a"(v):"Nd"(port):"memory"); value=v; }
    else { __asm__ volatile("inl %1,%0":"=a"(value):"Nd"(port):"memory"); }
    return value;
}
static void port_write(uint16_t port, unsigned int width, uint32_t value)
{
    if (width == 1) { __asm__ volatile("outb %0,%1"::"a"((uint8_t)value),"Nd"(port):"memory"); }
    else if (width == 2) { __asm__ volatile("outw %0,%1"::"a"((uint16_t)value),"Nd"(port):"memory"); }
    else { __asm__ volatile("outl %0,%1"::"a"(value),"Nd"(port):"memory"); }
}
static bool valid(struct pci_device d, unsigned int offset, unsigned int width, unsigned int limit)
{
    return d.device <= 31 && d.function <= 7 && (width==1 || width==2 || width==4) &&
        offset < limit && width <= limit-offset && !(offset & (width-1));
}
bool pci_ecam_address(const struct acpi_ecam *r, struct pci_device d,
                      unsigned int offset, unsigned int width, uint64_t *physical)
{
    if (!r || !physical || !valid(d,offset,width,4096) || r->segment != d.segment ||
        r->first_bus > r->last_bus || d.bus < r->first_bus || d.bus > r->last_bus ||
        !r->base || (r->base & 0xfffff)) { return false; }
    uint64_t limit=UINT64_C(0x0010000000000000);
    uint64_t span=((uint64_t)r->last_bus+1)<<20;
    if (r->base > limit-span) { return false; }
    /* MCFG firmware base addresses bus zero. Normalize to allocation start. */
    uint64_t base=r->base+((uint64_t)r->first_bus<<20);
    uint64_t delta=((uint64_t)(d.bus-r->first_bus)<<20) |
        ((uint64_t)d.device<<15) | ((uint64_t)d.function<<12) | offset;
    *physical=base+delta; return true;
}
static const struct acpi_ecam *allocation(struct pci_device d)
{
#if !SEYRIX_PCI_LEGACY
    const struct acpi_platform *p=acpi_get_platform();
    if (p) { for (unsigned int i=0;i<p->ecam_count;++i) {
        const struct acpi_ecam *r=&p->ecam[i]; uint64_t physical;
        if (pci_ecam_address(r,d,0,4,&physical)) {
            unsigned int bits=arch_physical_address_bits();
            uint64_t span=((uint64_t)r->last_bus+1)<<20;
            if (bits<20 || bits>52 || span>(UINT64_C(1)<<bits) || r->base>(UINT64_C(1)<<bits)-span) { continue; }
            uint64_t first=r->base+((uint64_t)r->first_bus<<20),end=r->base+(((uint64_t)r->last_bus+1)<<20);
            bool safe=true;
            for (uint64_t j=0;j<boot_info.count;++j) {
                const struct memory_region *m=&boot_info.regions[j];
                if (m->base<end && first<m->base+m->length && m->type!=MEMORY_RESERVED) { safe=false; break; }
            }
            if (safe) { return r; }
        }
    } }
#else
    (void)d;
#endif
    return 0;
}
enum pci_backend pci_config_backend(struct pci_device d)
{
    if (d.device>31 || d.function>7) { return PCI_CONFIG_NONE; }
    return allocation(d) ? PCI_CONFIG_ECAM : (d.segment ? PCI_CONFIG_NONE : PCI_CONFIG_LEGACY);
}
static bool access(struct pci_device d, unsigned int offset, unsigned int width,
                   uint32_t *value, bool write, bool legacy)
{
    if (!value || !valid(d,offset,width,4096)) { return false; }
#if defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
    /* The ownership image is read-only by construction. Reject every PCI
     * configuration write before it can reach ECAM or mechanism #1. */
    if (write) { ++diagnostic_config_write_attempts; return false; }
#endif
#if SEYRIX_PHASE6B2
    if (d.segment==0xfffe) {
        extern bool pci_fixture_access(unsigned int,unsigned int,uint32_t *,bool);
        return pci_fixture_access(offset,width,value,write);
    }
#endif
    irq_state flags=arch_irq_save(); bool ok=false;
    const struct acpi_ecam *r=legacy ? 0 : allocation(d);
    if (r) {
        uint64_t physical;
        if (pci_ecam_address(r,d,offset,width,&physical) &&
            physical < (UINT64_C(1)<<arch_physical_address_bits())) {
            uint64_t page=physical & ~UINT64_C(4095); unsigned int i;
            for (i=0;i<page_count && pages[i]!=page;++i) { }
            bool cached=i<page_count;
            uint64_t va=cached ? CONFIG_VA+i*4096u : SCRATCH_VA;
            if (!cached && scratch_page!=page) {
                if (irq_in_dispatch()) { arch_irq_restore(flags); return false; }
                if (scratch_page && !vmm_unmap_page(SCRATCH_VA)) { arch_irq_restore(flags); return false; }
                scratch_page=0;
                if (vmm_map_device_page(SCRATCH_VA,page)) { scratch_page=page; }
            }
            if (cached || scratch_page==page) {
                volatile uint8_t *p=(volatile uint8_t *)(va+(physical & 4095));
                if (width==1) { if (write) { *p=(uint8_t)*value; } else { *value=*p; } }
                else if (width==2) { if (write) { *(volatile uint16_t *)p=(uint16_t)*value; } else { *value=*(volatile uint16_t *)p; } }
                else { if (write) { *(volatile uint32_t *)p=*value; } else { *value=*(volatile uint32_t *)p; } }
                ok=true;
                if (!cached && !write && offset==0 && width>=2 && (*value & 65535)!=65535) {
                    if (page_count==CONFIG_PAGES || irq_in_dispatch() ||
                        !vmm_map_device_page(CONFIG_VA+page_count*4096u,page)) {
                        ok=false;
                        if (!exhausted) { log_text("PCI config: retained-page capacity/mapping unavailable.\n"); exhausted=true; }
                    } else { pages[page_count++]=page; }
                }
            }
        }
    } else if (!d.segment && valid(d,offset,width,256)) {
        port_write(0xcf8,4,UINT32_C(0x80000000) | (uint32_t)d.bus<<16 |
                   (uint32_t)d.device<<11 | (uint32_t)d.function<<8 | (offset & 0xfc));
        uint16_t port=(uint16_t)(0xcfc+(offset & 3));
        if (write) { port_write(port,width,*value); } else { *value=port_read(port,width); }
        ok=true;
    }
    arch_irq_restore(flags); return ok;
}
bool pci_legacy_read32(struct pci_device d,unsigned int o,uint32_t *v) { return access(d,o,4,v,false,true); }
#define READ(bits) bool pci_config_read##bits(struct pci_device d,unsigned int o,uint##bits##_t *v) { uint32_t x; if (!v || !access(d,o,bits/8,&x,false,false)) { return false; } *v=(uint##bits##_t)x; return true; }
#define WRITE(bits) bool pci_config_write##bits(struct pci_device d,unsigned int o,uint##bits##_t v) { uint32_t x=v; return access(d,o,bits/8,&x,true,false); }
READ(8)
READ(16)
READ(32)
WRITE(8)
WRITE(16)
WRITE(32)
uint32_t pci_read(struct pci_device d,uint8_t o) { uint32_t v=UINT32_MAX; (void)pci_config_read32(d,o,&v); return v; }
void pci_write(struct pci_device d,uint8_t o,uint32_t v) { (void)pci_config_write32(d,o,v); }
uint64_t pci_config_mapping_count(void) { return page_count+(scratch_page!=0); }
void pci_config_init(void)
{
    const struct acpi_platform *p=acpi_get_platform();
    if (p && p->ecam_count) {
        struct pci_device d={.segment=p->ecam[0].segment,.bus=p->ecam[0].first_bus};
        uint32_t value; (void)pci_config_read32(d,0,&value);
    }
}






