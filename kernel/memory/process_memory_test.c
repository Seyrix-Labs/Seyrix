#include <seyrix/process.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/boot.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
#include <seyrix/usercopy.h>
#define BASE UINT64_C(0x20000000)
#define CHECK(x) do { if (!(x)) { log_hex("Phase8D assertion line: ", __LINE__); kernel_panic("Phase8D memory invariant"); } } while (0)

void process_memory_test(void)
{
    irq_state flags = arch_irq_save(); uint64_t baseline = pmm_free_count();
    struct process *p = process_create(), *other = process_create();
    CHECK(p && other); uint64_t roots = pmm_free_count();
    CHECK(!process_region_map(p, BASE + 1, PAGE_SIZE, true));
    CHECK(!process_region_map(p, BASE, 0, true));
    CHECK(!process_region_map(p, BASE, PAGE_SIZE + 1, true));
    CHECK(!process_region_map(p, BASE, UINT64_MAX - 4095, true));
    CHECK(!process_region_map(p, USER_END, PAGE_SIZE, true));
    CHECK(!process_region_map(p, USER_STACK - PAGE_SIZE, 2 * PAGE_SIZE, true));
    CHECK(!process_region_map(p, UINT64_C(0xffff800000000000), PAGE_SIZE, true));
    uint64_t dynamic = 0;
    CHECK(!process_region_allocate(p, 0, &dynamic));
    CHECK(!process_region_allocate(p, (uint64_t)PROCESS_MAPS * PAGE_SIZE + 1u, &dynamic));
    CHECK(pmm_free_count() == roots);
    CHECK(process_region_map(p, BASE, 3 * PAGE_SIZE, true));
    CHECK(process_region_map(other, BASE, PAGE_SIZE, true));
    struct page_mapping m, n;
    CHECK(vmm_user_query(p->cr3, BASE, &m) && vmm_user_query(other->cr3, BASE, &n));
    CHECK(m.physical != n.physical && m.writable && !m.executable);
    for (unsigned int i = 0; i < p->mappings; ++i) {
        unsigned char *bytes = (unsigned char *)(boot_info.hhdm + p->owned[i].physical);
        for (unsigned int j = 0; j < PAGE_SIZE; ++j) { CHECK(bytes[j] == 0); }
    }
    CHECK(!process_region_map(p, BASE + PAGE_SIZE, PAGE_SIZE, true));
    CHECK(!process_region_unmap(p, BASE, PAGE_SIZE));
    uint64_t saved = vmm_active_root(); vmm_activate(p->cr3);
    *(volatile uint64_t *)BASE = 42;
    CHECK(process_region_protect(p, BASE, 3 * PAGE_SIZE, false));
    CHECK(vmm_user_query(p->cr3, BASE, &m) && !m.writable && !m.executable);
    CHECK(!vmm_user_protect(p->cr3, BASE, true, true));
    CHECK(process_region_protect(p, BASE, 3 * PAGE_SIZE, true));
    *(volatile uint64_t *)BASE = 43;
    CHECK(*(uint64_t *)(boot_info.hhdm + n.physical) == 0);
    p->io_references = 1; process_terminate(p);
    CHECK(!p->terminated && p->termination_pending);
    CHECK(!process_region_unmap(p, BASE, 3 * PAGE_SIZE));
    CHECK(!process_region_protect(p, BASE, 3 * PAGE_SIZE, false));
    CHECK(!process_region_map(p, BASE + 4 * PAGE_SIZE, PAGE_SIZE, true));
    p->io_references = 0; p->termination_pending = false;
    CHECK(process_region_unmap(p, BASE, 3 * PAGE_SIZE));
    CHECK(!vmm_user_query(p->cr3, BASE, &m)); vmm_activate(saved);
    CHECK(process_region_unmap(other, BASE, PAGE_SIZE)); CHECK(pmm_free_count() == roots);
    CHECK(process_region_allocate(p, PAGE_SIZE + 1u, &dynamic));
    CHECK(!(dynamic & (PAGE_SIZE - 1)) && dynamic >= UINT64_C(0x10000000) && dynamic < UINT64_C(0x60000000));
    CHECK(!process_region_free(p, dynamic + PAGE_SIZE));
    CHECK(vmm_user_query(p->cr3, dynamic, &m) && m.writable && !m.executable);
    unsigned char *dynamic_bytes = (unsigned char *)(boot_info.hhdm + m.physical);
    for (unsigned int i = 0; i < PAGE_SIZE; ++i) { CHECK(dynamic_bytes[i] == 0); }
    CHECK(process_region_free(p, dynamic)); CHECK(!vmm_user_query(p->cr3, dynamic, &m));
    CHECK(!process_region_free(p, dynamic) && pmm_free_count() == roots);
    CHECK(process_region_allocate(p, PAGE_SIZE, &dynamic));
    CHECK(process_region_free(p, dynamic) && pmm_free_count() == roots);
    log_text("PASS: Phase9F anonymous allocation rounds safely, zero-fills, rejects invalid frees and reclaims exact mappings.\n");
    for (unsigned int i = 0; i < PROCESS_REGIONS; ++i) {
        CHECK(process_region_map(p, BASE + i * PAGE_SIZE, PAGE_SIZE, true));
    }
    CHECK(!process_region_map(p, BASE + PROCESS_REGIONS * PAGE_SIZE, PAGE_SIZE, true));
    for (unsigned int i = 0; i < PROCESS_REGIONS; ++i) {
        CHECK(process_region_unmap(p, BASE + i * PAGE_SIZE, PAGE_SIZE));
    }
    CHECK(process_region_map(p, BASE, PROCESS_MAPS * PAGE_SIZE, true));
    CHECK(!process_region_map(p, BASE + PROCESS_MAPS * PAGE_SIZE, PAGE_SIZE, true));
    CHECK(process_region_unmap(p, BASE, PROCESS_MAPS * PAGE_SIZE)); CHECK(pmm_free_count() == roots);
    for (unsigned int i = 0; i < 100; ++i) {
        CHECK(process_region_map(p, BASE, 3 * PAGE_SIZE, true));
        CHECK(process_region_unmap(p, BASE, 3 * PAGE_SIZE)); CHECK(pmm_free_count() == roots);
    }
    struct process *held[10];
    for (unsigned int i = 0; i < 10; ++i) { held[i] = process_create(); CHECK(held[i]); }
    CHECK(!process_create());
    for (unsigned int i = 0; i < 10; ++i) { process_terminate(held[i]); }
    process_reap(); CHECK(pmm_free_count() == roots);
    log_text("PASS: Phase8D regions zero-fill, overlap, alignment, overflow, stack reservations, limits, isolation, active protect/unmap and I/O pin.\n");
    /* No injected allocator behavior: leave 0..7 real frames to hit each
     * private table/data publication boundary on a fresh empty user subtree. */
    for (uint64_t remaining = 0; remaining < 8; ++remaining) {
        uint64_t head = 0;
        while (pmm_free_count() > remaining) {
            uint64_t frame = pmm_alloc_page(); CHECK(frame);
            *(uint64_t *)(boot_info.hhdm + frame) = head; head = frame;
        }
        if (!remaining) { CHECK(!process_create()); }
        bool ok = process_region_map(p, BASE, 5 * PAGE_SIZE, true);
        CHECK(!ok && !p->mappings && !p->regions && pmm_free_count() == remaining);
        CHECK(!vmm_user_query(p->cr3, BASE, &m));
        while (head) {
            uint64_t frame = head; head = *(uint64_t *)(boot_info.hhdm + frame); CHECK(pmm_free_page(frame));
        }
        CHECK(pmm_free_count() == roots);
    }
    CHECK(process_region_map(p, BASE, 5 * PAGE_SIZE, true));
    CHECK(process_region_unmap(p, BASE, 5 * PAGE_SIZE));
    process_terminate(p); process_terminate(other); process_reap(); CHECK(pmm_free_count() == baseline);
    log_text("PASS: Phase8D real PMM exhaustion, partial region/table rollback and exact recovery.\n");
    log_hex("Phase8D PMM baseline: ", baseline); log_hex("Phase8D PMM final: ", pmm_free_count());
    arch_irq_restore(flags);
}

void process_memory_usercopy_test(struct process *p)
{
    uint64_t baseline = pmm_free_count(); unsigned char bytes[PAGE_SIZE + 32], out[PAGE_SIZE + 32];
    CHECK(process_region_map(p, BASE, 3 * PAGE_SIZE, true));
    for (unsigned int i = 0; i < sizeof(bytes); ++i) { bytes[i] = (unsigned char)i; out[i] = 0; }
    CHECK(usercopy_to(BASE + PAGE_SIZE - 16, bytes, sizeof(bytes)));
    CHECK(usercopy_from(out, BASE + PAGE_SIZE - 16, sizeof(out)));
    for (unsigned int i = 0; i < sizeof(bytes); ++i) { CHECK(bytes[i] == out[i]); }
    CHECK(process_region_protect(p, BASE, 3 * PAGE_SIZE, false));
    CHECK(!usercopy_to(BASE, bytes, 1));
    CHECK(usercopy_from(out, BASE, 1));
    CHECK(process_region_protect(p, BASE, 3 * PAGE_SIZE, true));
    unsigned char sentinel = 0x7b;
    CHECK(usercopy_to(BASE + 3 * PAGE_SIZE - 1, &sentinel, 1));
    CHECK(!usercopy_to(BASE + 3 * PAGE_SIZE - 1, bytes, 2));
    CHECK(usercopy_from(out, BASE + 3 * PAGE_SIZE - 1, 1) && out[0] == sentinel);
    out[0] = 0x53; CHECK(!usercopy_from(out, BASE + 3 * PAGE_SIZE - 1, 2) && out[0] == 0x53);
    CHECK(!usercopy_from(out, UINT64_MAX - 1, 4));
    CHECK(!usercopy_from(out, UINT64_C(0x0000800000000000), 1));
    CHECK(!usercopy_to((uint64_t)p, bytes, 1));
    CHECK(usercopy_to(USER_END, 0, 0) && !usercopy_to(0, 0, 0));
    CHECK(process_region_unmap(p, BASE, 3 * PAGE_SIZE)); CHECK(pmm_free_count() == baseline);
    log_text("PASS: Phase8D multi-page usercopy, RO destination, bad tail atomicity, canonical/overflow/kernel rejection and zero-length compatibility.\n");
}
