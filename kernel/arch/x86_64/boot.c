#include <seyrix/boot_checkpoint.h>
#include <stdint.h>
#include <limine.h>
#include <seyrix/arch.h>
#include <seyrix/panic.h>
#include <seyrix/boot.h>
#include <seyrix/log.h>
#include <seyrix/framebuffer.h>
#include <seyrix/vmm.h>
#include <stdbool.h>
__attribute__((used, section(".limine_requests")))
static volatile struct limine_firmware_type_request firmware_request = { .id=LIMINE_FIRMWARE_TYPE_REQUEST,.revision=0 };

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST, .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memory_request = {
    .id = LIMINE_MEMMAP_REQUEST, .revision = 0
};
__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST, .revision = 0
};
__attribute__((used, section(".limine_requests")))
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST, .revision = 0
};
uint64_t boot_rsdp;
__attribute__((used, section(".limine_requests")))
static volatile struct limine_kernel_address_request address_request = {
    .id = LIMINE_KERNEL_ADDRESS_REQUEST, .revision = 0
};
__attribute__((used, section(".limine_requests")))
static volatile struct limine_paging_mode_request paging_request = {
    .id = LIMINE_PAGING_MODE_REQUEST, .revision = 0,
    .mode = LIMINE_PAGING_MODE_X86_64_4LVL,
    .max_mode = LIMINE_PAGING_MODE_X86_64_4LVL,
    .min_mode = LIMINE_PAGING_MODE_X86_64_4LVL
};
__attribute__((used, section(".limine_requests")))
static volatile struct limine_internal_module hello_module = { .path = "/boot/initramfs.sxr", .cmdline = "seyrix-initramfs", .flags = LIMINE_INTERNAL_MODULE_REQUIRED };
__attribute__((used, section(".limine_requests")))
static volatile struct limine_internal_module *hello_modules[] = { (struct limine_internal_module *)&hello_module };
__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request module_request = { .id = LIMINE_MODULE_REQUEST, .revision = 1, .internal_module_count = 1, .internal_modules = (struct limine_internal_module **)hello_modules };
struct boot_info boot_info;
struct boot_module boot_initramfs;
extern char __kernel_start[], __kernel_end[];

static void require_reserved_pointer(const void *pointer, uint64_t length)
{
    uint64_t address = (uint64_t)pointer;
    if (address < boot_info.hhdm || length == 0 || address > UINT64_MAX - length) {
        kernel_panic("Invalid Limine metadata address");
    }
    uint64_t physical = address - boot_info.hhdm;
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        if (r->type == MEMORY_BOOTLOADER && physical >= r->base &&
            physical - r->base <= r->length && length <= r->length - (physical - r->base)) {
            return;
        }
    }
    /* Refuse to allocate from a map which labels live loader metadata usable.
     * All loader RAM stays reserved; no bootloader reclamation in Phase 1. */
    log_hex("Unreserved metadata address: ", address);
    log_hex("Unreserved metadata length: ", length);
    kernel_panic("Limine metadata outside reserved loader memory");
}
static void require_module_pointer(const void *pointer, uint64_t length)
{
    uint64_t address = (uint64_t)pointer;
    if (address < boot_info.hhdm || !length || address > UINT64_MAX - length ||
        !vmm_boot_range(address, length, boot_info.hhdm, false)) { kernel_panic("Invalid Limine module range"); }
    uint64_t physical = address - boot_info.hhdm;
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        if ((r->type == MEMORY_KERNEL_MODULES || r->type == MEMORY_BOOTLOADER) && physical >= r->base &&
            physical - r->base <= r->length && length <= r->length - (physical - r->base)) { return; }
    }
    kernel_panic("Limine module outside reserved module memory");
}

void boot_memory_init(void)
{
    boot_checkpoint(BOOT_RESPONSES,BOOT_ENTER);
    struct limine_memmap_response *memory = memory_request.response;
    struct limine_hhdm_response *hhdm = hhdm_request.response;
    struct limine_kernel_address_response *address = address_request.response;
    struct limine_paging_mode_response *paging = paging_request.response;
    struct limine_module_response *modules = module_request.response;
#if SEYRIX_TEST_MODE == 5
    memory = 0;
#elif SEYRIX_TEST_MODE == 6
    static struct limine_memmap_response malformed;
    memory = &malformed;
#endif
    if (!memory || !hhdm || !address || !paging) {
        kernel_panic("Missing required Limine response");
    }
    if (!modules) { kernel_panic("Missing Limine module response"); }
    log_hex("Limine module count: ", modules->module_count);
    log_hex("Limine module response revision: ", modules->revision);
    if (modules->module_count && modules->modules && modules->modules[0]) { log_hex("Limine module size: ", modules->modules[0]->size); }
    if (modules->revision > 2 || modules->module_count != 1 || !modules->modules || !modules->modules[0] || modules->modules[0]->size < 64 || !modules->modules[0]->address) { kernel_panic("Malformed native application module"); }
    if (memory->revision != 0 || hhdm->revision != 0 || address->revision != 0 || paging->revision != 0) {
        kernel_panic("Unsupported Limine response revision");
    }
    if (!memory->entries || memory->entry_count == 0 || memory->entry_count > BOOT_MAX_REGIONS) {
        kernel_panic("Malformed Limine memory map");
    }
    if (paging->mode != LIMINE_PAGING_MODE_X86_64_4LVL ||
        address->virtual_base != (uint64_t)__kernel_start ||
        (address->physical_base & 4095) != 0 ||
        hhdm->offset < UINT64_C(0xffff800000000000) || (hhdm->offset & 4095) != 0) {
        kernel_panic("Unsupported Limine address/paging response");
    }
    boot_info.hhdm = hhdm->offset;
    boot_info.kernel_physical = address->physical_base;
    boot_info.kernel_virtual = address->virtual_base;
    boot_info.count = memory->entry_count;
    uint64_t totals[8] = {0};
    for (uint64_t i = 0; i < memory->entry_count; ++i) {
        const struct limine_memmap_entry *entry = memory->entries[i];
        if (!entry || entry->length == 0 || entry->base > UINT64_MAX - entry->length ||
            entry->base + entry->length > UINT64_C(0x10000000000000) ||
            entry->type > MEMORY_FRAMEBUFFER ||
            entry->base + entry->length > UINT64_MAX - boot_info.hhdm) {
            kernel_panic("Malformed Limine memory-map entry");
        }
        boot_info.regions[i] = (struct memory_region){entry->base, entry->length, entry->type};
        for (uint64_t j = 0; j < i; ++j) {
            const struct memory_region *previous = &boot_info.regions[j];
            if (entry->base < previous->base + previous->length &&
                previous->base < entry->base + entry->length) {
                kernel_panic("Overlapping Limine memory-map entries");
            }
        }
        if (totals[entry->type] > UINT64_MAX - entry->length) {
            kernel_panic("Limine memory summary overflow");
        }
        totals[entry->type] += entry->length;
    }
    /* Keep every loader-owned region reserved. Require the kernel to be
     * described as executable/modules; never infer that a gap is usable. */
    uint64_t kernel_size = (uint64_t)__kernel_end - (uint64_t)__kernel_start;
    bool kernel_covered = false;
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        if (r->type == MEMORY_KERNEL_MODULES && address->physical_base >= r->base &&
            address->physical_base - r->base <= r->length &&
            kernel_size <= r->length - (address->physical_base - r->base)) {
            kernel_covered = true;
        }
    }
    if (!kernel_covered) {
        kernel_panic("Kernel missing from reserved memory map");
    }
    require_reserved_pointer(memory, sizeof(*memory));
    require_reserved_pointer(hhdm, sizeof(*hhdm));
    require_reserved_pointer(address, sizeof(*address));
    require_reserved_pointer(paging, sizeof(*paging));
    require_reserved_pointer(memory->entries, memory->entry_count * sizeof(*memory->entries));
    require_reserved_pointer(modules, sizeof(*modules));
    require_reserved_pointer(modules->modules, sizeof(*modules->modules));
    require_reserved_pointer(modules->modules[0], sizeof(*modules->modules[0]));
    require_module_pointer(modules->modules[0]->address, modules->modules[0]->size);
    boot_initramfs = (struct boot_module){modules->modules[0]->address, modules->modules[0]->size};
    for (uint64_t i = 0; i < memory->entry_count; ++i) {
        require_reserved_pointer(memory->entries[i], sizeof(*memory->entries[i]));
    }
    if (firmware_request.response) {
        require_reserved_pointer(firmware_request.response,sizeof(*firmware_request.response));
        boot_info.uefi=firmware_request.response->revision==0 && firmware_request.response->firmware_type==LIMINE_FIRMWARE_TYPE_UEFI64;
    }
    log_hex("Memory regions: ", boot_info.count);
    if (rsdp_request.response) {
        require_reserved_pointer(rsdp_request.response,sizeof(*rsdp_request.response));
        /* This kernel requests Limine base revision 3: RSDP is physical. */
        if (rsdp_request.response->revision == 0) {
            boot_rsdp = (uint64_t)rsdp_request.response->address;
        }
    }
    framebuffer_capture(framebuffer_request.response);
    if (!framebuffer_available()) { boot_checkpoint(BOOT_FRAMEBUFFER,BOOT_UNAVAILABLE); }
    static const char *const labels[8] = {
        "Usable bytes: ", "Reserved bytes: ", "ACPI reclaimable bytes: ", "ACPI NVS bytes: ",
        "Bad bytes: ", "Bootloader reserved bytes: ", "Kernel/modules bytes: ", "Framebuffer bytes: "
    };
    for (unsigned int i = 0; i < 8; ++i) {
        log_hex(labels[i], totals[i]);
    }
}

__attribute__((used, section(".limine_requests_start")))
static volatile LIMINE_REQUESTS_START_MARKER

__attribute__((used, section(".limine_requests")))
static volatile LIMINE_BASE_REVISION(3)

__attribute__((used, section(".limine_requests_end")))
static volatile LIMINE_REQUESTS_END_MARKER

_Noreturn void kernel_main(void);

_Noreturn void seyrix_entry(void)
{
    arch_disable_interrupts();
    boot_checkpoint(BOOT_HANDOFF,BOOT_ENTER);
#if SEYRIX_EARLY_FB
    if (LIMINE_BASE_REVISION_SUPPORTED) {
        framebuffer_probe_start(framebuffer_request.response,hhdm_request.response ? hhdm_request.response->offset : 0,memory_request.response);
    }
#endif
    framebuffer_boot_trace(2);
    (void)arch_serial_init();
    framebuffer_boot_trace(3);
    if (!LIMINE_BASE_REVISION_SUPPORTED) {
        kernel_panic("Limine base revision 3 unsupported");
    }
    boot_checkpoint(BOOT_HANDOFF,BOOT_DONE);
    boot_checkpoint(BOOT_FRAMEBUFFER,BOOT_ENTER);
#if SEYRIX_NO_FRAMEBUFFER
    framebuffer_early(0, hhdm_request.response ? hhdm_request.response->offset : 0, memory_request.response);
#else
    framebuffer_early(framebuffer_request.response, hhdm_request.response ? hhdm_request.response->offset : 0, memory_request.response);
#endif
    boot_checkpoint(BOOT_FRAMEBUFFER,framebuffer_available() ? BOOT_DONE : BOOT_UNAVAILABLE);
    framebuffer_boot_trace(4);
    kernel_main();
}
