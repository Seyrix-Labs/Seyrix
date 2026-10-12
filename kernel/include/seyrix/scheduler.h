#ifndef SEYRIX_SCHEDULER_H
#define SEYRIX_SCHEDULER_H
#include <stdint.h>
#include <stdbool.h>
enum thread_state { READY, RUNNING, BLOCKED, TERMINATED };
/* Stack image: r15,r14,r13,r12,rbp,rbx,return RIP. IRQ frames preserve
 * caller-saved registers and RFLAGS; ordinary calls obey SysV. */
struct thread_context { uint64_t rsp; };
void arch_context_switch(struct thread_context *old, const struct thread_context *next);
void scheduler_init(void);
void scheduler_enable_preemption(void);
uint64_t thread_create(void (*entry)(void *), void *argument);
void thread_yield(void);
void thread_block(void);
/* Atomic wait: caller holds IF clear, return still has IF clear. */
void thread_block_locked(void);
uint64_t thread_current_id(void);
unsigned int thread_live_count(void);
bool thread_wake(uint64_t id);
/* Graphics event wake: bounded early round-robin request, no inline switch. */
bool thread_wake_event(uint64_t id);
_Noreturn void thread_exit(void);
void thread_reap(void);
void preempt_disable(void);
void preempt_enable(void);
void scheduler_tick(void);
void scheduler_irq_return(void);
void scheduler_self_test(void);
struct process;
struct process_args;
uint64_t thread_create_user_args(struct process *, uint64_t rip, const struct process_args *);
uint64_t thread_create_user(struct process *p, uint64_t rip);
struct process *thread_current_process(void);
bool thread_gateway_step(unsigned int expected);
void thread_cancel_process(struct process *p);
void scheduler_process_stats(void);
void scheduler_process_teardown_test(struct process *p);
#endif
