#include <seyrix/scheduler.h>
#include <seyrix/time.h>
#include <seyrix/process.h>
#include <seyrix/graphics.h>
#include <seyrix/display.h>
#include <seyrix/fd.h>
#include <seyrix/boot.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
#include <seyrix/tty.h>
#include <seyrix/syscall.h>
#define LIMIT 12u
static struct process processes[LIMIT];
static uint64_t next_pid = 1, created, terminated, reaped, transitions, faults, user_irqs;
static uint64_t waits, irqs_while_stdin_waiting;
void process_interactive_stats(void)
{
    log_hex("Phase5C processes created: ",created);
    log_hex("Phase5C processes terminated: ",terminated);
    log_hex("Phase5C processes reaped: ",reaped);
    log_hex("Phase5C completed waits: ",waits);
    log_hex("Phase5C user faults: ",faults);
    log_hex("Phase5C user IRQs while stdin blocked: ",irqs_while_stdin_waiting);
}
uint64_t process_user_fault_count(void) { return faults; }
unsigned int process_live_count(void)
{
    unsigned int count = 0;
    for (unsigned int i = 0; i < LIMIT; ++i) { count += processes[i].pid != 0; }
    return count;
}
static struct process *probe;
static uint64_t probe_stack;
static unsigned char proof_entry_stack[16 * PAGE_SIZE] __attribute__((aligned(4096)));
extern const unsigned char user_image_start[], user_image_end[];
struct process *process_create(void)
{
    irq_state flags = arch_irq_save();
    struct process *p = 0;
    if (next_pid != UINT64_MAX) {
        for (unsigned int i = 0; i < LIMIT; ++i) {
            if (!processes[i].pid) {
                uint64_t space = vmm_space_create();
                if (!space) { break; }
                p = &processes[i];
                *p = (struct process){ .pid = next_pid++, .cr3 = space };
                p->stdio = tty_ready();
                ++created; break;
            }
        }
    }
    arch_irq_restore(flags); return p;
}
bool process_map(struct process *p, uint64_t address, bool writable, bool executable, const void *image, unsigned int size)
{
    irq_state flags = arch_irq_save(); bool ok = false;
    bool stack_guard = address >= USER_STACK && address < USER_STACK + PROCESS_THREADS * UINT64_C(0x10000) &&
                       (address - USER_STACK) % UINT64_C(0x10000) != PAGE_SIZE;
    if (!stack_guard && p && p->pid && !p->terminated && !p->termination_pending && !p->io_references && p->mappings < PROCESS_MAPS && size <= PAGE_SIZE && (!size || image)) {
        uint64_t physical = pmm_alloc_page();
        if (physical) {
            unsigned char *target = (unsigned char *)(boot_info.hhdm + physical);
            for (unsigned int i = 0; i < PAGE_SIZE; ++i) { target[i] = i < size ? ((const unsigned char *)image)[i] : 0; }
            if (vmm_user_map(p->cr3, address, physical, writable, executable)) {
                p->owned[p->mappings++] = (struct owned_mapping){address, physical}; ok = true;
            } else if (!pmm_free_page(physical)) { kernel_panic("User mapping rollback"); }
        }
    }
    arch_irq_restore(flags); return ok;
}
bool process_stack(struct process *p, uint64_t *top)
{
    if (!p || !top || p->stacks == PROCESS_THREADS) { return false; }
    uint64_t base = USER_STACK + p->stacks * UINT64_C(0x10000);
    if (!process_map(p, base + PAGE_SIZE, true, false, 0, 0)) { return false; }
    ++p->stacks; *top = base + 2 * PAGE_SIZE - 8; return true;
}
void process_stack_rollback(struct process *p)
{
    if (!p || !p->stacks || !p->mappings || arch_irq_enabled()) { kernel_panic("Stack rollback invariant"); }
    struct owned_mapping m=p->owned[p->mappings-1];
    uint64_t address=USER_STACK+(p->stacks-1)*UINT64_C(0x10000)+PAGE_SIZE;
    if (m.address!=address || !vmm_user_unmap(p->cr3,address) || !pmm_free_page(m.physical)) { kernel_panic("Stack rollback ownership"); }
    p->owned[--p->mappings]=(struct owned_mapping){0}; --p->stacks;
}
void process_terminate(struct process *p)
{
    if (!p || !p->pid) { kernel_panic("Invalid process termination"); }
    irq_state flags = arch_irq_save();
    /* A disk worker may still use this process's blocked syscall stack and
     * copied request. Defer teardown until the syscall has unwound its guards. */
    ipc_cleanup(p);
    /* Revoke graphics ownership at cancellation request time so a blocked
     * event wait cannot outlive a deferred process teardown. */
    graphics_cleanup(p->pid);
    display_cleanup(p->pid);
    if(p->io_references) { p->termination_pending=true; arch_irq_restore(flags); return; }
    p->termination_pending=false;
    if (!p->terminated) {
        p->terminated = true; ++terminated; (void)thread_wake(p->waiter);
        tty_cancel(p->pid);
        for (unsigned int i = 0; i < LIMIT; ++i) {
            if (processes[i].parent_pid == p->pid) { processes[i].parent_pid = 0; processes[i].waiter = 0; }
        }
        if (!probe) { thread_cancel_process(p); }
    }
    arch_irq_restore(flags);
}
void process_reap(void)
{
    irq_state flags = arch_irq_save();
    for (unsigned int i = 0; i < LIMIT; ++i) {
        struct process *p = &processes[i];
        if (!p->pid || p->parent_pid || !p->terminated || p->members || p->io_references || p->cr3 == vmm_active_root()) { continue; }
        /* Keep the process address space intact until display backends quiesce. */
        if (!display_reap(p->pid)) { continue; }
        for (unsigned int m = 0; m < p->mappings; ++m) {
            if (!vmm_user_unmap(p->cr3, p->owned[m].address) || !pmm_free_page(p->owned[m].physical)) { kernel_panic("Process mapping reap"); }
        }
        fd_cleanup(p); vmm_space_destroy(p->cr3); *p = (struct process){0}; ++reaped;
    }
    arch_irq_restore(flags);
}
static void validate_entry(const struct exception_frame *f, struct process *p, uint64_t top)
{
    if (!f || !p) { kernel_panic("User entry missing frame/process"); }
    uint16_t cs;
    __asm__ volatile ("mov %%cs,%0" : "=r"(cs));
    unsigned int failure = (!p || p->terminated ? 1u : 0u) | ((f->cs & 3) != 3 ? 2u : 0u) | (cs != 8 ? 4u : 0u) |
        ((f->ss != 0x23 && f->ss != 0x2b) ? 8u : 0u) | ((uint64_t)f < top - 16 * PAGE_SIZE ? 16u : 0u) |
        ((uint64_t)f + sizeof(*f) > top ? 32u : 0u) | (arch_get_rsp0() != top ? 64u : 0u) |
        (vmm_active_root() != p->cr3 ? 128u : 0u) | (arch_irq_enabled() ? 256u : 0u);
    if (!p || p->terminated || (f->cs & 3) != 3 || cs != 8 || (f->ss != 0x23 && f->ss != 0x2b) ||
        (uint64_t)f < top - 16 * PAGE_SIZE || (uint64_t)f + sizeof(*f) > top ||
        arch_get_rsp0() != top || vmm_active_root() != p->cr3 || arch_irq_enabled()) {
        log_hex("Entry diagnostic PID: ", p ? p->pid : 0); log_hex("Entry diagnostic vector: ", f ? f->vector : 0);
        log_hex("Entry diagnostic RIP: ", f ? f->rip : 0); log_hex("Entry diagnostic CS: ", f ? f->cs : 0);
        log_hex("Entry diagnostic SS: ", f ? f->ss : 0); log_hex("Entry diagnostic RFLAGS: ", f ? f->rflags : 0);
        log_hex("Entry diagnostic frame: ", (uint64_t)f); log_hex("Entry diagnostic top: ", top);
        log_hex("Entry diagnostic TSS RSP0: ", arch_get_rsp0()); log_hex("Entry diagnostic CR3: ", vmm_active_root());
        log_hex("Entry diagnostic expected CR3: ", p ? p->cr3 : 0); log_hex("Entry diagnostic IF: ", arch_irq_enabled());
        log_hex("Entry diagnostic failure bits: ", failure); log_hex("Entry diagnostic RAX: ", f ? f->rax : 0);
        log_hex("Entry diagnostic RSI: ", f ? f->rsi : 0); log_hex("Entry diagnostic R10: ", f ? f->r10 : 0);
        kernel_panic("User entry invariant");
    }
}
void process_gateway(struct exception_frame *f)
{
    struct process *p = probe ? probe : thread_current_process();
    validate_entry(f, p, probe ? probe_stack : arch_get_rsp0());
    ++transitions; ++p->entries;
    if (probe && p->entries == 1) {
        log_hex("Phase4 observed user CS: ", f->cs);
        log_hex("Phase4 observed user SS: ", f->ss);
        log_hex("Phase4 trusted gateway frame: ", (uint64_t)f);
        log_hex("Phase4 observed TSS RSP0: ", arch_get_rsp0());
    }
    if (f->rax == 0x1234 && (probe ? p->entries == 1 : thread_gateway_step(0))) { f->rax = 0x5678; return; }
    if (f->rax != 1 || !(probe ? p->entries == 2 : thread_gateway_step(1))) {
        if (probe) { kernel_panic("Gateway return verification"); }
        process_fault(f);
    }
    if (probe) { arch_user_probe_finish(); }
    process_terminate(p); thread_cancel_process(p); thread_exit();
}
_Noreturn void process_fault(const struct exception_frame *f)
{
    struct process *p = thread_current_process();
    validate_entry(f, p, arch_get_rsp0());
    ++faults; p->fault_vector = f->vector; p->fault_error = f->error;
    log_hex("Contained user fault vector: ", f->vector); log_hex("Contained user fault RIP: ", f->rip);
    log_hex("Contained user fault RAX: ", f->rax);
    if (f->vector == 14) {
        __asm__ volatile ("mov %%cr2, %0" : "=r"(p->fault_address));
        log_text((f->error & 1) ? "Page fault: protection " : "Page fault: absent ");
        log_text((f->error & 2) ? "write " : "read ");
        log_text((f->error & 4) ? "user " : "supervisor ");
        if (f->error & 8) { log_text("reserved-bit "); }
        if (f->error & 16) { log_text("instruction-fetch "); }
        log_text("\n");
    }
    log_hex("Contained user fault PID: ", p->pid);
    log_hex("User fault address: ", p->fault_address); log_hex("User fault error: ", p->fault_error);
    process_terminate(p); thread_cancel_process(p); thread_exit();
}
void process_basic_test(void)
{
    irq_state flags = arch_irq_save();
    probe_stack = (uint64_t)&proof_entry_stack[sizeof(proof_entry_stack)];
    uint64_t baseline = pmm_free_count(), top;
    probe = process_create();
    if (!probe || !process_map(probe, USER_CODE, false, true, user_image_start,
                              (unsigned int)(user_image_end - user_image_start)) || !process_stack(probe, &top)) { kernel_panic("Basic process setup"); }
    arch_set_rsp0(probe_stack); vmm_activate(probe->cr3);
    arch_user_probe(USER_CODE, top);
    (void)arch_irq_save(); vmm_activate(0);
    arch_set_rsp0(KERNEL_STACK_GUARD + 17 * PAGE_SIZE);
    process_terminate(probe); probe = 0; process_reap();
    if (pmm_free_count() != baseline) { kernel_panic("Basic process leak"); }
    log_text("PASS: Phase4 USER CPL3 and independent Ring3-Ring0-Ring3 gateway.\n");
    arch_irq_restore(flags);
}

extern const unsigned char user_worker_start[], user_worker_end[];
static uint64_t kernel_sentinel = UINT64_C(0xabcdef9876543210);
static uint64_t *owned_pointer(struct process *p, uint64_t address)
{
    for (unsigned int i = 0; i < p->mappings; ++i) {
        if (p->owned[i].address == address) { return (uint64_t *)(boot_info.hhdm + p->owned[i].physical); }
    }
    kernel_panic("Missing owned page");
}
static struct process *image_process(const unsigned char *start, unsigned int size)
{
    struct process *p = process_create();
    if (!p || !process_map(p, USER_CODE, false, true, start, size)) { kernel_panic("Image process creation"); }
    return p;
}
static void drain(struct process *p)
{
    uint64_t deadline = kernel_ticks() + 300;
    while (!p->terminated) {
        if (kernel_ticks() > deadline) { kernel_panic("User completion timeout"); }
        thread_yield();
    }
    thread_reap();
    if (p->members) { kernel_panic("User membership leak"); }
}
static void fault_test(uint64_t address, unsigned int operation, uint64_t error, const char *marker)
{
    /* movabs target,%rdi; read/write/jmp. No user pointer dereference by gateway. */
    unsigned char image[16] = {0x48, 0xbf};
    for (unsigned int i = 0; i < 8; ++i) { image[2 + i] = (unsigned char)(address >> (8 * i)); }
    if (operation == 0) { image[10] = 0x48; image[11] = 0x8b; image[12] = 0x07; }
    else if (operation == 1) { image[10] = 0x48; image[11] = 0x89; image[12] = 0x07; }
    else if (operation == 3) { image[1] = 0xbc; image[10] = 0x50; image[11] = 0x90; image[12] = 0x90; }
    else { image[10] = 0xff; image[11] = 0xe7; image[12] = 0x90; }
    image[13] = 0x0f; image[14] = 0x0b;
    struct process *p = image_process(image, 15);
    if (address == UINT64_C(0x21000000)) {
        if (!process_region_map(p, address, PAGE_SIZE, false)) { kernel_panic("Anonymous fault setup"); }
    }
    if (address == 0x900000 || address == 0x800000) {
        if (!process_map(p, address == 0x900000 ? 0x800000 : 0x900000, true, false, 0, 0)) { kernel_panic("Attacker private setup"); }
    }
    if (!process_map(p, USER_DATA, true, false, 0, 0) || !thread_create_user(p, USER_CODE)) { kernel_panic("Fault setup"); }
    drain(p);
    if (p->fault_vector != 14 || p->fault_address != (operation == 3 ? address - 8 : address) || p->fault_error != error) { kernel_panic("Wrong contained page fault"); }
    process_reap(); log_text(marker); log_text("\n");
}
static volatile bool mixed_stop;
static volatile uint64_t mixed_progress;
static void mixed_kernel(void *arg)
{
    (void)arg;
    while (!mixed_stop) { ++mixed_progress; }
}
static void hardening_test(void)
{
    /* Denied extended instructions must terminate only their own process. */
    static const struct { unsigned char code[8]; uint64_t vector; } instructions[]={
        {{0xdb,0xe3,0x0f,0x0b},7}, /* FNINIT */
        {{0x0f,0xef,0xc0,0x90},7}, /* MMX PXOR */
        {{0x0f,0x57,0xc0,0x90},6}, /* SSE XORPS */
        {{0xc5,0xf8,0x57,0xc0},6}, /* AVX VXORPS */
        /* MOV EDI, USER_STACK+PAGE_SIZE provides a mapped, aligned operand. */
        {{0xbf,0,0x10,0,0x70,0x0f,0xae,0x07},7}, /* FXSAVE */
        {{0xbf,0,0x10,0,0x70,0x0f,0xae,0x0f},7}, /* FXRSTOR */
        {{0xbf,0,0x10,0,0x70,0x0f,0xae,0x17},6}, /* LDMXCSR */
        {{0xbf,0,0x10,0,0x70,0x0f,0xae,0x1f},6}, /* STMXCSR */
        {{0x0f,0x01,0xd0},6}, /* XGETBV */
        {{0xbf,0,0x10,0,0x70,0x0f,0xae,0x27},6}, /* XSAVE */
        {{0xbf,0,0x10,0,0x70,0x0f,0xae,0x2f},6}  /* XRSTOR */
    };
    uint64_t baseline=pmm_free_count();
    for (unsigned int i=0;i<sizeof(instructions)/sizeof(instructions[0]);++i) {
        struct process *p=image_process(instructions[i].code,sizeof(instructions[i].code));
        if (!thread_create_user(p,USER_CODE)) { kernel_panic("Extended state probe thread"); }
        drain(p);
        if (p->fault_vector!=instructions[i].vector) { log_hex("Extended instruction probe index: ",i); kernel_panic("Extended instruction was not contained"); }
        process_reap();
        if (pmm_free_count()!=baseline) { kernel_panic("Extended state probe recovery"); }
    }
    log_text("PASS: hardening x87/MMX/SSE/AVX denied in Ring3; FXSAVE/FXRSTOR/MXCSR/XGETBV/XSAVE/XRSTOR denied with exact process/frame recovery.\n");
    struct process *p=image_process(user_image_start,(unsigned int)(user_image_end-user_image_start));
    unsigned int maps=p->mappings,stacks=p->stacks; uint64_t pages=pmm_free_count();
    struct process_args invalid={.count=SEYRIX_ARG_MAX+1};
    for (unsigned int i=0;i<PROCESS_THREADS+2;++i) {
        if (thread_create_user_args(p,USER_CODE,&invalid) || p->mappings!=maps || p->stacks!=stacks || pmm_free_count()!=pages) { kernel_panic("Failed user stack creation was not rolled back"); }
    }
    if (!thread_create_user(p,USER_CODE)) { kernel_panic("User stack could not be retried"); }
    drain(p); process_reap();
    if (pmm_free_count()!=baseline) { kernel_panic("User stack retry recovery"); }
    log_text("PASS: hardening repeated user-stack failure/retry preserves slots and exact PMM ownership.\n");
}
void process_self_test(void)
{
    process_memory_test();
    hardening_test();
    /* Phase3 has populated the shared kernel stack subtree before roots are copied. */
    uint64_t baseline = pmm_free_count(), start = kernel_ticks(), previous = kernel_time_ns();
    irq_state test_flags = arch_irq_save();
    uint64_t saved_pid = next_pid;
    next_pid = UINT64_MAX;
    if (process_create()) { kernel_panic("PID exhaustion wrapped"); }
    next_pid = saved_pid;
    arch_irq_restore(test_flags);
    struct process *held=process_create();
    if(!held) { kernel_panic("I/O lifetime process setup"); }
    held->io_references=1; process_terminate(held);
    if(held->terminated || !held->termination_pending) { kernel_panic("I/O process teardown was not deferred"); }
    process_reap();
    if(!held->pid) { kernel_panic("I/O process was reaped while held"); }
    held->io_references=0; process_terminate(held); process_reap();
    if(held->pid || pmm_free_count()!=baseline) { kernel_panic("I/O lifetime deferred teardown leak"); }
    log_text("PASS: Process termination deferred through outstanding filesystem I/O ownership.\n");
    struct process *cancelled = image_process(user_worker_start, (unsigned int)(user_worker_end - user_worker_start));
    scheduler_process_teardown_test(cancelled);
    if (process_map(cancelled, USER_DATA, true, false, 0, 0)) { kernel_panic("Map terminated process"); }
    process_reap();
    if (pmm_free_count() != baseline) { kernel_panic("Cancelled process leak"); }
    log_text("PASS: Phase4 PID exhaustion and multi-thread READY/BLOCKED teardown.\n");
    struct process *a = image_process(user_worker_start, (unsigned int)(user_worker_end - user_worker_start));
    struct process *b = image_process(user_worker_start, (unsigned int)(user_worker_end - user_worker_start));
    if (a->pid == b->pid || a->cr3 == b->cr3 ||
        !process_map(a, USER_DATA, true, false, 0, 0) || !process_map(b, USER_DATA, true, false, 0, 0) ||
        !process_map(a, 0x800000, true, false, 0, 0) || !process_map(b, 0x900000, true, false, 0, 0)) { kernel_panic("Private process setup"); }
    *owned_pointer(a, 0x800000) = 0xaaaa;
    *owned_pointer(b, 0x900000) = 0xbbbb;
    if (process_map(a, USER_CODE + PAGE_SIZE, true, true, 0, 0) ||
        process_map(a, USER_END, true, false, 0, 0) || process_map(a, (uint64_t)&kernel_sentinel, true, false, 0, 0) ||
        process_map(a, USER_STACK, true, false, 0, 0) || process_map(a, USER_STACK + 2 * PAGE_SIZE, true, false, 0, 0) ||
        process_map(a, USER_CODE, false, true, 0, 0) || process_map(a, USER_MIN - PAGE_SIZE, true, false, 0, 0)) { kernel_panic("Invalid mapping accepted"); }
    if (!thread_create_user(a, USER_CODE) || !thread_create_user(b, USER_CODE) || !thread_create(mixed_kernel, 0)) { kernel_panic("Mixed creation"); }
    unsigned int recreated = 0;
    while (kernel_ticks() - start < 1600) {
        if (recreated < 20 && kernel_ticks() - start >= (recreated + 1) * 64) {
            struct process *p = image_process(user_image_start, (unsigned int)(user_image_end - user_image_start));
            if (!thread_create_user(p, USER_CODE)) { kernel_panic("Mixed recreation"); }
            drain(p);
            if (p->entries != 2) { kernel_panic("Mixed gateway verification"); }
            process_reap(); ++recreated;
        }
        uint64_t now = kernel_time_ns();
        if (now < previous) { kernel_panic("Userspace time regression"); }
        previous = now;
    }
    if (recreated != 20) { kernel_panic("Mixed recreation coverage"); }
    if (!*owned_pointer(a, USER_DATA) || !*owned_pointer(b, USER_DATA) || !mixed_progress || a->entries || b->entries) { kernel_panic("Non-yielding userspace starvation"); }
    log_hex("Phase4 worker A progress: ", *owned_pointer(a, USER_DATA));
    log_hex("Phase4 worker B progress: ", *owned_pointer(b, USER_DATA));
    log_hex("Phase4 mixed kernel progress: ", mixed_progress);

    log_text("PASS: Phase4 non-yielding user PIT preemption, GPR integrity and mixed kernel progress.\n");
    fault_test(0x900000, 1, 6, "PASS: Phase4 process A cannot write process B private memory.");
    fault_test(0x800000, 0, 4, "PASS: Phase4 process B cannot read process A private memory.");
    if (*owned_pointer(a, 0x800000) != 0xaaaa || *owned_pointer(b, 0x900000) != 0xbbbb) { kernel_panic("Private memory changed"); }
    owned_pointer(a, USER_DATA)[1] = 1; owned_pointer(b, USER_DATA)[1] = 1; mixed_stop = true;
    drain(a); drain(b); thread_yield(); thread_reap();
    if (a->entries != 2 || b->entries != 2) { kernel_panic("Worker gateway count"); }
    process_reap();
    fault_test((uint64_t)&kernel_sentinel, 0, 5, "PASS: Phase4 kernel read rejected.");
    fault_test((uint64_t)&kernel_sentinel, 1, 7, "PASS: Phase4 kernel write rejected.");
    if (kernel_sentinel != UINT64_C(0xabcdef9876543210)) { kernel_panic("Kernel memory changed"); }
    fault_test((uint64_t)process_self_test, 2, 21, "PASS: Phase4 kernel execute rejected.");
    fault_test(USER_DATA, 2, 21, "PASS: Phase4 user data NX.");
    fault_test(USER_STACK + PAGE_SIZE, 2, 21, "PASS: Phase4 user stack NX.");
    fault_test(USER_CODE, 1, 7, "PASS: Phase4 executable user code write rejected.");
    fault_test(UINT64_C(0x21000000), 1, 7, "PASS: Phase8D anonymous read-only write fault contained.");
    fault_test(UINT64_C(0x21000000), 2, 21, "PASS: Phase8D anonymous NX execution fault contained.");
    fault_test(USER_STACK + PAGE_SIZE, 3, 6, "PASS: Phase4 user stack lower guard.");
    fault_test(USER_STACK + 2 * PAGE_SIZE, 1, 6, "PASS: Phase4 user stack upper guard.");
    for (unsigned int n = 0; n < 100; ++n) {
        struct process *p = image_process(user_image_start, (unsigned int)(user_image_end - user_image_start));
        if (!process_map(p, USER_DATA, true, false, 0, 0) || !thread_create_user(p, USER_CODE)) { kernel_panic("User lifecycle create"); }
        drain(p);
        if (p->entries != 2) { kernel_panic("User lifecycle gateway"); }
        process_reap();
        if (pmm_free_count() != baseline) { kernel_panic("Process frame leak"); }
    }
    log_text("PASS: Phase4 fault containment and 100 process cycles with exact PMM recovery.\n");
    log_hex("Phase4 ticks: ", kernel_ticks() - start);
    scheduler_process_stats();
    log_hex("Phase4 Ring3 kernel gateway transitions: ", transitions);
    log_hex("Phase4 user faults: ", faults);
    log_hex("Phase4 user PIT interrupts: ", user_irqs);
    log_hex("Phase4 processes created: ", created); log_hex("Phase4 processes terminated: ", terminated);
    log_hex("Phase4 processes reaped: ", reaped);
    log_hex("Phase4 PMM baseline: ", baseline); log_hex("Phase4 PMM final: ", pmm_free_count());
    log_hex("Phase4 invariant failures: ", 0);
    log_text("Phase 4 complete.\n");
}

void process_irq_check(const struct exception_frame *f)
{
    if ((f->cs & 3) != 3) { return; }
    struct process *p = probe ? probe : thread_current_process();
    validate_entry(f, p, probe ? probe_stack : arch_get_rsp0());
    if (f->vector == 32) { ++user_irqs; }
    if (f->vector == 32 && tty_waiting()) { ++irqs_while_stdin_waiting; }
}

static int64_t wait_child(uint64_t pid,bool block)
{
    struct process *parent = thread_current_process(), *child = 0;
    for (unsigned int i = 0; i < LIMIT; ++i) {
        if (processes[i].pid == pid && processes[i].parent_pid == parent->pid) { child = &processes[i]; break; }
    }
    if (!child) { return -SEYRIX_ERR_CHILD; }
    uint64_t waiter=thread_current_id();
    if (child->waiter && child->waiter!=waiter) { return -SEYRIX_ERR_BUSY; }
    if (!block && !child->terminated) { return -SEYRIX_ERR_AGAIN; }
    child->waiter=waiter;
    while (!child->terminated) {
        arch_syscall_block();
    }
    int64_t status = child->fault_vector ? 128 + (int64_t)child->fault_vector : child->exit_status;
    child->parent_pid = 0; child->waiter = 0;
    thread_reap(); process_reap();
    ++waits;
    return status;
}
int64_t process_wait(uint64_t pid) { return wait_child(pid,true); }
int64_t process_wait_nonblock(uint64_t pid) { return wait_child(pid,false); }
