#ifndef SEYRIX_BOOT_H
#define SEYRIX_BOOT_H
#include <stdint.h>
#define BOOT_MAX_REGIONS 512
enum memory_type {
    MEMORY_USABLE, MEMORY_RESERVED, MEMORY_ACPI_RECLAIMABLE, MEMORY_ACPI_NVS,
    MEMORY_BAD, MEMORY_BOOTLOADER, MEMORY_KERNEL_MODULES, MEMORY_FRAMEBUFFER
};
struct memory_region { uint64_t base, length, type; };
struct boot_info {
    uint64_t hhdm, kernel_physical, kernel_virtual, count;
    struct memory_region regions[BOOT_MAX_REGIONS];
};
struct boot_module { const void *address; uint64_t size; };
extern struct boot_info boot_info;
extern struct boot_module boot_initramfs;
extern uint64_t boot_rsdp;
void boot_memory_init(void);
#endif
