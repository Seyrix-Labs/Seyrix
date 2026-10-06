#include <seyrix/process.h>
#include <seyrix/scheduler.h>
#include <seyrix/arch.h>
#include <seyrix/panic.h>
#include <seyrix/boot.h>
#include <seyrix/cpu.h>
#include <seyrix/log.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>
#include <seyrix/irq.h>
#include <seyrix/time.h>
#include <seyrix/sync.h>
#include <seyrix/framebuffer.h>
#include <seyrix/elf.h>
#include <seyrix/syscall.h>
#include <seyrix/initramfs.h>
#include <seyrix/tty.h>
#include <seyrix/keyboard.h>
#include <seyrix/usb.h>
#include <seyrix/acpi.h>
#include <seyrix/pci.h>
#include <seyrix/ioapic.h>

static _Noreturn void phase1_on_stack(void)
{
    log_text("Kernel stack protection initialized.\n");
#ifdef SEYRIX_REGRESSION
    pmm_self_test();
    vmm_self_test();
#endif
#if SEYRIX_TEST_MODE == 1
    __asm__ volatile ("xor %%edx, %%edx; mov $1, %%eax; xor %%ecx, %%ecx; div %%rcx" : : : "rax", "rcx", "rdx");
#elif SEYRIX_TEST_MODE == 2
    __asm__ volatile ("ud2");
#elif SEYRIX_TEST_MODE == 3
    *(volatile uint64_t *)UINT64_C(0xffffffffa0000000) = 1;
#elif SEYRIX_TEST_MODE == 4
    *(volatile uint64_t *)(KERNEL_STACK_GUARD + 2048) = 1;
#elif SEYRIX_TEST_MODE == 8
    /* First stack access faults; delivery itself faults on the guard. #DF
     * must reach its IST rather than reset/triple-fault. No return path. */
    __asm__ volatile ("mov %0, %%rsp; pushq $0; ud2" : : "r"(KERNEL_STACK_GUARD + 32) : "memory");
#elif SEYRIX_TEST_MODE == 9 || SEYRIX_TEST_MODE == 10
    uint64_t physical = pmm_alloc_page();
    if (physical == 0 || !vmm_map_page(UINT64_C(0xffffffffa0000000), physical,
                                     SEYRIX_TEST_MODE == 10, false)) {
        kernel_panic("Permission fault test setup failed");
    }
#if SEYRIX_TEST_MODE == 9
    *(volatile uint64_t *)UINT64_C(0xffffffffa0000000) = 1;
#else
    *(volatile uint8_t *)UINT64_C(0xffffffffa0000000) = 0xc3;
    __asm__ volatile ("call *%0" : : "r"(UINT64_C(0xffffffffa0000000)) : "memory");
#endif
#endif
    log_text("Phase 1 foundations initialized.\n");
    if (arch_irq_enabled()) { kernel_panic("Interrupts enabled before initialization"); }
    const struct irq_controller *controller = arch_interrupt_controller_init();
    log_text("Interrupt controller initialized.\n");
    irq_init(controller);
    log_text("IRQ subsystem initialized.\n");
#if SEYRIX_PHASE6B2
    phase6b2_self_test();
    for (;;) { arch_idle_wait(); }
#endif
#if SEYRIX_PHASE6B1
    phase6b1_self_test();
    log_text("PASS: Phase6B1 complete.\n");
    for (;;) { arch_idle_wait(); }
#endif
#if SEYRIX_TEST_MODE == 12
    __asm__ volatile ("int $48" : : : "memory");
#endif
#ifdef SEYRIX_REGRESSION
    phase2_self_test();
#else
    if (!timer_init()) { kernel_panic("Timer initialization"); }
#endif
    log_text("Timer initialized.\n");
    if (arch_irq_enabled()) { kernel_panic("Interrupts enabled before timer ready"); }
    log_text("PASS: IF clear through Phase 2 initialization.\n");
    arch_irq_enable();
    log_text("Interrupts enabled.\n");
#ifdef SEYRIX_REGRESSION
    phase2_live_test();
#endif
    log_text("Phase 2 complete.\n");
#ifdef SEYRIX_REGRESSION
    process_basic_test();
#endif
    arch_syscall_init();
    scheduler_init();
#ifndef SEYRIX_REGRESSION
    scheduler_enable_preemption();
    if (!initramfs_mount(boot_initramfs.address,(size_t)boot_initramfs.size)) { kernel_panic("Initramfs mount"); }
    tty_init(); keyboard_init();
    bool ps2_present = ps2_keyboard_init();
    if (ps2_present) { log_text("TTY and IRQ1 keyboard initialized.\n"); }
    else { log_text("PS/2 keyboard unavailable; attempting USB.\n"); }
    log_hex("Phase6A PMM before USB: ",pmm_free_count());
    bool usb_present = usb_init();
    log_hex("Phase6A PMM after USB: ",pmm_free_count());
    /* Retain USB stages/failure details on physical framebuffer until shell
     * output scrolls them. Legacy-only welcome layout stays unchanged. */
    if (!usb_present) { tty_clear(); }
    if (!usb_present && !ps2_present) { tty_write("USB: no xHCI controller; keyboard unavailable.\n",45); }
    uint64_t interactive_baseline = pmm_free_count();
    struct process *shell = process_create(); struct file *file = 0; uint64_t entry;
    if (!shell || vfs_open("/bin/sh",&file) || !elf_load_file(shell,file,&entry)) { kernel_panic("Shell ELF load"); }
    vfs_close(file);
    shell->parent_pid = UINT64_MAX;
    if (!thread_create_user(shell,entry)) { kernel_panic("Shell thread"); }
    irq_state wait_flags = arch_irq_save();
    while (!shell->terminated) { shell->waiter = thread_current_id(); thread_block_locked(); }
    int64_t shell_status = shell->fault_vector ? 128 + (int64_t)shell->fault_vector : shell->exit_status;
    shell->parent_pid = 0; shell->waiter = 0; thread_reap(); process_reap();
    log_hex("Phase5C shell status: ",(uint64_t)shell_status);
    log_hex("Phase5C PMM baseline: ",interactive_baseline);
    log_hex("Phase5C PMM final: ",pmm_free_count());
    log_hex("Phase5C open handles final: ",vfs_open_count());
    log_hex("Phase5C keyboard IRQs: ",irq_ack_count(1));
    log_hex("Phase5C keyboard dropped: ",keyboard_dropped());
    usb_stats();
    log_hex("Phase5C timer ticks: ",kernel_ticks());
    log_hex("Phase5C stdin blocks: ",tty_blocks());
    log_hex("Phase5C stdin blocked ticks: ",tty_block_ticks());
    log_hex("Phase5C process slots final: ",process_live_count());
    log_hex("Phase5C thread slots final: ",thread_live_count());
    process_interactive_stats();
    log_hex("Phase5C invariant failures: ",0);
    if (shell_status || pmm_free_count()!=interactive_baseline || vfs_open_count() || process_live_count()) { kernel_panic("Interactive lifecycle recovery"); }
    log_text("Phase5C interactive session recovered.\n");
    arch_irq_restore(wait_flags);
    thread_block(); kernel_panic("Interactive bootstrap resumed");
#endif
    scheduler_self_test();
    process_self_test();
    {
        if (!initramfs_mount(boot_initramfs.address, (size_t)boot_initramfs.size)) { kernel_panic("Initramfs validation/mount"); }
        log_text("PASS: Phase5B validated initramfs mounted at root.\n");
        filesystem_self_test();
        elf_self_test();
        uint64_t baseline = pmm_free_count(), pid = 0, faults_before = process_user_fault_count();
        for (unsigned int cycle = 0; cycle < 20; ++cycle) {
            uint64_t entry;
            struct process *hello = process_create();
            if (!hello) { kernel_panic("Native ELF process allocation"); }
            pid = hello->pid;
            struct file *executable = 0;
            if (vfs_open("/bin/abihello", &executable) || !elf_load_file(hello, executable, &entry)) { kernel_panic("Native ELF validation/load"); }
            vfs_close(executable);
            if (!thread_create_user(hello, entry)) { kernel_panic("Native ELF user thread"); }
            uint64_t deadline = kernel_ticks() + 100;
            while (!hello->terminated) { if (kernel_ticks() > deadline) { kernel_panic("Native ELF exit timeout"); } thread_yield(); }
            if (hello->exit_status != 0) { kernel_panic("Native ELF exit status"); }
            thread_reap(); process_reap();
            if (pmm_free_count() != baseline) { kernel_panic("Native ELF PMM recovery"); }
        }
        uint64_t final = pmm_free_count(), syscall_total = syscall_count();
        if (final != baseline || syscall_total != 240 || process_user_fault_count() != faults_before) { kernel_panic("Native ELF lifecycle verification"); }
        log_text("PASS: Phase5A SYS_exit deferred reap and exact PMM recovery.\n");
        log_hex("Phase5A lifecycle cycles: ", 20);
        log_hex("Phase5A syscall count: ", syscall_total);
        log_hex("Phase5A PID: ", pid);
        log_hex("Phase5A PMM baseline: ", baseline); log_hex("Phase5A PMM final: ", final);
        log_hex("Phase5A contained user faults: ", process_user_fault_count() - faults_before);
        uint64_t file_calls_before = syscall_count();
        for (unsigned int cycle = 0; cycle < 20; ++cycle) {
            struct process *p = process_create(); struct file *executable = 0; uint64_t entry;
            if (!p || vfs_open("/bin/filetest", &executable) || !elf_load_file(p, executable, &entry)) { kernel_panic("Filetest load"); }
            vfs_close(executable);
            if (!thread_create_user(p, entry)) { kernel_panic("Filetest thread"); }
            uint64_t deadline = kernel_ticks() + 100;
            while (!p->terminated) { if (kernel_ticks() > deadline) { kernel_panic("Filetest timeout"); } thread_yield(); }
            if (p->exit_status || process_user_fault_count() != faults_before) { log_hex("Filetest failed source line: ", (uint64_t)p->exit_status); kernel_panic("Filetest assertion"); }
            thread_reap(); process_reap();
            if (pmm_free_count() != baseline || vfs_open_count()) { kernel_panic("Filetest resource leak"); }
        }
        log_text("PASS: Phase5B filetest 20 production syscall cycles with exact PMM and handle recovery.\n");
        log_hex("Phase5B PMM baseline: ", baseline); log_hex("Phase5B PMM final: ", pmm_free_count());
        log_hex("Phase5B open handles final: ", vfs_open_count());
        log_hex("Phase5B cycles: ", 20);
        log_hex("Phase5B syscall count: ", syscall_count() - file_calls_before);
        log_hex("Phase5B contained user faults: ", process_user_fault_count() - faults_before);
    }
    framebuffer_boot_message();
    log_text("Entering kernel idle loop.\n");
    thread_block();
    kernel_panic("Bootstrap unexpectedly resumed");
}

_Noreturn void kernel_main(void)
{
#ifdef SEYRIX_TEST_PANIC
    kernel_panic("Phase 0 panic self-test");
#endif
    log_text("Seyrix Kernel\nArchitecture: x86_64\nKernel initialization started.\n");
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
    acpi_init(boot_rsdp);
    pci_config_init();

    uint64_t stack = vmm_stack_init();
    arch_enter_stack(stack, phase1_on_stack);
}


