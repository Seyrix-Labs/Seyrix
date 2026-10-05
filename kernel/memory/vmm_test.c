#include <seyrix/boot.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>

void vmm_self_test(void)
{
    const uint64_t address = UINT64_C(0xffffffffa0000000);
    uint64_t physical = pmm_alloc_page();
    struct page_mapping mapping;
    if (physical == 0 || vmm_query_page(address, &mapping) ||
        vmm_map_page(address, physical, true, true) ||
        vmm_map_page(address + 1, physical, true, false) ||
        vmm_map_page(UINT64_C(0x0000800000000000), physical, true, false) ||
        !vmm_map_page(address, physical, true, false) ||
        vmm_map_page(address, physical, true, false) ||
        !vmm_query_page(address + 37, &mapping) || mapping.physical != physical + 37 ||
        !mapping.writable || mapping.executable) {
        kernel_panic("VMM mapping/query/permissions self-test failed");
    }
    volatile uint64_t *test = (volatile uint64_t *)address;
    volatile uint64_t *direct = (volatile uint64_t *)(boot_info.hhdm + physical);
    *test = UINT64_C(0xcafef00d12345678);
    if (*direct != *test || !vmm_unmap_page(address) || vmm_query_page(address, &mapping) ||
        vmm_unmap_page(address) || !vmm_map_page(address, physical, false, false) ||
        !vmm_query_page(address, &mapping) || mapping.writable || mapping.executable ||
        *test != UINT64_C(0xcafef00d12345678) || !vmm_unmap_page(address) || !pmm_free_page(physical)) {
        kernel_panic("VMM unmap/remap/TLB self-test failed");
    }
    if (vmm_query_page(KERNEL_STACK_GUARD, &mapping)) {
        kernel_panic("Kernel stack guard present");
    }
    log_text("PASS: VMM map/unmap/query, alias access, remap, permissions, guard absent.\n");
}
