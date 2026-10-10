#include <seyrix/acpi.h>
#include <seyrix/boot.h>
#include <seyrix/vmm.h>
#include <seyrix/log.h>
#include <seyrix/pmm.h>
#include <seyrix/panic.h>
#include <seyrix/framebuffer.h>
#include <seyrix/arch.h>
#include <seyrix/pci_routing.h>
#define FIRMWARE_VA UINT64_C(0xffffffffa9000000)
#define FIRMWARE_PAGES 16384u
#define FIRMWARE_VIEWS 520u
static struct acpi_platform platform;
static bool valid;
static struct { uint64_t first, va; unsigned int pages; } views[FIRMWARE_VIEWS];
static unsigned int view_count, mapped_pages;
static bool firmware_range(uint64_t physical, uint64_t length)
{
    unsigned int bits = arch_physical_address_bits();
    if (bits < 32 || bits > 52 || !length || length > ACPI_MAX_TABLE_SIZE || physical > (UINT64_C(1) << bits)-length) { return false; }
    uint64_t end = physical+length;
    while (physical < end) {
        bool found = false;
        for (uint64_t i = 0; i < boot_info.count; ++i) {
            const struct memory_region *r = &boot_info.regions[i];
            /* Reserved is not synonymous with MMIO: BIOS ACPI tables are often
             * reserved RAM. Only firmware-provided graph ranges are read, never
             * scanned. Reject allocatable/live kernel/bad/display memory. */
            if ((r->type == MEMORY_RESERVED || r->type == MEMORY_ACPI_RECLAIMABLE ||
                 r->type == MEMORY_ACPI_NVS || r->type == MEMORY_BOOTLOADER) &&
                physical >= r->base && physical-r->base < r->length) {
                uint64_t next = r->base+r->length;
                physical = next < end ? next : end; found = true; break;
            }
        }
        if (!found) { return false; }
    }
    return true;
}
static const uint8_t *map_table(uint64_t physical, size_t length, void *context)
{
    (void)context;
    if (!firmware_range(physical,length)) { log_hex("ACPI rejected physical range: ",physical); return 0; }
    uint64_t first = physical & ~UINT64_C(4095);
    unsigned int pages = (unsigned int)(((physical-first)+length+4095)/4096);
    for (unsigned int i = 0; i < view_count; ++i) {
        if (first >= views[i].first && first-views[i].first <= (uint64_t)views[i].pages*4096 &&
            (uint64_t)pages*4096 <= (uint64_t)views[i].pages*4096-(first-views[i].first)) {
            return (const uint8_t *)(views[i].va+physical-views[i].first);
        }
    }
    if (view_count == FIRMWARE_VIEWS || pages > FIRMWARE_PAGES-mapped_pages) { return 0; }
    uint64_t va = FIRMWARE_VA+(uint64_t)mapped_pages*4096;
    unsigned int done = 0;
    for (; done < pages; ++done) {
        if (!vmm_map_page(va+(uint64_t)done*4096,first+(uint64_t)done*4096,false,false)) { break; }
        struct page_mapping m;
        if (!vmm_query_page(va+(uint64_t)done*4096,&m) || m.writable || m.user || m.executable ||
            m.physical != first+(uint64_t)done*4096) { kernel_panic("ACPI mapping permissions"); }
    }
    if (done != pages) {
        for (unsigned int i = 0; i < done; ++i) { (void)vmm_unmap_page(va+(uint64_t)i*4096); }
        return 0;
    }
    views[view_count].first = first; views[view_count].va = va; views[view_count].pages = pages;
    ++view_count; mapped_pages += pages;
    return (const uint8_t *)(va+physical-first);
}
static void text(const char *s)
{
    log_text(s);
#if SEYRIX_PHASE6B1
    while (*s) { framebuffer_console_put(*s++); }
#endif
}
static void hex(const char *label, uint64_t value)
{
    log_hex(label,value);
#if SEYRIX_PHASE6B1
    while (*label) { framebuffer_console_put(*label++); }
    framebuffer_console_put('0'); framebuffer_console_put('x');
    for (int shift = 60; shift >= 0; shift -= 4) { framebuffer_console_put("0123456789abcdef"[(value >> shift) & 15]); }
    framebuffer_console_put('\n');
#endif
}
void acpi_init(uint64_t rsdp)
{
    uint64_t before = pmm_free_count();
    if (!rsdp) { text("ACPI: RSDP unavailable; legacy backends retained.\n"); return; }
    valid = acpi_discover(rsdp,map_table,0,&platform);
    acpi_routing_reset();
    pci_routing_reset();
    bool routing=valid && platform.dsdt_address;
    for (unsigned int i=0;routing && i<=platform.ssdt_count;++i) {
        uint64_t address=i ? platform.ssdt_addresses[i-1] : platform.dsdt_address;
        const uint8_t *h=map_table(address,36,0);
        uint32_t length=h ? (uint32_t)(h[4]|(uint32_t)h[5]<<8|(uint32_t)h[6]<<16|(uint32_t)h[7]<<24) : 0;
        const uint8_t *t=length>=36 && length<=ACPI_MAX_TABLE_SIZE ? map_table(address,length,0) : 0;
        uint8_t sum=0;
        if (t) { for (unsigned int j=0;j<length;++j) { sum=(uint8_t)(sum+t[j]); } }
        routing=t && !sum && t[0]==(i ? 'S' : 'D') && t[1]=='S' && t[2]=='D' && t[3]=='T' && acpi_routing_load(t+36,length-36);
        if (t && !sum && acpi_parse_s5(t+36,length-36,&platform.s5_a,&platform.s5_b)) { platform.has_s5=true; }
    }
    routing=routing && acpi_routing_finish();
    if (!routing) { acpi_routing_reset(); }
    text(routing ? "ACPI PCI routing: namespace cached\n" : "ACPI PCI routing: unsupported or absent; INTx rejected\n");
    for (unsigned int i = 0; i < mapped_pages; ++i) {
        if (!vmm_unmap_page(FIRMWARE_VA+(uint64_t)i*4096)) { kernel_panic("ACPI mapping release"); }
    }
    hex("ACPI temporary pages released: ",mapped_pages);
    hex("ACPI permanent page-table frames: ",before-pmm_free_count());
    mapped_pages = 0; view_count = 0;
    if (!valid) { text("ACPI: inaccessible or invalid tables; firmware routes rejected.\n"); return; }
    text("ACPI: RSDP OK\n"); hex("ACPI RSDP physical: ",platform.rsdp_address);
    text(platform.used_xsdt ? "ACPI: XSDT OK\n" : "ACPI: RSDT OK\n"); hex("ACPI root physical: ",platform.root_address);
    text(platform.has_madt ? "ACPI: MADT OK\n" : "ACPI: MADT unavailable\n"); hex("ACPI LAPIC address: ",platform.lapic_address);
    hex("ACPI IOAPIC count: ",platform.ioapic_count);
    for (unsigned int i = 0; i < platform.ioapic_count; ++i) {
        hex("ACPI IOAPIC id: ",platform.ioapics[i].id); hex("ACPI IOAPIC address: ",platform.ioapics[i].address);
        hex("ACPI IOAPIC GSI base: ",platform.ioapics[i].gsi_base);
    }
    for (unsigned int i = 0; i < 16; ++i) {
        if (!platform.isa[i].present) { continue; }
        hex("ACPI ISO IRQ: ",i); hex("ACPI ISO GSI: ",platform.isa[i].gsi);
        hex("ACPI ISO low/level: ",(platform.isa[i].active_low ? 1u : 0u) | (platform.isa[i].level ? 2u : 0u));
    }
    text(platform.has_mcfg ? "ACPI: MCFG OK\n" : "ACPI: MCFG unavailable\n"); hex("ACPI ECAM regions: ",platform.ecam_count);
}
const struct acpi_platform *acpi_get_platform(void) { return valid ? &platform : 0; }
