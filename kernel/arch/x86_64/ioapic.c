#include <seyrix/ioapic.h>
#include <seyrix/lapic.h>
#include <seyrix/vmm.h>
#include <seyrix/boot.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#define IOAPIC_VA UINT64_C(0xffffffffa8900000)
static struct ioapic_info chips[ACPI_MAX_IOAPICS];
static unsigned int chip_count;
static bool ready, quarantined;
static struct { const void *owner; unsigned int vector; bool published; } routes[ACPI_MAX_IOAPICS][IOAPIC_MAX_ENTRIES];
static uint64_t window(unsigned int chip)
{
    return IOAPIC_VA+(uint64_t)chip*4096+(chips[chip].address & 4095);
}
static uint32_t read_reg(unsigned int chip, unsigned int reg)
{
    *(volatile uint32_t *)window(chip) = reg;
    return *(volatile uint32_t *)(window(chip)+16);
}
static void write_reg(unsigned int chip, unsigned int reg, uint32_t value)
{
    *(volatile uint32_t *)window(chip) = reg;
    *(volatile uint32_t *)(window(chip)+16) = value;
    (void)read_reg(chip,reg);
}
bool ioapic_init(void)
{
    irq_state flags = arch_irq_save();
    if (ready) { arch_irq_restore(flags); return true; }
    if (quarantined || irq_in_dispatch()) { arch_irq_restore(flags); return false; }
    const struct acpi_platform *p = acpi_get_platform();
    if (!p || !p->has_madt || !p->ioapic_count || !lapic_init() || lapic_id() > 255) { arch_irq_restore(flags); return false; }
    unsigned int mapped = 0; bool ok = true;
    for (unsigned int i = 0; i < p->ioapic_count; ++i) {
        chips[i].address = p->ioapics[i].address; chips[i].gsi_base = p->ioapics[i].gsi_base; chips[i].id = p->ioapics[i].id;
        uint64_t physical = chips[i].address & ~UINT64_C(4095);
        if (physical == (p->lapic_address & ~UINT64_C(4095))) { ok = false; }
        for (uint64_t j = 0; j < boot_info.count; ++j) {
            const struct memory_region *r = &boot_info.regions[j];
            if (r->base < physical+4096 && physical < r->base+r->length && r->type != MEMORY_RESERVED) { ok = false; }
        }
        if (!ok || !vmm_map_device_page(IOAPIC_VA+(uint64_t)i*4096,physical)) { ok = false; break; }
        ++mapped;
        chips[i].version = read_reg(i,1); chips[i].entries = ((chips[i].version >> 16) & 255)+1;
        if ((chips[i].version & 255) < 0x10 || chips[i].version == UINT32_MAX) { ok = false; break; }
    }
    if (ok) { ok = ioapic_ranges_valid(chips,p->ioapic_count); }
    if (ok) {
        for (unsigned int irq = 0; irq < 16; ++irq) {
            unsigned int chip, entry;
            if (p->isa[irq].present && !ioapic_find_gsi(chips,p->ioapic_count,p->isa[irq].gsi,&chip,&entry)) { ok = false; break; }
        }
    }
    if (!ok) {
        for (unsigned int i = 0; i < mapped; ++i) { (void)vmm_unmap_page(IOAPIC_VA+(uint64_t)i*4096); }
        arch_irq_restore(flags); return false;
    }
    chip_count = p->ioapic_count;
    /* Validate the complete topology before touching any redirection register. */
    for (unsigned int i = 0; i < chip_count; ++i) {
        for (unsigned int entry = 0; entry < chips[i].entries; ++entry) {
            unsigned int reg = 0x10+entry*2;
            write_reg(i,reg,read_reg(i,reg) | (1u << 16));
            if (!(read_reg(i,reg) & (1u << 16))) { ok = false; }
        }
        log_hex("IOAPIC id: ",chips[i].id); log_hex("IOAPIC physical: ",chips[i].address);
        log_hex("IOAPIC version: ",chips[i].version); log_hex("IOAPIC GSI base: ",chips[i].gsi_base);
        log_hex("IOAPIC entries: ",chips[i].entries);
    }
    /* On mask verification failure retain mappings and masked hardware; never
     * advertise a usable backend or release partially configured ownership. */
    ready = ok; quarantined = !ok; arch_irq_restore(flags); return ready;
}
const struct ioapic_info *ioapic_get_info(unsigned int *count)
{
    if (!count) { return 0; } *count = ready ? chip_count : 0; return ready ? chips : 0;
}
bool ioapic_request(uint32_t gsi, bool low, bool level, const void *owner, irq_handler handler, void *context, unsigned int *vector)
{
    irq_state flags = arch_irq_save(); unsigned int chip, entry;
    bool ok = ready && !irq_in_dispatch() && owner && handler && vector && ioapic_find_gsi(chips,chip_count,gsi,&chip,&entry);
    if (!ok || routes[chip][entry].owner || (read_reg(chip,0x10+entry*2) & ((1u << 12) | (1u << 14)))) {
        arch_irq_restore(flags); return false;
    }
    unsigned int allocated;
    if (!irq_allocate_vector(owner,handler,context,&allocated)) { arch_irq_restore(flags); return false; }
    unsigned int reg = 0x10+entry*2;
    uint32_t value = allocated | (1u << 16) | (low ? 1u << 13 : 0) | (level ? 1u << 15 : 0);
    write_reg(chip,reg,read_reg(chip,reg) | (1u << 16));
    write_reg(chip,reg+1,lapic_id() << 24); write_reg(chip,reg,value);
    if ((read_reg(chip,reg) & ~((1u << 12) | (1u << 14))) != value || read_reg(chip,reg+1) != lapic_id() << 24) {
        write_reg(chip,reg,1u << 16); (void)irq_release_vector(allocated,owner); arch_irq_restore(flags); return false;
    }
    routes[chip][entry].owner = owner; routes[chip][entry].vector = allocated;
    routes[chip][entry].published = false; *vector = allocated;
    arch_irq_restore(flags); return true;
}
bool ioapic_request_isa(unsigned int irq, const void *owner, irq_handler handler, void *context, unsigned int *vector)
{
    const struct acpi_platform *p = acpi_get_platform();
    if (!p || irq >= 16) { return false; }
    const struct acpi_override *iso = &p->isa[irq];
    return ioapic_request(iso->present ? iso->gsi : irq,iso->present && iso->active_low,
        iso->present && iso->level,owner,handler,context,vector);
}
bool ioapic_set_mask(uint32_t gsi, const void *owner, bool masked)
{
    irq_state flags = arch_irq_save(); unsigned int chip, entry;
    bool ok = ready && !irq_in_dispatch() && owner && ioapic_find_gsi(chips,chip_count,gsi,&chip,&entry);
    if (!ok || routes[chip][entry].owner != owner) { arch_irq_restore(flags); return false; }
    unsigned int vector = routes[chip][entry].vector, reg = 0x10+entry*2;
    if (!masked && !irq_set_mask(vector,owner,false)) { arch_irq_restore(flags); return false; }
    if (!masked) { routes[chip][entry].published = true; }
    uint32_t value = read_reg(chip,reg);
    write_reg(chip,reg,masked ? value | (1u << 16) : value & ~(1u << 16));
    ok = ((read_reg(chip,reg) & (1u << 16)) != 0) == masked;
    if (masked || !ok) { (void)irq_set_mask(vector,owner,true); }
    if (!masked && ok) { routes[chip][entry].published = true; }
    arch_irq_restore(flags); return ok;
}
bool ioapic_release(uint32_t gsi, const void *owner)
{
    irq_state flags = arch_irq_save(); unsigned int chip, entry;
    bool ok = ready && !irq_in_dispatch() && owner && ioapic_find_gsi(chips,chip_count,gsi,&chip,&entry);
    if (!ok || routes[chip][entry].owner != owner || !ioapic_set_mask(gsi,owner,true)) { arch_irq_restore(flags); return false; }
    if (read_reg(chip,0x10+entry*2) & ((1u << 12) | (1u << 14))) { arch_irq_restore(flags); return false; }
    unsigned int vector = routes[chip][entry].vector;
    /* A published route remains a tombstone until reboot. The handler is gone
     * but its vector still acknowledges delayed messages to the LAPIC. */
    ok = routes[chip][entry].published ? irq_remove(vector,owner) : irq_release_vector(vector,owner);
    if (ok) { routes[chip][entry].owner = 0; }
    arch_irq_restore(flags); return ok;
}
