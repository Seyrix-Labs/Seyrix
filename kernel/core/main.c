#include <calyx/arch.h>
#include <calyx/panic.h>
#include <calyx/boot.h>
#include <calyx/cpu.h>
#include <calyx/log.h>
#include <calyx/pmm.h>
#include <calyx/vmm.h>

static _Noreturn void phase1_on_stack(void)
{
    log_text("Kernel stack protection initialized.\n");
    pmm_self_test();
    vmm_self_test();
#if CALYX_TEST_MODE == 1
    __asm__ volatile ("xor %%edx, %%edx; mov $1, %%eax; xor %%ecx, %%ecx; div %%rcx" : : : "rax", "rcx", "rdx");
#elif CALYX_TEST_MODE == 2
    __asm__ volatile ("ud2");
#elif CALYX_TEST_MODE == 3
    *(volatile uint64_t *)UINT64_C(0xffffffffa0000000) = 1;
#elif CALYX_TEST_MODE == 4
    *(volatile uint64_t *)(KERNEL_STACK_GUARD + 2048) = 1;
#elif CALYX_TEST_MODE == 8
    /* First stack access faults; delivery itself faults on the guard. #DF
     * must reach its IST rather than reset/triple-fault. No return path. */
    __asm__ volatile ("mov %0, %%rsp; pushq $0; ud2" : : "r"(KERNEL_STACK_GUARD + 32) : "memory");
#elif CALYX_TEST_MODE == 9 || CALYX_TEST_MODE == 10
    uint64_t physical = pmm_alloc_page();
    if (physical == 0 || !vmm_map_page(UINT64_C(0xffffffffa0000000), physical,
                                     CALYX_TEST_MODE == 10, false)) {
        kernel_panic("Permission fault test setup failed");
    }
#if CALYX_TEST_MODE == 9
    *(volatile uint64_t *)UINT64_C(0xffffffffa0000000) = 1;
#else
    *(volatile uint8_t *)UINT64_C(0xffffffffa0000000) = 0xc3;
    __asm__ volatile ("call *%0" : : "r"(UINT64_C(0xffffffffa0000000)) : "memory");
#endif
#endif
    log_text("Phase 1 complete; halting CPU.\n");
    arch_halt();
}

_Noreturn void kernel_main(void)
{
#ifdef CALYX_TEST_PANIC
    kernel_panic("Phase 0 panic self-test");
#endif
    if (!arch_serial_write("Calyx Kernel\n"
                           "Architecture: x86_64\n"
                           "Kernel initialization started.\n")) {
        kernel_panic("Serial output timed out");
    }
    arch_gdt_init();
    log_text("GDT initialized.\n");
    arch_tss_init();
    log_text("TSS initialized.\n");
    arch_idt_init();
    log_text("IDT initialized.\nException handlers installed.\n");
    boot_memory_init();
    log_text("Memory map validated.\n");
    pmm_init();
    log_text("Physical memory manager initialized.\n");
    vmm_init();
    log_text("Paging initialized.\n");
    uint64_t stack = vmm_stack_init();
    arch_enter_stack(stack, phase1_on_stack);
}
