#include <seyrix/sync.h>
irq_state arch_irq_save(void)
{
    uint64_t flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return flags;
}
bool arch_irq_enabled(void)
{
    uint64_t flags;
    __asm__ volatile ("pushfq; popq %0" : "=r"(flags) : : "memory");
    return (flags & 0x200) != 0;
}
void arch_irq_restore(irq_state state)
{
    if ((state & 0x200) != 0) {
        __asm__ volatile ("sti" : : : "memory");
    } else {
        __asm__ volatile ("cli" : : : "memory");
    }
}
void arch_irq_enable(void) { __asm__ volatile ("sti" : : : "memory"); }
void arch_idle_wait(void)
{
    /* Atomic enable-and-sleep: interrupts cannot arrive between STI and HLT. */
    __asm__ volatile ("sti; hlt" : : : "memory");
}
