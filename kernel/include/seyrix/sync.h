#ifndef SEYRIX_SYNC_H
#define SEYRIX_SYNC_H
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
typedef uint64_t irq_state;
irq_state arch_irq_save(void);
void arch_irq_restore(irq_state state);
bool arch_irq_enabled(void);
void arch_irq_enable(void);
void arch_idle_wait(void);
/* Nonrecursive; never take from NMI. Release in reverse acquisition order.
 * irqsave prevents local interrupt deadlock; atomic flag supports future SMP. */
struct spinlock { atomic_flag held; };
#define SPINLOCK_INIT { ATOMIC_FLAG_INIT }
static inline irq_state spin_lock_irqsave(struct spinlock *lock)
{
    irq_state state = arch_irq_save();
    while (atomic_flag_test_and_set_explicit(&lock->held, memory_order_acquire)) {
        __asm__ volatile ("pause");
    }
    return state;
}
static inline void spin_unlock_irqrestore(struct spinlock *lock, irq_state state)
{
    atomic_flag_clear_explicit(&lock->held, memory_order_release);
    arch_irq_restore(state);
}
#endif
