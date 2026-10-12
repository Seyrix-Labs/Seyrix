#include <seyrix/process.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>

static bool mutable(struct process *p)
{
    return p && p->pid && !p->terminated && !p->termination_pending && !p->io_references;
}
static bool span(uint64_t address, uint64_t length)
{
    return length && !(address & (PAGE_SIZE - 1)) && !(length & (PAGE_SIZE - 1)) &&
        address >= USER_MIN && address < USER_END && length <= USER_END - address &&
        !(address < USER_STACK + PROCESS_THREADS * UINT64_C(0x10000) && USER_STACK < address + length);
}
static unsigned int find(struct process *p, uint64_t address, uint64_t length)
{
    for (unsigned int i = 0; i < p->regions; ++i) {
        if (p->region[i].address == address && p->region[i].length == length) { return i; }
    }
    return p->regions;
}
static void remove_page(struct process *p, unsigned int i)
{
    struct owned_mapping m = p->owned[i];
    if (!vmm_user_unmap(p->cr3, m.address) || !pmm_free_page(m.physical)) { kernel_panic("Region ownership teardown"); }
    p->owned[i] = p->owned[--p->mappings];
    p->owned[p->mappings] = (struct owned_mapping){0};
}
bool process_region_map(struct process *p, uint64_t address, uint64_t length, bool writable)
{
    irq_state flags = arch_irq_save(); bool ok = false;
    if (!mutable(p) || !span(address, length) || p->regions == PROCESS_REGIONS ||
        length / PAGE_SIZE > PROCESS_MAPS - p->mappings) { goto done; }
    struct page_mapping m;
    for (uint64_t page = address; page < address + length; page += PAGE_SIZE) {
        if (vmm_user_query(p->cr3, page, &m)) { goto done; }
    }
    unsigned int before = p->mappings;
    for (uint64_t page = address; page < address + length; page += PAGE_SIZE) {
        if (!process_map(p, page, writable, false, 0, 0)) {
            while (p->mappings > before) { remove_page(p, p->mappings - 1); }
            goto done;
        }
    }
    p->region[p->regions++] = (struct user_region){address, length, writable}; ok = true;
done:
    arch_irq_restore(flags); return ok;
}
static bool validate(struct process *p, uint64_t address, uint64_t length)
{
    for (uint64_t page = address; page < address + length; page += PAGE_SIZE) {
        struct page_mapping m; bool owned = false;
        if (!vmm_user_query(p->cr3, page, &m) || m.executable) { return false; }
        for (unsigned int i = 0; i < p->mappings; ++i) {
            if (p->owned[i].address == page && p->owned[i].physical == m.physical) { owned = true; break; }
        }
        if (!owned) { return false; }
    }
    return true;
}
bool process_region_unmap(struct process *p, uint64_t address, uint64_t length)
{
    irq_state flags = arch_irq_save(); bool ok = false;
    if (!mutable(p) || !span(address, length)) { goto done; }
    unsigned int region = find(p, address, length);
    if (region == p->regions || !validate(p, address, length)) { goto done; }
    for (unsigned int i = 0; i < p->mappings;) {
        if (p->owned[i].address >= address && p->owned[i].address < address + length) { remove_page(p, i); }
        else { ++i; }
    }
    p->region[region] = p->region[--p->regions];
    p->region[p->regions] = (struct user_region){0}; ok = true;
done:
    arch_irq_restore(flags); return ok;
}
bool process_region_protect(struct process *p, uint64_t address, uint64_t length, bool writable)
{
    irq_state flags = arch_irq_save(); bool ok = false;
    if (!mutable(p) || !span(address, length)) { goto done; }
    unsigned int region = find(p, address, length);
    if (region == p->regions || !validate(p, address, length)) { goto done; }
    for (uint64_t page = address; page < address + length; page += PAGE_SIZE) {
        if (!vmm_user_protect(p->cr3, page, writable, false)) { kernel_panic("Region protect invariant"); }
    }
    p->region[region].writable = writable; ok = true;
done:
    arch_irq_restore(flags); return ok;
}
