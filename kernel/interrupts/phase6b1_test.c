#include <seyrix/ioapic.h>
#include <seyrix/lapic.h>
#include <seyrix/boot.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/sync.h>
#include <seyrix/time.h>
#include <seyrix/arch.h>
#include "../arch/x86_64/io.h"
/* Fixed-width guest-memory evidence, read independently by QMP pmemsave. */
__attribute__((aligned(4096))) static uint64_t evidence[512];
static volatile uint64_t delivered;
static uint32_t test_gsi;
static const char route_owner, other_owner;
static void require_here(bool condition, unsigned int line)
{
    if (!condition) { log_hex("Phase6B1 failed source line: ",line); kernel_panic("Phase6B1 assertion"); }
}
#define require(condition) require_here((condition),__LINE__)
static void handler(void *context)
{
    require(context == &route_owner && !arch_irq_enabled());
    require(!ioapic_set_mask(test_gsi,&route_owner,true)); /* Callback mutation rejected. */
    ++delivered; require(delivered <= 128);
}
static void unused(void *context) { (void)context; }
static void delay(void)
{
    uint8_t saved = inb(0x61);
    outb(0x61,(uint8_t)(saved & 0xfc)); outb(0x43,0xb0);
    outb(0x42,0xd3); outb(0x42,0x8b); outb(0x61,(uint8_t)((saved & 0xfc) | 1));
    unsigned int n = 0;
    while (!(inb(0x61) & 0x20) && n < 10000000) { ++n; }
    outb(0x61,saved); require(n != 10000000);
}
static void vectors(void)
{
    unsigned int list[160], count = 0, vector;
    uint64_t before = pmm_free_count();
    for (unsigned int i = 0; i < 256; ++i) {
        if (i >= 0x50 && i <= 0xef && i != 0x80) { continue; }
        require(!irq_claim_vector(i,&route_owner,unused,0));
    }
    require(irq_claim_vector(0x50,&route_owner,unused,0));
    require(!irq_claim_vector(0x50,&route_owner,unused,0));
    require(!irq_release_vector(0x50,&other_owner));
    require(irq_release_vector(0x50,&route_owner));
    require(!irq_release_vector(0x50,&route_owner));
    while (irq_allocate_vector(&route_owner,unused,0,&vector)) {
        require(count < 160 && vector != 0x80); list[count++] = vector;
    }
    require(count == 159);
    for (unsigned int i = 0; i < count; ++i) { require(irq_release_vector(list[i],&route_owner)); }
    require(pmm_free_count() == before); evidence[9] = count;
    log_text("PASS: Phase6B1 vector allocation/exhaustion/duplicates/release/reservations.\n");
}
void phase6b1_self_test(void)
{
    require(!arch_irq_enabled());
    const struct acpi_platform *p = acpi_get_platform();
    require(p && p->rsdp_address && p->root_address && p->has_madt && p->ioapic_count);
    struct page_mapping mapping;
    require(!vmm_query_page(UINT64_C(0xffffffffa9000000),&mapping));
    evidence[20] = pmm_free_count();
    require(ioapic_init() && lapic_set_tpr(0x20) && lapic_set_tpr(0));
    uint64_t spurious_eoi = lapic_eoi_count();
    __asm__ volatile("int $255" : : : "memory");
    require(lapic_eoi_count() == spurious_eoi);
    evidence[21] = pmm_free_count();
    require(vmm_query_page(UINT64_C(0xffffffffa8800000),&mapping) && !mapping.user && !mapping.executable && mapping.writable);
    vectors();
    unsigned int count; const struct ioapic_info *info = ioapic_get_info(&count);
    require(info && count == p->ioapic_count && ioapic_ranges_valid(info,count));
    for (unsigned int i = 0; i < count; ++i) {
        require(info[i].id == p->ioapics[i].id && info[i].address == p->ioapics[i].address && info[i].gsi_base == p->ioapics[i].gsi_base);
        unsigned int chip, entry;
        require(ioapic_find_gsi(info,count,info[i].gsi_base,&chip,&entry) && chip == i && entry == 0);
        uint64_t *r = evidence+32+i*8; r[0] = info[i].id; r[1] = info[i].address;
        r[2] = info[i].gsi_base; r[3] = info[i].entries; r[4] = info[i].version;
    }
    uint32_t gsi = p->isa[0].present ? p->isa[0].gsi : 0;
    test_gsi = gsi;
    unsigned int vector, duplicate;
    /* Verify low/level redirection programming under the hardware mask, then
     * recycle this unpublished vector before the real edge-triggered source. */
    require(ioapic_request(info[0].gsi_base,true,true,&route_owner,unused,0,&vector));
    require(ioapic_release(info[0].gsi_base,&route_owner)); evidence[25] = 1;
    uint64_t before = pmm_free_count(), eoi_before = lapic_eoi_count();
    require(!ioapic_request(UINT32_MAX,false,false,&route_owner,handler,(void *)&route_owner,&vector));
    require(ioapic_request_isa(0,&route_owner,handler,(void *)&route_owner,&vector));
    require(!ioapic_request_isa(0,&other_owner,handler,(void *)&route_owner,&duplicate));
    require(!ioapic_set_mask(gsi,&other_owner,false));
    require(irq_is_masked(0) && irq_is_masked(1)); /* PIC unused for the proof. */
    outb(0x43,0x34); outb(0x40,0x9c); outb(0x40,0x2e); /* Existing 100Hz PIT divisor. */
    require(ioapic_set_mask(gsi,&route_owner,false));
    arch_irq_enable();
    for (unsigned int i = 0; i < 8; ++i) { delay(); }
    arch_disable_interrupts();
    require(delivered >= 8 && delivered <= 64);
    require(ioapic_set_mask(gsi,&route_owner,true));
    outb(0x43,0x30); outb(0x40,0); outb(0x40,0); /* Stop periodic source. */
    arch_irq_enable(); delay(); arch_disable_interrupts();
    uint64_t stopped = delivered;
    require(!lapic_vector_pending(vector));
    arch_irq_enable(); for (unsigned int i = 0; i < 3; ++i) { delay(); } arch_disable_interrupts();
    require(delivered == stopped && kernel_ticks() == 0 && irq_ack_count(0) == 0);
    /* A message already posted at the mask boundary may be acknowledged while
     * its callback is gated. Compare all dispatched vectors to all EOIs, and
     * bound this tail separately from actual handler deliveries. */
    uint64_t dispatched = irq_ack_count(vector), eoi_total = lapic_eoi_count()-eoi_before;
    require(dispatched == eoi_total && dispatched >= delivered && dispatched-delivered <= 2);
    require(ioapic_release(gsi,&route_owner)); require(!ioapic_release(gsi,&route_owner));
    require(!irq_release_vector(vector,&route_owner)); /* Posted vector quarantined. */
    require(irq_allocate_vector(&other_owner,unused,0,&duplicate) && duplicate != vector);
    require(irq_release_vector(duplicate,&other_owner));
    require(pmm_free_count() == before);
    evidence[0] = UINT64_C(0x5345583656310001); evidence[1] = 1;
    evidence[2] = p->rsdp_address; evidence[3] = p->root_address; evidence[4] = p->lapic_address;
    evidence[5] = p->has_mcfg; evidence[6] = p->used_xsdt; evidence[7] = count;
    evidence[10] = delivered; evidence[11] = lapic_eoi_count()-eoi_before; evidence[12] = stopped;
    evidence[22] = dispatched;
    evidence[13] = before; evidence[14] = pmm_free_count(); evidence[15] = vector;
    evidence[16] = lapic_is_x2apic(); evidence[17] = lapic_id(); evidence[18] = gsi;
    for (unsigned int i = 0; i < 16; ++i) {
        uint64_t *r = evidence+128+i*4; const struct acpi_override *iso = &p->isa[i];
        r[0] = iso->present; r[1] = iso->gsi; r[2] = iso->active_low; r[3] = iso->level;
        if (iso->present) { ++evidence[8]; }
    }
    evidence[19] = p->ecam_count;
    for (unsigned int i = 0; i < p->ecam_count; ++i) {
        uint64_t *r = evidence+192+i*4; r[0] = p->ecam[i].base; r[1] = p->ecam[i].segment;
        r[2] = p->ecam[i].first_bus; r[3] = p->ecam[i].last_bus;
    }
    log_hex("Phase6B1 ISR deliveries: ",delivered); log_hex("Phase6B1 LAPIC EOIs: ",evidence[11]);
    log_hex("Phase6B1 permanent APIC page-table frames: ",evidence[20]-evidence[21]);
    log_hex("Phase6B1 PMM baseline: ",before); log_hex("Phase6B1 PMM final: ",pmm_free_count());
    log_hex("Phase6B1 evidence physical: ",boot_info.kernel_physical+(uint64_t)evidence-boot_info.kernel_virtual);
    log_text("PASS: Phase6B1 parsed firmware state, IOAPIC repeated PIT delivery, EOI, masking and resource recovery.\n");
    __asm__ volatile("" : : : "memory");
    evidence[511] = UINT64_C(0x5345583656310001);
}
