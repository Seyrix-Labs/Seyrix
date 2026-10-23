#include <seyrix/boot_checkpoint.h>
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
#include <seyrix/xhci.h>
#include <seyrix/acpi.h>
#include <seyrix/pci.h>
#include <seyrix/ioapic.h>
#include <seyrix/nvme.h>
#include <seyrix/dma.h>
#include <seyrix/ahci.h>
#include <seyrix/virtio_block.h>
#include <seyrix/storage.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/display.h>
#ifdef SEYRIX_DISPLAY_TEST
#include <seyrix/display_test.h>
#endif
#if defined(SEYRIX_VIRTIO_GPU_TEST) || defined(SEYRIX_VIRTIO_GPU_PRODUCTION)
#include <seyrix/virtio_gpu.h>
#endif

#if !defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
static _Noreturn void phase1_on_stack(void)
{
    boot_checkpoint(BOOT_STACK,BOOT_DONE);
    framebuffer_boot_trace(21);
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
    framebuffer_boot_trace(40);
    boot_checkpoint(BOOT_INTERRUPTS,BOOT_ENTER);
    const struct irq_controller *controller = arch_interrupt_controller_init();
    framebuffer_boot_trace(41);
    log_text("Interrupt controller initialized.\n");
    irq_init(controller);
    boot_checkpoint(BOOT_INTERRUPTS,BOOT_DONE);
    framebuffer_boot_trace(42);
    log_text("IRQ subsystem initialized.\n");
    framebuffer_probe_stage(10);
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
    boot_checkpoint(BOOT_TIMER,BOOT_ENTER);
    phase2_self_test();
#else
    framebuffer_boot_trace(43);
    boot_checkpoint(BOOT_TIMER,BOOT_ENTER);
    if (!timer_init()) { kernel_panic("Timer initialization"); }
#endif
    framebuffer_boot_trace(44);
    boot_checkpoint(BOOT_TIMER,BOOT_DONE);
    log_text("Timer initialized.\n");
    latency_clock_init();
    if (arch_irq_enabled()) { kernel_panic("Interrupts enabled before timer ready"); }
    log_text("PASS: IF clear through Phase 2 initialization.\n");
    arch_irq_enable();
    framebuffer_boot_trace(45);
    log_text("Interrupts enabled.\n");
    /* IF alone does not prove timer delivery. No scheduler or submitted DMA
     * may depend on IRQ0 until one actual delivered period is observed. */
    boot_checkpoint(BOOT_IRQ_LIVE,BOOT_ENTER);
    uint64_t first_tick=kernel_ticks();
    for (unsigned int attempts=0; attempts<100000000u && kernel_ticks()==first_tick; ++attempts) {
        __asm__ volatile("pause":::"memory");
    }
    if (kernel_ticks()==first_tick) { kernel_panic("Boot timer IRQ delivery unavailable"); }
    boot_checkpoint(BOOT_IRQ_LIVE,BOOT_DONE);
#ifdef SEYRIX_REGRESSION
    phase2_live_test();
#endif
    framebuffer_boot_trace(22);
    log_text("Phase 2 complete.\n");
    framebuffer_probe_stage(11);
#ifdef SEYRIX_REGRESSION
    process_basic_test();
#endif
#if !defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) && !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
    framebuffer_startup_checkpoint(1);
    arch_syscall_init();
    framebuffer_startup_checkpoint(2);
    framebuffer_startup_checkpoint(3);
#endif
    framebuffer_boot_trace(23);
    boot_checkpoint(BOOT_SCHEDULER,BOOT_ENTER);
    scheduler_init();
#ifdef SEYRIX_VIRTIO_GPU_TEST
    if (!virtio_gpu_test_boot()) { kernel_panic("VirtIO-GPU isolated QEMU profile failed"); }
    log_text("VirtIO-GPU test completed; entering idle loop.\n");
    for (;;) { arch_idle_wait(); }
#else
#ifdef SEYRIX_VIRTIO_GPU_PRODUCTION
    if (!virtio_gpu_init()) {
        log_text("VirtIO-GPU opt-in blocked by the ownership gate; Standard VGA remains active.\n");
    }
#endif
#ifdef SEYRIX_DISPLAY_TEST
    display_test_boot();
#endif
    boot_checkpoint(BOOT_SCHEDULER,BOOT_DONE);
    framebuffer_boot_trace(24);
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    scheduler_enable_preemption();
    tty_init(); keyboard_init();
    log_text("USB WRITE EXPERIMENTAL build: no initramfs mount, shell, or syscall initialization.\n");
    boot_checkpoint(BOOT_USB,BOOT_ENTER);
    bool experimental_usb=usb_init();
    boot_checkpoint(BOOT_USB,experimental_usb ? BOOT_DONE : BOOT_UNAVAILABLE);
    if (experimental_usb && usb_storage_experimental_run()) {
        log_text("USB WRITE EXPERIMENTAL transaction completed. Idle until reboot; no restoration path is present.\n");
    } else {
        log_text("USB WRITE EXPERIMENTAL transaction rejected or outcome unknown. Idle until reboot.\n");
    }
    for (;;) { arch_idle_wait(); }
#elif defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER)
    scheduler_enable_preemption();
    log_text("USB READ-ONLY REBOOT VERIFIER build: no filesystem, block registry, shell, syscall, or write path.\n");
    boot_checkpoint(BOOT_USB,BOOT_ENTER);
    bool verifier_usb=usb_init();
    boot_checkpoint(BOOT_USB,verifier_usb ? BOOT_DONE : BOOT_UNAVAILABLE);
    (void)usb_storage_reboot_verify_run(boot_initramfs.address,(size_t)boot_initramfs.size);
    for (;;) { arch_idle_wait(); }
#elif defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
    scheduler_enable_preemption();
    tty_init();
    log_text("SEYRIX PHASE 8B.5 USB PREFLIGHT -- READ ONLY; NO WRITE OR FLUSH PATH\n");
    log_text("USB preflight diagnostic: block registry, filesystems, physical authorization and recovery are absent.\n");
    boot_checkpoint(BOOT_USB,BOOT_ENTER);
    bool preflight_usb=usb_init();
    boot_checkpoint(BOOT_USB,preflight_usb ? BOOT_DONE : BOOT_UNAVAILABLE);
    xhci_storage_physical_preflight_run();
    for (;;) { arch_idle_wait(); }
#else
    framebuffer_startup_checkpoint(4);
#if SEYRIX_PHASE7C3
    scheduler_enable_preemption();
    uint64_t before=pmm_free_count(), tables=vmm_table_allocations();
    struct pci_irq_accounting irq_before,irq_after; pci_interrupt_accounting(&irq_before);
    uint64_t mappings=pci_bar_mapping_pages();
    boot_checkpoint(BOOT_VIRTIO,BOOT_ENTER);
    virtio_block_init();
    boot_checkpoint(BOOT_VIRTIO,BOOT_DONE);
    if (!storage_readtest()) { kernel_panic("VirtIO shared readtest"); }
    virtio_block_shutdown();
    pci_interrupt_accounting(&irq_after);
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { if (block_at(i)) { kernel_panic("VirtIO registry retirement"); } }
    if (pmm_free_count()+vmm_table_allocations()-tables!=before || dma_live_pages() || dma_quarantined_pages() ||
        irq_after.live!=irq_before.live || pci_bar_mapping_pages()!=mappings || thread_live_count()!=2 || process_live_count() || vfs_open_count()) { kernel_panic("VirtIO ownership accounting"); }
    log_text("PASS: Phase7C3 exact PMM/DMA/IRQ/thread/block recovery.\n");
    for (;;) { arch_idle_wait(); }
#endif
#if SEYRIX_PHASE7A || SEYRIX_PHASE7C1
    scheduler_enable_preemption();
    uint64_t storage_before=pmm_free_count(), storage_tables=vmm_table_allocations();
    boot_checkpoint(BOOT_NVME,BOOT_ENTER);
    nvme_init();
    boot_checkpoint(BOOT_NVME,BOOT_DONE);
#if SEYRIX_PHASE7C1
    boot_checkpoint(BOOT_AHCI,BOOT_ENTER);
    ahci_init();
    boot_checkpoint(BOOT_AHCI,BOOT_DONE);
#endif
    storage_self_test();
    ahci_shutdown();
    struct shutdown_result storage_shutdown=nvme_shutdown();
    if (storage_shutdown.state!=SHUTDOWN_SUCCESS || !nvme_regression_retire()) { kernel_panic("Storage regression quiesce/retirement"); }
    uint64_t retained=vmm_table_allocations()-storage_tables;
    log_hex("Phase7A PMM baseline: ",storage_before); log_hex("Phase7A PMM final: ",pmm_free_count());
    log_hex("Phase7A retained architecture tables: ",retained);
    log_hex("Phase7A DMA final: ",dma_live_pages()); log_hex("Phase7A DMA quarantine final: ",dma_quarantined_pages());
    struct pci_irq_accounting storage_irqs; pci_interrupt_accounting(&storage_irqs);
    log_hex("Phase7A IRQ handles final: ",storage_irqs.live);
    log_hex("Phase7A processes final: ",process_live_count()); log_hex("Phase7A file handles final: ",vfs_open_count());
    log_hex("Phase7A threads final: ",thread_live_count());
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { if (block_at(i)) { kernel_panic("Storage registry recovery"); } }
    if (pmm_free_count()+retained!=storage_before || dma_live_pages() || dma_quarantined_pages() || storage_irqs.live || process_live_count() || vfs_open_count() || thread_live_count()!=2) { kernel_panic("Storage ownership accounting"); }
    log_hex("Phase7A invariants failed: ",0);
    log_text("PASS: Phase7A storage complete.\n");
#if SEYRIX_PHASE7C1
    log_text("PASS: Phase7C1 storage complete.\n");
#endif
    for (;;) { arch_idle_wait(); }
#endif
#ifndef SEYRIX_REGRESSION
    framebuffer_startup_checkpoint(5);
    scheduler_enable_preemption();
#ifdef SEYRIX_STORAGE_IDENTITY
    /* Establish visible output before any storage/keyboard initialization.
     * A controller stall must leave progress, rather than a cleared screen. */
    boot_checkpoint(BOOT_TTY,BOOT_ENTER);
    tty_init();
    boot_checkpoint(BOOT_TTY,BOOT_DONE);
    framebuffer_boot_trace(27);
#ifdef SEYRIX_AUTH_DIAGNOSTIC
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
    static const char starting[]="PHASE 7D ISOLATED ACCEPTANCE BOOT -- DISARMED; READ-ONLY UNTIL CONFIRMED\nConsole ready; starting AHCI discovery/IDENTIFY.\n";
#elif defined(SEYRIX_PARTITION_PREFLIGHT)
    static const char starting[]="PHASE 7D READ-ONLY PREFLIGHT BOOT -- NO DISK WRITE OR FLUSH\nConsole ready; starting AHCI discovery/IDENTIFY.\n";
#else
    static const char starting[]="PHASE 7D IDENTIFY-ONLY BOOT -- NO DISK WRITE OR FLUSH\nConsole ready; starting AHCI discovery/IDENTIFY.\n";
#endif
    tty_write(starting,sizeof(starting)-1);
#endif
    framebuffer_boot_trace(25);
    boot_checkpoint(BOOT_AHCI,BOOT_ENTER);
    ahci_init();
    boot_checkpoint(BOOT_AHCI,BOOT_DONE);
    framebuffer_boot_trace(26);
#ifdef SEYRIX_AUTH_DIAGNOSTIC
    static const char identified[]="AHCI initialization returned; starting keyboard setup.\n";
    tty_write(identified,sizeof(identified)-1);
    framebuffer_boot_trace(28);
    boot_checkpoint(BOOT_KEYBOARD,BOOT_ENTER);
    keyboard_init();
    boot_checkpoint(BOOT_KEYBOARD,BOOT_DONE);
    framebuffer_boot_trace(29);
    bool ps2_ready=ps2_keyboard_init();
    static const char ps2_pass[]="PS2 initialization returned: ready. Starting USB keyboard setup.\n";
    static const char ps2_fail[]="PS2 initialization returned: unavailable. Starting USB keyboard setup.\n";
    tty_write(ps2_ready ? ps2_pass : ps2_fail,ps2_ready ? sizeof(ps2_pass)-1 : sizeof(ps2_fail)-1);
    framebuffer_boot_trace(30);
    (void)usb_init();
    framebuffer_boot_trace(31);
    static const char usb_done[]="USB initialization returned; generating authorization report.\n";
    tty_write(usb_done,sizeof(usb_done)-1);
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
    ahci_physical_acceptance();
#else
    ahci_authorization_report();
#endif
    framebuffer_boot_trace(36);
    /* No shell: scheduler idle sleeps with IRQs enabled. */
    thread_block();
    kernel_panic("Authorization review bootstrap resumed");
#else
    ahci_identity_report();
    for (;;) { arch_idle_wait(); }
#endif
#endif
#ifndef SEYRIX_USB_STORAGE_READONLY_DIAGNOSTIC
    boot_checkpoint(BOOT_NVME,BOOT_ENTER);
    nvme_init();
    boot_checkpoint(BOOT_NVME,BOOT_DONE);
    framebuffer_startup_checkpoint(6);
    boot_checkpoint(BOOT_AHCI,BOOT_ENTER);
    ahci_init();
    boot_checkpoint(BOOT_AHCI,BOOT_DONE);
    boot_checkpoint(BOOT_VIRTIO,BOOT_ENTER);
    virtio_block_init();
    boot_checkpoint(BOOT_VIRTIO,BOOT_DONE);
#else
    log_text("USB-only read-only diagnostic: NVMe, AHCI and VirtIO block initialization disabled.\n");
#endif
    boot_checkpoint(BOOT_VFS,BOOT_ENTER);
    if (!initramfs_mount(boot_initramfs.address,(size_t)boot_initramfs.size)) { kernel_panic("Initramfs mount"); }
    boot_checkpoint(BOOT_VFS,BOOT_DONE);
    framebuffer_startup_checkpoint(7);
    framebuffer_startup_checkpoint(8);
    boot_checkpoint(BOOT_TTY,BOOT_ENTER);
    tty_init();
    boot_checkpoint(BOOT_TTY,BOOT_DONE);
    framebuffer_startup_checkpoint(12);
    boot_checkpoint(BOOT_KEYBOARD,BOOT_ENTER);
    keyboard_init();
    boot_checkpoint(BOOT_KEYBOARD,BOOT_DONE);
    framebuffer_startup_checkpoint(13);
    bool ps2_present = ps2_keyboard_init();
    framebuffer_startup_checkpoint(14);
    if (ps2_present) { log_text("TTY and IRQ1 keyboard initialized.\n"); }
    else { log_text("PS/2 keyboard unavailable; attempting USB.\n"); }
    log_hex("Phase6A PMM before USB: ",pmm_free_count());
    framebuffer_startup_checkpoint(15);
    boot_checkpoint(BOOT_USB,BOOT_ENTER);
    bool usb_present = usb_init();
    boot_checkpoint(BOOT_USB,usb_present ? BOOT_DONE : BOOT_UNAVAILABLE);
#ifdef SEYRIX_PHYSICAL_WRITE
    ahci_physical_writetest();
    for (;;) { arch_idle_wait(); }
#endif
#ifdef SEYRIX_PHASE7D
    storage_writetest();
    for (;;) { arch_idle_wait(); }
#endif
    framebuffer_startup_checkpoint(16);
    log_hex("Phase6A PMM after USB: ",pmm_free_count());
    /* Retain USB stages/failure details on physical framebuffer until shell
     * output scrolls them. Legacy-only welcome layout stays unchanged. */
    framebuffer_startup_checkpoint(17);
    if (!usb_present) {
#if !SEYRIX_NVME_DIAGNOSTIC
        tty_clear();
#endif
    }
    framebuffer_startup_checkpoint(18);
    if (!usb_present && !ps2_present) { tty_write("USB: no xHCI controller; keyboard unavailable.\n",45); }
    uint64_t interactive_baseline = pmm_free_count();
    framebuffer_startup_checkpoint(19);
    boot_checkpoint(BOOT_USERSPACE,BOOT_ENTER);
    struct process *shell = process_create(); struct file *file = 0; uint64_t entry;
    if (!shell || vfs_open("/bin/sh",&file) || !elf_load_file(shell,file,&entry)) { kernel_panic("Shell ELF load"); }
    vfs_close(file);
    /* The trusted initial shell owns administration; ordinary children do not. */
    shell->capabilities = PROCESS_CAP_ALL;
    framebuffer_startup_checkpoint(20);
    shell->parent_pid = UINT64_MAX;
    framebuffer_startup_checkpoint(21);
    boot_checkpoint_shell(shell->pid);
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
    ipc_report();
    log_hex("Phase5C invariant failures: ",0);
    if (shell_status || pmm_free_count()!=interactive_baseline || vfs_open_count() || process_live_count()) { kernel_panic("Interactive lifecycle recovery"); }
    log_text("Phase5C interactive session recovered.\n");
    arch_irq_restore(wait_flags);
    thread_block(); kernel_panic("Interactive bootstrap resumed");
#endif
    scheduler_self_test();
    process_self_test();
    {
        boot_checkpoint(BOOT_VFS,BOOT_ENTER);
    if (!initramfs_mount(boot_initramfs.address, (size_t)boot_initramfs.size)) { kernel_panic("Initramfs validation/mount"); }
        boot_checkpoint(BOOT_VFS,BOOT_DONE);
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
#ifdef SEYRIX_REGRESSION
    syscall_worker_lifetime_test();
    ipc_lifecycle_test();
#endif
    framebuffer_boot_message();
    log_text("Entering kernel idle loop.\n");
    thread_block();
    kernel_panic("Bootstrap unexpectedly resumed");
#endif
#endif
}
#endif

#if defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
void framebuffer_ownership_diagnostic_run(void);

_Noreturn void kernel_main(void)
{
    log_text("SEYRIX Phase 9G.5B read-only framebuffer ownership diagnostic.\n");
    arch_gdt_init();
    arch_diagnostic_idt_init();
    arch_tss_init();
    arch_idt_init();
    boot_memory_init();
    pmm_init();
    vmm_init();
    acpi_init(boot_rsdp);
    pci_config_init();
    arch_enter_stack(vmm_stack_init(), framebuffer_ownership_diagnostic_run);
}
#else
_Noreturn void kernel_main(void)
{
#ifdef SEYRIX_TEST_PANIC
    kernel_panic("Phase 0 panic self-test");
#endif
    log_text("Seyrix Kernel\nArchitecture: x86_64\nKernel initialization started.\n");
    framebuffer_boot_trace(5);
    boot_checkpoint(BOOT_GDT,BOOT_ENTER);
    arch_gdt_init();
    boot_checkpoint(BOOT_GDT,BOOT_DONE);
    framebuffer_boot_trace(6);
    boot_checkpoint(BOOT_IDT_EARLY,BOOT_ENTER);
    arch_diagnostic_idt_init();
    boot_checkpoint(BOOT_IDT_EARLY,BOOT_DONE);
    log_text("GDT initialized.\n");
    framebuffer_boot_trace(7);
    boot_checkpoint(BOOT_TSS,BOOT_ENTER);
    arch_tss_init();
    boot_checkpoint(BOOT_TSS,BOOT_DONE);
    framebuffer_boot_trace(8);
    log_text("TSS initialized.\n");
    framebuffer_boot_trace(9);
    boot_checkpoint(BOOT_IDT,BOOT_ENTER);
    arch_idt_init();
    boot_checkpoint(BOOT_IDT,BOOT_DONE);
    framebuffer_boot_trace(10);
    log_text("IDT initialized.\nException handlers installed.\n");
    framebuffer_probe_stage(4);
    framebuffer_boot_trace(11);
    boot_checkpoint(BOOT_RESPONSES,BOOT_ENTER);
    boot_memory_init();
    boot_checkpoint(BOOT_RESPONSES,BOOT_DONE);
    framebuffer_boot_trace(12);
    log_text("Memory map validated.\n");
    framebuffer_probe_stage(5);
    framebuffer_boot_trace(13);
    boot_checkpoint(BOOT_PMM,BOOT_ENTER);
    pmm_init();
    display_init();
    boot_checkpoint(BOOT_PMM,BOOT_DONE);
    log_text("Physical memory manager initialized.\n");
    framebuffer_probe_stage(6);
    boot_checkpoint(BOOT_VMM,BOOT_ENTER);
    vmm_init();
    boot_checkpoint(BOOT_VMM,BOOT_DONE);
    framebuffer_boot_trace(16);
    log_text("Paging initialized.\n");
    framebuffer_boot_trace(17);
    boot_checkpoint(BOOT_ACPI,BOOT_ENTER);
    acpi_init(boot_rsdp);
    boot_checkpoint(BOOT_ACPI,BOOT_DONE);
    framebuffer_boot_trace(18);
    framebuffer_boot_trace(19);
    boot_checkpoint(BOOT_PCI_CONFIG,BOOT_ENTER);
    pci_config_init();
    boot_checkpoint(BOOT_PCI_CONFIG,BOOT_DONE);
    framebuffer_boot_trace(20);

    boot_checkpoint(BOOT_STACK,BOOT_ENTER);
    uint64_t stack = vmm_stack_init();
    arch_enter_stack(stack, phase1_on_stack);
}
#endif
