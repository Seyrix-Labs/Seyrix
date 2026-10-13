#include "../kernel/scheduler/scheduler.c"
#include <stddef.h>
static bool host_if;
static uint64_t host_ticks;
void *memset(void *pointer,int value,size_t length)
{ unsigned char *p=pointer; for(size_t i=0;i<length;++i) {p[i]=(unsigned char)value;} return pointer; }
irq_state arch_irq_save(void) { irq_state f=host_if ? 512 : 0; host_if=false; return f; }
void arch_irq_restore(irq_state f) { host_if=(f&512)!=0; }
bool arch_irq_enabled(void) { return host_if; }
uint64_t kernel_ticks(void) { return host_ticks; }
uint64_t vmm_kernel_root(void) { return 4096; }
uint64_t vmm_active_root(void) { return 4096; }
void vmm_activate(uint64_t root) { (void)root; }
uint64_t arch_get_rsp0(void) { return 0; }
void arch_set_rsp0(uint64_t top) { (void)top; }
void arch_context_switch(struct thread_context *old,const struct thread_context *next)
{ (void)old;(void)next; }
_Noreturn void kernel_panic(const char *message) { (void)message; __builtin_trap(); }
/* Unused architecture/process services trap if this policy test calls them. */
bool vmm_query_page(uint64_t a,struct page_mapping *m) {(void)a;(void)m;__builtin_trap();}
bool vmm_user_query(uint64_t r,uint64_t a,struct page_mapping *m) {(void)r;(void)a;(void)m;__builtin_trap();}
bool vmm_map_page(uint64_t a,uint64_t p,bool w,bool x) {(void)a;(void)p;(void)w;(void)x;__builtin_trap();}
bool vmm_unmap_page(uint64_t a) {(void)a;__builtin_trap();}
uint64_t pmm_alloc_page(void) {__builtin_trap();}
bool pmm_free_page(uint64_t a) {(void)a;__builtin_trap();}
uint64_t pmm_free_count(void) {__builtin_trap();}
uint64_t kernel_time_ns(void) {return host_ticks*10000000;}
void arch_irq_enable(void) {host_if=true;}
void arch_idle_wait(void) {__builtin_trap();}
_Noreturn void arch_user_enter(uint64_t r,uint64_t s) {(void)r;(void)s;__builtin_trap();}
void log_text(const char *t) {(void)t;}
void log_hex(const char *t,uint64_t n) {(void)t;(void)n;}
void process_reap(void) {__builtin_trap();}
void process_terminate(struct process *p) {(void)p;__builtin_trap();}
bool process_stack(struct process *p,uint64_t *s) {(void)p;(void)s;__builtin_trap();}
void process_stack_rollback(struct process *p) { (void)p;__builtin_trap(); }
bool process_startup(struct process *p,uint64_t *s,const struct process_args *a) {(void)p;(void)s;(void)a;__builtin_trap();}
bool arch_register_probe(const volatile bool *b,volatile uint64_t *n) {(void)b;(void)n;__builtin_trap();}
#define CHECK(x) do { if(!(x)) {return __LINE__;} } while(0)
static void setup(unsigned int elapsed)
{
    for(unsigned int i=0;i<LIMIT;++i) {threads[i]=(struct thread){0};}
    threads[0]=(struct thread){.id=1,.state=RUNNING};
    threads[1]=(struct thread){.id=2,.state=READY};
    threads[2]=(struct thread){.id=3,.state=BLOCKED};
    threads[3]=(struct thread){.id=4,.state=READY};
    current=0; quantum=elapsed; pending=event_pending=false;event_target=0; initialized=preemptive=true;
    host_if=false; idle_deadline=0;
}
__declspec(dllexport) int scheduler_latency_host_test(void)
{
    /* Old explicit wake waits for the normal four-tick quantum. */
    setup(0); CHECK(thread_wake(3)); scheduler_irq_return(); CHECK(current==0);
    for(unsigned int i=0;i<3;++i) {++host_ticks;scheduler_tick();scheduler_irq_return();CHECK(current==0);}
    ++host_ticks;scheduler_tick();scheduler_irq_return();CHECK(current==2);
    /* Event wake takes one tick from a fresh slice; 1..3 ticks switch at return. */
    for(unsigned int elapsed=0;elapsed<4;++elapsed) {
        setup(elapsed);CHECK(thread_wake_event(3));CHECK(current==0);
        CHECK(!thread_wake_event(3) && !thread_wake_event(99));
        scheduler_irq_return();
        if(!elapsed) {CHECK(current==0);++host_ticks;scheduler_tick();scheduler_irq_return();}
        CHECK(current==2 && quantum==0 && !pending && !event_pending);
    }
    setup(2);threads[0].disabled=2;CHECK(thread_wake_event(3));
    scheduler_irq_return();CHECK(current==0 && pending);
    host_if=true;preempt_enable();CHECK(current==0 && pending);
    preempt_enable();CHECK(current==2 && host_if);host_if=false;
    /* No priority insertion: ready CPU peer precedes a later consumer. */
    setup(1);threads[2].state=READY;threads[3].state=BLOCKED;
    CHECK(thread_wake_event(4));scheduler_irq_return();CHECK(current==2);
    CHECK(event_pending && !pending);
    scheduler_irq_return();CHECK(current==2);
    ++host_ticks;scheduler_tick();scheduler_irq_return();CHECK(current==3 && !event_pending);
    /* Stress blocked/ready transitions. Each early slice has a PIT tick,
     * and all three normal peers progress under repeated event wake requests. */
    setup(0);threads[2].state=READY;
    unsigned int ran[4]={0};
    for(unsigned int n=0;n<120;++n) {
        ++ran[current];unsigned int target=current==3 ? 0 : 3;
        threads[target].state=BLOCKED;CHECK(thread_wake_event(threads[target].id));
        unsigned int before=current;scheduler_irq_return();CHECK(current==before);
        ++host_ticks;scheduler_tick();scheduler_irq_return();CHECK(current!=before);
    }
    CHECK(ran[0]>=39 && ran[2]>=39 && ran[3]>=39);
    /* IF-clear context is handled by the architecture: no callback switch. */
    setup(3);CHECK(thread_wake_event(3));CHECK(current==0 && pending && !host_if);
    return 0;
}
