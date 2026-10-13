#include <seyrix/process.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/time.h>
#include <seyrix/framebuffer.h>
#define LIMIT 16u
#define PAGES 16u
#define BASE UINT64_C(0xffffffffb0000000)
struct thread {
    struct process *process;
    uint64_t user_rip, user_rsp;
    uint64_t id;
    enum thread_state state;
    struct thread_context context;
    void (*entry)(void *);
    void *argument;
    uint64_t pages[PAGES];
    unsigned int disabled, gateway_stage;
};
static struct thread threads[LIMIT];
static unsigned int current, quantum;
static uint64_t next_id = 1, switches, preemptions, yields, halts;
static bool initialized, preemptive, pending, event_pending;
static uint64_t event_target;
static uint64_t idle_deadline, user_switches, kernel_switches, space_switches;
static void check(void)
{
    struct process *owner = threads[current].process;
    if (vmm_active_root() != (owner ? owner->cr3 : vmm_kernel_root())) { kernel_panic("Scheduled CR3 mismatch"); }
    if (owner && arch_get_rsp0() != BASE + current * UINT64_C(0x20000) + (PAGES + 1) * PAGE_SIZE) { kernel_panic("Scheduled RSP0 mismatch"); }
    unsigned int running = 0;
    for (unsigned int i = 0; i < LIMIT; ++i) {
        if (threads[i].id && threads[i].state == RUNNING) { ++running; }
    }
    if (running != 1 || threads[current].state != RUNNING || arch_irq_enabled()) {
        kernel_panic("Scheduler invariant violation");
    }
}
static void schedule(enum thread_state state, bool timer)
{
    check();
    unsigned int old = current, next = 1;
    if (threads[old].disabled) { kernel_panic("Switch with preemption disabled"); }
    threads[old].state = state;
    for (unsigned int step = 1; step <= LIMIT; ++step) {
        unsigned int i = (old + step) % LIMIT;
        if (i != 1 && threads[i].id && threads[i].state == READY) { next = i; break; }
    }
    if (next == 1 && threads[1].state != READY && old != 1) { kernel_panic("Idle unavailable"); }
    current = next;
    threads[next].state = RUNNING;
    quantum = 0; pending = false;
    /* Keep the request through intervening READY peers. They still receive
     * one PIT tick and retain round-robin order. Clear on execution/cancel. */
    bool target_ready=false;
    for(unsigned int i=0;i<LIMIT;++i) {
        if(threads[i].id==event_target && threads[i].state==READY) { target_ready=true; break; }
    }
    event_pending=event_pending && target_ready;
    if(!event_pending) { event_target=0; }
    if (old != next) {
        ++switches;
        if (timer) { ++preemptions; }
        struct process *p = threads[next].process;
        uint64_t space = p ? p->cr3 : vmm_kernel_root();
        if (p && (p->terminated || !p->pid || !p->members)) { kernel_panic("Schedule dead process"); }
        if (space != vmm_active_root()) { ++space_switches; vmm_activate(space); }
        if (p) { ++user_switches; } else { ++kernel_switches; }
        arch_set_rsp0(next ? BASE + next * UINT64_C(0x20000) + (PAGES + 1) * PAGE_SIZE : KERNEL_STACK_GUARD + 17 * PAGE_SIZE);
        check();
        arch_context_switch(&threads[old].context, &threads[next].context);
        check();
    }
}
static _Noreturn void trampoline(void)
{
    if (threads[current].process) {
        framebuffer_startup_checkpoint(23);
        arch_user_enter(threads[current].user_rip, threads[current].user_rsp);
    }
    arch_irq_enable();
    threads[current].entry(threads[current].argument);
    thread_exit();
}
uint64_t thread_create(void (*entry)(void *), void *argument)
{
    irq_state flags = arch_irq_save();
    unsigned int slot;
    for (slot = 1; slot < LIMIT && threads[slot].id; ++slot) { }
    if (!entry || slot == LIMIT || next_id == UINT64_MAX) { arch_irq_restore(flags); return 0; }
    struct thread *t = &threads[slot];
    uint64_t base = BASE + slot * UINT64_C(0x20000);
    struct page_mapping mapping;
    if (vmm_query_page(base, &mapping)) { kernel_panic("Thread guard mapped"); }
    unsigned int count = 0;
    for (; count < PAGES; ++count) {
        uint64_t page = pmm_alloc_page();
        if (!page) { break; }
        if (!vmm_map_page(base + (count + 1) * PAGE_SIZE, page, true, false)) {
            if (!pmm_free_page(page)) { kernel_panic("Stack rollback"); }
            break;
        }
        t->pages[count] = page;
    }
    if (count != PAGES) {
        while (count) {
            --count;
            if (!vmm_unmap_page(base + (count + 1) * PAGE_SIZE) || !pmm_free_page(t->pages[count])) { kernel_panic("Stack rollback"); }
        }
        *t = (struct thread){0}; arch_irq_restore(flags); return 0;
    }
    uint64_t *stack = (uint64_t *)(base + (PAGES + 1) * PAGE_SIZE - 8);
    *--stack = (uint64_t)trampoline;
    for (unsigned int i = 0; i < 6; ++i) { *--stack = 0; }
    t->context.rsp = (uint64_t)stack;
    t->entry = entry; t->argument = argument; t->state = READY; t->id = next_id++;
    uint64_t id = t->id;
    arch_irq_restore(flags); return id;
}
void thread_reap(void)
{
    irq_state flags = arch_irq_save();
    for (unsigned int i = 2; i < LIMIT; ++i) {
        if (i == current || !threads[i].id || threads[i].state != TERMINATED) { continue; }
        for (unsigned int p = 0; p < PAGES; ++p) {
            if (!vmm_unmap_page(BASE + i * UINT64_C(0x20000) + (p + 1) * PAGE_SIZE) || !pmm_free_page(threads[i].pages[p])) { kernel_panic("Thread reap failed"); }
        }
        if (threads[i].process) {
            if (!threads[i].process->members) { kernel_panic("Process member underflow"); }
            --threads[i].process->members;
        }
        threads[i] = (struct thread){0};
    }
    arch_irq_restore(flags);
}
static void idle(void *argument)
{
    (void)argument;
    for (;;) {
        thread_reap(); process_reap();
        (void)arch_irq_save();
        ++halts;
        arch_idle_wait();
    }
}
void scheduler_init(void)
{
    irq_state flags = arch_irq_save();
    if (initialized) { kernel_panic("Scheduler initialized twice"); }
    threads[0].id = next_id++; threads[0].state = RUNNING;
    if (!thread_create(idle, 0)) { kernel_panic("Idle allocation failed"); }
    initialized = true; check();
    log_text("Scheduler initialized: bootstrap and guarded idle stack.\n");
    arch_irq_restore(flags);
}
void thread_yield(void)
{
    irq_state flags = arch_irq_save();
    if (!(flags & 0x200)) { kernel_panic("Yield with IF clear"); }
    ++yields; schedule(READY, false); arch_irq_restore(flags);
}
void scheduler_enable_preemption(void)
{
    irq_state flags = arch_irq_save(); preemptive = true; arch_irq_restore(flags);
}
void thread_block(void)
{
    irq_state flags = arch_irq_save();
    if (!(flags & 0x200) || current == 1) { kernel_panic("Invalid thread block"); }
    schedule(BLOCKED, false); arch_irq_restore(flags);
}
void thread_block_locked(void)
{
    if (arch_irq_enabled() || current == 1) { kernel_panic("Invalid atomic block"); }
    schedule(BLOCKED, false);
}
uint64_t thread_current_id(void) { return threads[current].id; }
unsigned int thread_live_count(void)
{
    unsigned int count = 0;
    for (unsigned int i = 0; i < LIMIT; ++i) { count += threads[i].id != 0; }
    return count;
}
bool thread_wake(uint64_t id)
{
    irq_state flags = arch_irq_save(); bool ok = false;
    for (unsigned int i = 0; i < LIMIT; ++i) {
        if (threads[i].id == id && id && threads[i].state == BLOCKED) { threads[i].state = READY; ok = true; break; }
    }
    arch_irq_restore(flags); return ok;
}
bool thread_wake_event(uint64_t id)
{
    irq_state flags = arch_irq_save();
    bool ok = thread_wake(id);
    /* Request a normal round-robin decision at IRQ return, never switch in
     * a device callback or while its locks are held. Every non-idle slice
     * gets at least one delivered PIT tick; repeated reports cannot force
     * zero-length slices or promote one consumer ahead of READY peers. */
    if (ok && initialized && preemptive) {
        event_pending = true;
        event_target = id;
        if (quantum >= 1) { pending = true; }
    }
    arch_irq_restore(flags); return ok;
}
_Noreturn void thread_exit(void)
{
    (void)arch_irq_save();
    if (current < 2) { kernel_panic("Permanent thread exit"); }
    schedule(TERMINATED, false); kernel_panic("Terminated thread resumed");
}
void preempt_disable(void)
{
    irq_state flags = arch_irq_save();
    if (threads[current].disabled == UINT32_MAX) { kernel_panic("Preemption overflow"); }
    ++threads[current].disabled; arch_irq_restore(flags);
}
void preempt_enable(void)
{
    irq_state flags = arch_irq_save();
    if (!threads[current].disabled) { kernel_panic("Preemption underflow"); }
    --threads[current].disabled;
    if (pending && !threads[current].disabled && (flags & 0x200)) { schedule(READY, true); }
    arch_irq_restore(flags);
}
void scheduler_tick(void)
{
    if (idle_deadline && kernel_ticks() >= idle_deadline) { idle_deadline = 0; (void)thread_wake(1); }
    if (initialized && preemptive && (++quantum >= 4 || event_pending)) { pending = true; }
}
void scheduler_irq_return(void)
{
    if (initialized && preemptive && (pending || current == 1) && !threads[current].disabled) { schedule(READY, true); }
}
static volatile uint64_t progress[3];
static volatile bool stop;
static void cooperative(void *argument)
{
    unsigned int index = (unsigned int)(uint64_t)argument;
    volatile uint64_t local[32];
    for (unsigned int i = 0; i < 32; ++i) { local[i] = i + index * 97; }
    for (unsigned int n = 0; n < 10000; ++n) {
        for (unsigned int i = 0; i < 32; ++i) { if (local[i] != i + index * 97) { kernel_panic("Stack integrity"); } }
        ++progress[index]; thread_yield();
    }
}
extern bool arch_register_probe(const volatile bool *done, volatile uint64_t *iterations);
static void cpu_bound(void *argument)
{
    unsigned int index = (unsigned int)(uint64_t)argument;
    if (index == 2) {
        if (!arch_register_probe(&stop, &progress[index])) { kernel_panic("IRQ register integrity"); }
        return;
    }
    uint64_t value = 1;
    while (!stop) { value = value * 6364136223846793005ULL + 1; ++progress[index]; }
    if (!value) { progress[index] += 1; }
}
static volatile unsigned int blocked_stage;
static void blocker(void *argument)
{
    (void)argument; blocked_stage = 1; thread_block(); blocked_stage = 2;
}
void scheduler_self_test(void)
{
    for (unsigned int i = 0; i < 3; ++i) { if (!thread_create(cooperative, (void *)(uint64_t)i)) { kernel_panic("Thread creation"); } }
    while (progress[0] < 10000 || progress[1] < 10000 || progress[2] < 10000) { thread_yield(); }
    thread_yield(); thread_reap();
    log_text("PASS: Cooperative 30000 iterations with private stack integrity.\n");
    uint64_t id = thread_create(blocker, 0);
    thread_yield();
    if (!id || blocked_stage != 1 || !thread_wake(id) || thread_wake(id)) { kernel_panic("Block/wake test"); }
    thread_yield(); thread_reap();
    if (blocked_stage != 2 || thread_wake(id)) { kernel_panic("Blocked resume test"); }
    log_text("PASS: Blocking, explicit wake and stale ID rejection.\n");
    uint64_t free = pmm_free_count();
    for (unsigned int n = 0; n < 100; ++n) {
        if (!thread_create(blocker, 0)) { kernel_panic("Lifecycle create"); }
        thread_yield();
        for (unsigned int i = 2; i < LIMIT; ++i) { if (threads[i].id) { (void)thread_wake(threads[i].id); } }
        thread_yield(); thread_reap();
        if (pmm_free_count() != free) { kernel_panic("Thread stack leak"); }
    }
    log_text("PASS: 100 return/terminate/reap cycles, exact PMM recovery.\n");
    irq_state flags = arch_irq_save(); preemptive = true; arch_irq_restore(flags);
    for (unsigned int i = 0; i < 3; ++i) { progress[i] = 0; if (!thread_create(cpu_bound, (void *)(uint64_t)i)) { kernel_panic("CPU thread create"); } }
    uint64_t start = kernel_ticks(), previous = kernel_time_ns();
    while (kernel_ticks() - start < 3200) {
        uint64_t now = kernel_time_ns();
        if (now < previous) { kernel_panic("Scheduler time regression"); }
        previous = now;
    }
    stop = true;
    thread_yield(); thread_reap();
    for (unsigned int i = 0; i < 3; ++i) { if (!progress[i]) { kernel_panic("Preemptive starvation"); } log_hex("Thread iterations: ", progress[i]); }
    log_text("PASS: Live general register sentinels across asynchronous preemption.\n");
    preempt_disable(); preempt_disable();
    uint64_t before = switches, tick = kernel_ticks();
    while (kernel_ticks() - tick < 12) { }
    if (switches != before) { kernel_panic("Preemption disable failed"); }
    preempt_enable(); preempt_enable();
    uint64_t halt_before = halts;
    flags = arch_irq_save(); idle_deadline = kernel_ticks() + 8; arch_irq_restore(flags);
    thread_block();
    if (halts <= halt_before) { kernel_panic("Idle did not halt"); }
    log_text("PASS: Scheduler idle HLT and timer wake.\n");
    log_text("PASS: CPU-bound PIT preemption, nested preemption disable, monotonic time.\n");
    log_hex("Scheduler stress ticks: ", kernel_ticks() - start);
    log_hex("Context switches: ", switches); log_hex("Preemptive switches: ", preemptions);
    log_hex("Cooperative yields: ", yields); log_hex("Idle halts: ", halts);
    log_text("Phase 3 complete.\n");
}

static void unused_user_entry(void *arg) { (void)arg; kernel_panic("User entered kernel trampoline"); }
uint64_t thread_create_user(struct process *p, uint64_t rip)
{ return thread_create_user_args(p, rip, 0); }
uint64_t thread_create_user_args(struct process *p, uint64_t rip, const struct process_args *args)
{
    irq_state flags = arch_irq_save(); uint64_t id = 0, top;
    unsigned int stacks=p ? p->stacks : 0;
    struct page_mapping entry_mapping;
    if (p && p->pid && !p->terminated && vmm_user_query(p->cr3, rip, &entry_mapping) && entry_mapping.executable &&
        p->members < PROCESS_THREADS && process_stack(p, &top) && process_startup(p, &top, args)) {
        id = thread_create(unused_user_entry, 0);
        if (id) {
            for (unsigned int i = 2; i < LIMIT; ++i) {
                if (threads[i].id == id) {
                    threads[i].process = p; threads[i].user_rip = rip; threads[i].user_rsp = top; ++p->members; break;
                }
            }
        }
    }
    if (!id && p && p->stacks!=stacks) { process_stack_rollback(p); }
    if (id) { framebuffer_startup_checkpoint(22); }
    arch_irq_restore(flags); return id;
}
struct process *thread_current_process(void) { return threads[current].process; }
void thread_cancel_process(struct process *p)
{
    if (arch_irq_enabled()) { kernel_panic("Cancellation requires IF clear"); }
    if(p && p->io_references) { p->termination_pending=true; return; }
    for (unsigned int i = 2; i < LIMIT; ++i) {
        if (threads[i].process == p && i != current) { threads[i].state = TERMINATED; }
    }
}
void scheduler_process_stats(void)
{
    log_hex("Phase4 total context switches: ", switches);
    log_hex("Phase4 user switches: ", user_switches);
    log_hex("Phase4 kernel switches: ", kernel_switches);
    log_hex("Phase4 CR3 switches: ", space_switches);
}

void scheduler_process_teardown_test(struct process *p)
{
    irq_state flags = arch_irq_save();
    uint64_t a = thread_create_user(p, USER_CODE), b = thread_create_user(p, USER_CODE);
    if (!a || !b || p->members != 2 || p->stacks != 2) { kernel_panic("Multi-member process setup"); }
    for (unsigned int i = 2; i < LIMIT; ++i) {
        if (threads[i].id == b) { threads[i].state = BLOCKED; }
    }
    process_terminate(p);
    if (thread_wake(b) || thread_create_user(p, USER_CODE)) { kernel_panic("Dead process runnable"); }
    thread_reap();
    if (p->members) { kernel_panic("Process cancel membership"); }
    arch_irq_restore(flags);
}

bool thread_gateway_step(unsigned int expected)
{
    struct thread *t = &threads[current];
    if (!t->process || t->gateway_stage != expected || expected > 1) { return false; }
    ++t->gateway_stage; return true;
}
