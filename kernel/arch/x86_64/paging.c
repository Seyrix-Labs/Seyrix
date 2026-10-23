#include <seyrix/boot_checkpoint.h>
#include <seyrix/boot.h>
#include <seyrix/cpu.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>
#include <seyrix/framebuffer.h>

#define PRESENT UINT64_C(1)
#define WRITE UINT64_C(2)
#define HUGE UINT64_C(128)
#define NX (UINT64_C(1) << 63)
#define USER UINT64_C(4)
#define ADDRESS UINT64_C(0x000ffffffffff000)
static uint64_t root;
static bool active;
extern char __kernel_start[], __text_start[], __text_end[];
extern char __rodata_start[], __rodata_end[], __data_start[], __kernel_end[];

static bool canonical(uint64_t address)
{
    return address <= UINT64_C(0x00007fffffffffff) || address >= UINT64_C(0xffff800000000000);
}

static uint64_t *table_pointer(uint64_t physical)
{
    return (uint64_t *)(boot_info.hhdm + physical);
}

static uint64_t table_allocations;
uint64_t vmm_table_allocations(void) { return table_allocations; }
static uint64_t new_table(void)
{
    uint64_t physical = pmm_alloc_page();
    if (physical == 0) {
        return 0;
    }
    ++table_allocations;
    uint64_t *table = table_pointer(physical);
    for (unsigned int i = 0; i < 512; ++i) {
        table[i] = 0;
    }
    return physical;
}

static bool query_root(uint64_t physical_root, uint64_t address, struct page_mapping *mapping)
{
    if (!canonical(address) || !mapping) {
        return false;
    }
    uint64_t *table = table_pointer(physical_root);
    bool writable = true, executable = true, user = true;
    for (int shift = 39; shift >= 12; shift -= 9) {
        uint64_t entry = table[(address >> shift) & 511];
        if ((entry & PRESENT) == 0) {
            return false;
        }
        writable = writable && (entry & WRITE) != 0;
        user = user && (entry & USER) != 0;
        executable = executable && (entry & NX) == 0;
        if (shift == 12 || ((entry & HUGE) != 0 && (shift == 30 || shift == 21))) {
            uint64_t offset_mask = (UINT64_C(1) << shift) - 1;
            *mapping = (struct page_mapping){.physical = (entry & ADDRESS & ~offset_mask) | (address & offset_mask),
                .writable = writable, .executable = executable, .user = user};
            return true;
        }
        if ((entry & HUGE) != 0) {
            return false;
        }
        table = table_pointer(entry & ADDRESS);
    }
    return false;
}

bool vmm_boot_range(uint64_t address, uint64_t size, uint64_t hhdm, bool writable)
{
    if (!size || hhdm < UINT64_C(0xffff800000000000) || (hhdm & 4095) ||
        address < hhdm || address > UINT64_MAX - size || !canonical(address + size - 1)) { return false; }
    uint64_t inherited;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(inherited));
    for (uint64_t page = address & ~UINT64_C(4095); page < address + size;) {
        uint64_t table_physical = inherited & ADDRESS;
        bool write = true, found = false;
        for (int shift = 39; shift >= 12; shift -= 9) {
            if (table_physical > UINT64_MAX - hhdm || !canonical(hhdm + table_physical)) { return false; }
            const uint64_t *table = (const uint64_t *)(hhdm + table_physical);
            uint64_t entry = table[(page >> shift) & 511];
            if (!(entry & PRESENT)) { return false; }
            write = write && (entry & WRITE);
            if (shift == 12 || ((entry & HUGE) && (shift == 21 || shift == 30))) {
                uint64_t mask = (UINT64_C(1) << shift) - 1;
                uint64_t physical = (entry & ADDRESS & ~mask) | (page & mask);
                if (physical != page - hhdm || (writable && !write)) { return false; }
                found = true; break;
            }
            if (entry & HUGE) { return false; }
            table_physical = entry & ADDRESS;
        }
        if (!found) { return false; }
        if (page > UINT64_MAX - 4096) { return false; }
        page += 4096;
    }
    return true;
}
bool vmm_query_page(uint64_t address, struct page_mapping *mapping)
{
    return query_root(root, address, mapping);
}

bool vmm_map_page(uint64_t address, uint64_t physical, bool writable, bool executable)
{
    if (!canonical(address) || (address & 4095) != 0 || (physical & ~ADDRESS) != 0 ||
        (writable && executable) || root == 0) {
        return false;
    }
    uint64_t *table = table_pointer(root);
    /* Allocate a missing subtree before publishing any entry, so OOM leaves
     * the existing tree unchanged and returns every uncommitted frame. */
    for (int shift = 39; shift > 12; shift -= 9) {
        uint64_t *entry = &table[(address >> shift) & 511];
        if ((*entry & PRESENT) == 0) {
            uint64_t frames[3] = {0};
            unsigned int count = (unsigned int)(shift - 12) / 9;
            for (unsigned int i = 0; i < count; ++i) {
                frames[i] = new_table();
                if (frames[i] == 0) {
                    for (unsigned int j = 0; j < i; ++j) {
                        if (!pmm_free_page(frames[j])) {
                            kernel_panic("VMM rollback failed");
                        }
                    }
                    return false;
                }
            }
            for (unsigned int i = 0; i + 1 < count; ++i) {
                int child_shift = shift - 9 * (int)(i + 1);
                table_pointer(frames[i])[(address >> child_shift) & 511] = frames[i + 1] | PRESENT | WRITE;
            }
            table_pointer(frames[count - 1])[(address >> 12) & 511] =
                physical | PRESENT | (writable ? WRITE : 0) | (executable ? 0 : NX);
            *entry = frames[0] | PRESENT | WRITE;
            if (active) {
                __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
            }
            return true;
        }
        if ((*entry & HUGE) != 0) {
            return false;
        }
        table = table_pointer(*entry & ADDRESS);
    }
    uint64_t *leaf = &table[(address >> 12) & 511];
    if ((*leaf & PRESENT) != 0) {
        return false;
    }
    *leaf = physical | PRESENT | (writable ? WRITE : 0) | (executable ? 0 : NX);
    if (active) {
        __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
    }
    return true;
}

bool vmm_map_device_page(uint64_t address, uint64_t physical)
{
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1u), "c"(0));
    if (!(d & (1u << 16))) { return false; }
    uint32_t low, high;
    __asm__ volatile ("rdmsr" : "=a"(low), "=d"(high) : "c"(0x277u));
    uint64_t pat = ((uint64_t)high << 32) | low;
    unsigned int slot = 0;
    for (; slot < 8; ++slot) { if (((pat >> (slot * 8)) & 255) == 0) { break; } }
    if (slot == 8) { return false; }
    if (!vmm_map_page(address, physical, true, false)) { return false; }
    uint64_t *table = table_pointer(root);
    for (int shift = 39; shift > 12; shift -= 9) {
        table = table_pointer(table[(address >> shift) & 511] & ADDRESS);
    }
    /* Select the existing UC PAT slot; do not modify the PAT MSR. */
    table[(address >> 12) & 511] |= ((uint64_t)(slot & 3) << 3) | ((uint64_t)(slot & 4) << 5);
    if (active) { __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory"); }
    return true;
}

bool vmm_unmap_page(uint64_t address)
{
    if (!canonical(address) || (address & 4095) != 0 || root == 0) {
        return false;
    }
    uint64_t *table = table_pointer(root);
    for (int shift = 39; shift > 12; shift -= 9) {
        uint64_t entry = table[(address >> shift) & 511];
        if ((entry & PRESENT) == 0 || (entry & HUGE) != 0) {
            return false;
        }
        table = table_pointer(entry & ADDRESS);
    }
    uint64_t *leaf = &table[(address >> 12) & 511];
    if ((*leaf & PRESENT) == 0) {
        return false;
    }
    *leaf = 0;
    if (active) {
        __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
    }
    /* Empty tables are retained by VMM for reuse; no hidden frame ownership transfer. */
    return true;
}

static void map_required(uint64_t address, uint64_t physical, bool writable, bool executable)
{
    struct page_mapping previous;
    if (vmm_query_page(address, &previous)) {
        if (previous.physical != physical || previous.writable != writable || previous.executable != executable) {
            kernel_panic("Conflicting bootstrap mapping");
        }
    } else if (!vmm_map_page(address, physical, writable, executable)) {
        kernel_panic("Cannot allocate bootstrap page tables");
    }
}

void vmm_init(void)
{
    uint64_t inherited, cr4, rsp;
    __asm__ volatile ("mov %%cr3, %0; mov %%cr4, %1; mov %%rsp, %2" : "=r"(inherited), "=r"(cr4), "=r"(rsp));
    if ((cr4 & (UINT64_C(1) << 12)) != 0) {
        kernel_panic("Five-level paging unsupported");
    }
    struct page_mapping mapping;
    if (!query_root(inherited & ADDRESS, (uint64_t)__text_start, &mapping) ||
        mapping.physical != boot_info.kernel_physical + (uint64_t)__text_start - boot_info.kernel_virtual ||
        !query_root(inherited & ADDRESS, rsp, &mapping)) {
        kernel_panic("Inherited kernel/stack mapping invalid");
    }
    log_hex("Inherited CR3: ", inherited);
    uint32_t a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000u), "c"(0));
    if (a < 0x80000001u) {
        kernel_panic("NX capability unavailable");
    }
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001u), "c"(0));
    if ((d & (1u << 20)) == 0) {
        kernel_panic("NX required for Phase 1");
    }
    __asm__ volatile ("rdmsr" : "=a"(a), "=d"(d) : "c"(0xc0000080u));
    a |= 1u << 11;
    __asm__ volatile ("wrmsr" : : "a"(a), "d"(d), "c"(0xc0000080u) : "memory");
    root = new_table();
    if (root == 0) {
        kernel_panic("Cannot allocate PML4");
    }
    uint64_t text_physical = boot_info.kernel_physical + (uint64_t)__text_start - boot_info.kernel_virtual;
    uint64_t readonly_end = boot_info.kernel_physical + (uint64_t)__rodata_end - boot_info.kernel_virtual;
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        /* No speculative MMIO, bad-memory or framebuffer direct mappings.
         * Loader RAM includes the old stack/tables and all response storage. */
        if (r->type == MEMORY_RESERVED || r->type == MEMORY_BAD || r->type == MEMORY_FRAMEBUFFER) {
            continue;
        }
        uint64_t end = (r->base + r->length + 4095) & ~UINT64_C(4095);
        for (uint64_t physical = r->base & ~UINT64_C(4095); physical < end; physical += PAGE_SIZE) {
            bool writable = !(physical >= text_physical && physical < readonly_end) &&
                            r->type != MEMORY_ACPI_RECLAIMABLE && r->type != MEMORY_ACPI_NVS;
            uint64_t virtual_address = boot_info.hhdm + physical;
            if (virtual_address < boot_info.hhdm || !canonical(virtual_address)) {
                kernel_panic("Direct-map address overflow");
            }
            map_required(virtual_address, physical, writable, false);
        }
    }
    for (uint64_t address = (uint64_t)__kernel_start; address < (uint64_t)__kernel_end; address += PAGE_SIZE) {
        bool text = address >= (uint64_t)__text_start && address < (uint64_t)__text_end;
        bool readonly = address >= (uint64_t)__rodata_start && address < (uint64_t)__rodata_end;
        map_required(address, boot_info.kernel_physical + address - boot_info.kernel_virtual, !text && !readonly, text);
    }
    if (!vmm_query_page(rsp, &mapping) || !mapping.writable || mapping.executable) {
        kernel_panic("Boot stack absent from owned page tables");
    }
#if !defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
    framebuffer_map();
    framebuffer_probe_prepared();
#endif
    /* A CR3 reload does not flush global translations. Drop inherited PGE
     * before switching; Seyrix does not create global entries in Phase 1. */
    /* General-register-only user ABI: do not inherit enabled extended state.
     * No user x87/MMX/SSE/AVX state can survive a process switch. */
    cr4 &= ~((UINT64_C(1) << 7) | (UINT64_C(1) << 9) |
             (UINT64_C(1) << 10) | (UINT64_C(1) << 18));
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4) : "memory");
#if !defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
    framebuffer_probe_switching();
#endif
    boot_checkpoint(BOOT_PAGING,BOOT_ENTER);
    __asm__ volatile ("mov %0, %%cr3" : : "r"(root) : "memory");
    active = true;
#if !defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
    framebuffer_probe_switched();
    framebuffer_owned();
#endif
    boot_checkpoint(BOOT_PAGING,BOOT_DONE);
    uint64_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (UINT64_C(1) << 16) | (UINT64_C(1) << 2) | (UINT64_C(1) << 3);
    /* EM/TS contain unsupported user instructions as #UD/#NM. */
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");
    log_hex("Seyrix CR3: ", root);
    if (!vmm_query_page((uint64_t)__text_start, &mapping) || mapping.writable || !mapping.executable ||
        !vmm_query_page((uint64_t)__rodata_start, &mapping) || mapping.writable || mapping.executable ||
        !vmm_query_page((uint64_t)__data_start, &mapping) || !mapping.writable || mapping.executable ||
        !vmm_query_page(boot_info.hhdm + text_physical, &mapping) || mapping.writable || mapping.executable) {
        kernel_panic("Kernel permission verification failed");
    }
}

static uint64_t guarded_stack(uint64_t guard)
{
    struct page_mapping mapping;
    if (vmm_query_page(guard, &mapping)) {
        kernel_panic("Stack guard already mapped");
    }
    for (unsigned int i = 1; i <= 16; ++i) {
        uint64_t physical = pmm_alloc_page();
        if (physical == 0 || !vmm_map_page(guard + i * PAGE_SIZE, physical, true, false)) {
            kernel_panic("Cannot allocate guarded stack");
        }
    }
    return guard + 17 * PAGE_SIZE;
}

uint64_t vmm_stack_init(void)
{
    uint64_t top = guarded_stack(KERNEL_STACK_GUARD);
    uint64_t df = guarded_stack(KERNEL_STACK_GUARD + 0x20000);
    uint64_t nmi = guarded_stack(KERNEL_STACK_GUARD + 0x40000);
    uint64_t mc = guarded_stack(KERNEL_STACK_GUARD + 0x60000);
    arch_set_exception_stacks(df, nmi, mc, top);
    return top;
}

uint64_t vmm_kernel_root(void) { return root; }
uint64_t vmm_active_root(void)
{
    uint64_t value;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(value));
    return value;
}
void vmm_activate(uint64_t space)
{
    if (!space) { space = root; }
    if (space != vmm_active_root()) {
        __asm__ volatile ("mov %0, %%cr3" : : "r"(space) : "memory");
    }
}
uint64_t vmm_space_create(void)
{
    uint64_t space = new_table();
    if (!space) { return 0; }
    for (unsigned int i = 256; i < 512; ++i) {
        uint64_t entry = table_pointer(root)[i];
        if (entry & USER) { kernel_panic("User kernel subtree"); }
        table_pointer(space)[i] = entry;
    }
    return space;
}
bool vmm_user_map(uint64_t space, uint64_t address, uint64_t physical, bool writable, bool executable)
{
    if (!space || space == root || address < USER_MIN || address >= USER_END ||
        (address & 4095) || !physical || (physical & ~ADDRESS) || (writable && executable)) { return false; }
    uint64_t *table = table_pointer(space);
    for (int shift = 39; shift > 12; shift -= 9) {
        uint64_t *entry = &table[(address >> shift) & 511];
        if (!(*entry & PRESENT)) {
            uint64_t frames[3] = {0};
            unsigned int count = (unsigned int)(shift - 12) / 9;
            for (unsigned int i = 0; i < count; ++i) {
                frames[i] = new_table();
                if (!frames[i]) {
                    for (unsigned int j = 0; j < i; ++j) { if (!pmm_free_page(frames[j])) { kernel_panic("User table rollback"); } }
                    return false;
                }
            }
            for (unsigned int i = 0; i + 1 < count; ++i) {
                table_pointer(frames[i])[(address >> (shift - 9 * (int)(i + 1))) & 511] = frames[i + 1] | PRESENT | WRITE | USER;
            }
            table_pointer(frames[count - 1])[(address >> 12) & 511] = physical | PRESENT | USER | (writable ? WRITE : 0) | (executable ? 0 : NX);
            *entry = frames[0] | PRESENT | WRITE | USER;
            if (space == vmm_active_root()) { __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory"); }
            return true;
        }
        if ((*entry & (USER | HUGE)) != USER) { return false; }
        table = table_pointer(*entry & ADDRESS);
    }
    uint64_t *leaf = &table[(address >> 12) & 511];
    if (*leaf & PRESENT) { return false; }
    *leaf = physical | PRESENT | USER | (writable ? WRITE : 0) | (executable ? 0 : NX);
    if (space == vmm_active_root()) { __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory"); }
    return true;
}
/* Prune only privately owned lower-half tables; caller owns the leaf frame. */
static uint64_t *user_leaf(uint64_t space, uint64_t address, uint64_t **parents, uint64_t *frames)
{
    if (!space || space == root || address < USER_MIN || address >= USER_END || (address & 4095)) { return 0; }
    uint64_t *table = table_pointer(space);
    for (unsigned int i = 0; i < 3; ++i) {
        uint64_t *entry = &table[(address >> (39 - 9 * i)) & 511];
        if ((*entry & (PRESENT | USER | HUGE)) != (PRESENT | USER)) { return 0; }
        parents[i] = entry; frames[i] = *entry & ADDRESS;
        table = table_pointer(frames[i]);
    }
    uint64_t *leaf = &table[(address >> 12) & 511];
    return (*leaf & (PRESENT | USER)) == (PRESENT | USER) ? leaf : 0;
}
bool vmm_user_unmap(uint64_t space, uint64_t address)
{
    uint64_t *parents[3], frames[3];
    uint64_t *leaf = user_leaf(space, address, parents, frames);
    if (!leaf) { return false; }
    *leaf = 0;
    if (space == vmm_active_root()) { __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory"); }
    for (unsigned int n = 3; n > 0; --n) {
        unsigned int i = n - 1; bool empty = true;
        for (unsigned int j = 0; j < 512; ++j) {
            if (table_pointer(frames[i])[j] & PRESENT) { empty = false; break; }
        }
        if (!empty) { break; }
        *parents[i] = 0;
        if (!pmm_free_page(frames[i])) { kernel_panic("User empty table free"); }
    }
    return true;
}
bool vmm_user_protect(uint64_t space, uint64_t address, bool writable, bool executable)
{
    if (writable && executable) { return false; }
    uint64_t *parents[3], frames[3];
    uint64_t *leaf = user_leaf(space, address, parents, frames);
    if (!leaf) { return false; }
    *leaf = (*leaf & ~(WRITE | NX)) | (writable ? WRITE : 0) | (executable ? 0 : NX);
    if (space == vmm_active_root()) { __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory"); }
    return true;
}
bool vmm_user_query(uint64_t space, uint64_t address, struct page_mapping *mapping)
{
    if (!space || address < USER_MIN || address >= USER_END || !mapping || !query_root(space, address, mapping)) { return false; }
    return mapping->user;
}
static void destroy_tables(uint64_t physical, unsigned int level)
{
    uint64_t *table = table_pointer(physical);
    if (level > 1) {
        for (unsigned int i = 0; i < 512; ++i) {
            if (table[i] & PRESENT) {
                if (table[i] & HUGE) { kernel_panic("Huge user table"); }
                destroy_tables(table[i] & ADDRESS, level - 1);
            }
        }
    } else {
        for (unsigned int i = 0; i < 512; ++i) { if (table[i] & PRESENT) { kernel_panic("Owned user mapping remains"); } }
    }
    if (!pmm_free_page(physical)) { kernel_panic("Page table free"); }
}
void vmm_space_destroy(uint64_t space)
{
    if (!space || space == root || space == vmm_active_root()) { kernel_panic("Destroy active space"); }
    for (unsigned int i = 0; i < 256; ++i) {
        uint64_t entry = table_pointer(space)[i];
        if (entry & PRESENT) { destroy_tables(entry & ADDRESS, 3); }
    }
    if (!pmm_free_page(space)) { kernel_panic("PML4 free"); }
}
