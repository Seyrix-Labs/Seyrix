#include <seyrix/lapic.h>
#include <seyrix/vmm.h>
#include <seyrix/boot.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#include <seyrix/framebuffer.h>
#include <seyrix/acpi.h>
#include <seyrix/arch.h>
#define LAPIC_VA UINT64_C(0xffffffffa8800000)
static bool ready, extended, x2_supported;
static uint64_t eois;
static uint32_t destination;
static uint64_t read_msr(uint32_t reg)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(reg));
    return ((uint64_t)hi << 32) | lo;
}
static void write_msr(uint32_t reg, uint64_t value)
{
    __asm__ volatile("wrmsr" : : "c"(reg), "a"((uint32_t)value), "d"((uint32_t)(value >> 32)) : "memory");
}
static uint32_t read_reg(unsigned int offset)
{
    return extended ? (uint32_t)read_msr(0x800u+offset/16) : *(volatile uint32_t *)(LAPIC_VA+offset);
}
static void write_reg(unsigned int offset, uint32_t value)
{
    if (extended) { write_msr(0x800u+offset/16,value); }
    else { *(volatile uint32_t *)(LAPIC_VA+offset) = value; (void)read_reg(0x20); }
}
bool lapic_init(void)
{
    if (ready) { return true; }
    irq_state flags = arch_irq_save();
    uint32_t a,b,c,d;
    __asm__ volatile("cpuid" : "=a"(a),"=b"(b),"=c"(c),"=d"(d) : "a"(1u),"c"(0));
    if (!(d & (1u << 9))) { arch_irq_restore(flags); return false; }
    uint64_t base = read_msr(0x1b);
    x2_supported = (c & (1u << 21)) != 0;
    /* IA32_APIC_BASE contains the BSP/mode bits and a physical page address.
     * Reject reserved bits and addresses outside CPUID physical width. */
    if (base & ~UINT64_C(0x000ffffffffffd00)) { arch_irq_restore(flags); return false; }
    uint64_t physical = base & UINT64_C(0x000ffffffffff000);
    unsigned int physical_bits = arch_physical_address_bits();
    const struct acpi_platform *acpi = acpi_get_platform();
    if (physical_bits < 32 || physical_bits > 52 || !physical || physical >> physical_bits ||
        (acpi && acpi->has_madt && acpi->lapic_address != physical)) { arch_irq_restore(flags); return false; }
    if (!(base & (1u << 8))) { arch_irq_restore(flags); return false; }
    extended = (base & (1u << 10)) != 0;
    if (extended && (!x2_supported || !(base & (1u << 11)))) { arch_irq_restore(flags); return false; }
    if (!extended) {
        for (uint64_t i = 0; i < boot_info.count; ++i) {
            const struct memory_region *r = &boot_info.regions[i];
            if (r->base < physical+4096 && physical < r->base+r->length && r->type != MEMORY_RESERVED) {
                arch_irq_restore(flags); return false;
            }
        }
        if (!vmm_map_device_page(LAPIC_VA,physical)) { arch_irq_restore(flags); return false; }
        write_msr(0x1b,base | (1u << 11));
    }
    uint32_t id = read_reg(0x20); destination = extended ? id : id >> 24;
    /* Conventional MSI cannot address x2APIC IDs above 255. */
    if (destination > 255) {
        if (!extended) { write_msr(0x1b,base); (void)vmm_unmap_page(LAPIC_VA); }
        arch_irq_restore(flags); return false;
    }
    unsigned int max_lvt = (read_reg(0x30) >> 16) & 255;
    if (max_lvt < 3 || max_lvt > 6) {
        if (!extended) { write_msr(0x1b,base); (void)vmm_unmap_page(LAPIC_VA); }
        arch_irq_restore(flags); return false;
    }
    write_reg(0x320,1u << 16); /* No LAPIC timer. PIT continues. */
    if (max_lvt >= 5) { write_reg(0x330,1u << 16); }
    if (max_lvt >= 4) { write_reg(0x340,1u << 16); }
    write_reg(0x370,1u << 16);
    if (max_lvt >= 6) { write_reg(0x2f0,1u << 16); }
    /* Virtual-wire PIC delivery through BSP LINT0. Preserve firmware NMI LINT1. */
    write_reg(0x350,7u << 8);
    write_reg(0x80,0); /* Accept all allocated priority classes. */
    write_reg(0xf0,0x100u | 0xffu); /* Reserved spurious vector: no EOI. */
    ready = (read_reg(0xf0) & 0x1ffu) == 0x1ffu;
    if (ready) {
        const char *text = extended ? "USB IRQ: LAPIC x2APIC BSP, PIC virtual wire.\n" : "USB IRQ: LAPIC xAPIC BSP, UC MMIO, PIC virtual wire.\n";
        log_text(text); while (*text) { framebuffer_console_put(*text++); }
        log_hex("USB LAPIC destination: ",destination);
    }
    arch_irq_restore(flags);
    return ready;
}
uint32_t lapic_msi_address(void) { return UINT32_C(0xfee00000) | (destination << 12); }
void lapic_eoi(void) { if (ready) { write_reg(0xb0,0); ++eois; } }
uint32_t lapic_id(void) { return destination; }
bool lapic_is_x2apic(void) { return ready && extended; }
bool lapic_x2apic_supported(void) { return x2_supported; }
bool lapic_set_tpr(uint8_t priority)
{
    irq_state flags = arch_irq_save();
    if (!ready) { arch_irq_restore(flags); return false; }
    write_reg(0x80,priority); bool ok = read_reg(0x80) == priority;
    arch_irq_restore(flags); return ok;
}
bool lapic_vector_pending(unsigned int vector)
{
    if (!ready || vector >= 256) { return true; }
    return ((read_reg(0x100u+(vector/32)*16u) | read_reg(0x200u+(vector/32)*16u)) & (1u << (vector%32))) != 0;
}
uint64_t lapic_eoi_count(void) { irq_state flags = arch_irq_save(); uint64_t n = eois; arch_irq_restore(flags); return n; }
