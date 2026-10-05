#include <seyrix/irq.h>
#include <seyrix/time.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
static void require(bool condition)
{
    if (!condition) { kernel_panic("Phase 2 self-test failed"); }
}
static void test_handler(void *context)
{
    unsigned int *calls = context;
    ++*calls;
    require(!arch_irq_enabled());
    require(!irq_remove(1, context));
    require(!irq_set_mask(1, context, false));
    require(!irq_register(3, context, test_handler, context));
}
void irq_self_test(void)
{
    unsigned int calls = 0, other = 0;
    for (unsigned int line = 0; line < 16; ++line) { require(irq_is_masked(line)); }
    require(!irq_vector_valid(0) && !irq_vector_valid(31) && !irq_vector_valid(48) && !irq_vector_valid(256));
    require(irq_vector_valid(32) && irq_vector_valid(47));
    require(!irq_register(256, &calls, test_handler, &calls));
    require(!irq_register(2, &calls, test_handler, &calls));
    require(!irq_register(1, 0, test_handler, &calls));
    require(!irq_register(1, &calls, 0, &calls));
    require(irq_register(1, &calls, test_handler, &calls));
    require(!irq_register(1, &calls, test_handler, &calls));
    require(!irq_register(1, &other, test_handler, &calls));
    require(!irq_remove(1, &other) && !irq_set_mask(1, &other, false));
    require(irq_set_mask(1, &calls, false) && !irq_is_masked(1));
    require(irq_set_mask(1, &calls, true) && irq_is_masked(1));
    /* Software delivery exercises returning stub/register restoration and callback
     * ownership rules. Physical timer delivery separately proves PIC EOI. */
    __asm__ volatile ("int $33" : : : "memory");
    require(calls == 1 && irq_ack_count(1) == 1);
    require(irq_remove(1, &calls) && irq_is_masked(1));
    __asm__ volatile ("int $33" : : : "memory");
    require(calls == 1 && irq_ack_count(1) == 2);
    require(!irq_remove(1, &calls));
    require(irq_register(1, &other, test_handler, &calls) && irq_remove(1, &other));
    require(irq_register(8, &calls, test_handler, &calls));
    require(irq_set_mask(8, &calls, false) && !irq_is_masked(8) && !irq_is_masked(2));
    require(irq_remove(8, &calls) && irq_is_masked(8) && irq_is_masked(2));
    log_text("PASS: IRQ ownership, registration/removal, dispatch, vectors, masks, cascade.\n");
}
void phase2_self_test(void)
{
    require(!arch_irq_enabled());
    irq_self_test();
    irq_state outer = arch_irq_save(), inner = arch_irq_save();
    arch_irq_restore(inner); require(!arch_irq_enabled());
    arch_irq_restore(outer); require(!arch_irq_enabled());
    require(timer_init() && !timer_init());
    unsigned int conflict = 0;
    require(!irq_register(0, &conflict, test_handler, &conflict));
    require(!irq_remove(0, &conflict));
    require(timer_shutdown() && !timer_shutdown() && irq_is_masked(0));
    require(timer_init() && !irq_is_masked(0) && kernel_ticks() == 0);
    for (unsigned int line = 1; line < 16; ++line) { require(irq_is_masked(line)); }
    log_text("PASS: Timer exclusive ownership, shutdown/restart, unused IRQ masking.\n");
}
void phase2_live_test(void)
{
    require(arch_irq_enabled());
    timer_mask_self_test();
    struct spinlock first = SPINLOCK_INIT, second = SPINLOCK_INIT;
    irq_state outer = spin_lock_irqsave(&first), inner = spin_lock_irqsave(&second);
    require(!arch_irq_enabled());
    spin_unlock_irqrestore(&second, inner); require(!arch_irq_enabled());
    spin_unlock_irqrestore(&first, outer); require(arch_irq_enabled());
    log_text("PASS: Interrupt state restore and nested IRQ-safe spinlocks.\n");
    uint64_t before = kernel_ticks(), time = kernel_time_ns();
    while (kernel_ticks() < before + 100) { arch_idle_wait(); }
    irq_state state = arch_irq_save();
    require(kernel_ticks() >= before + 100 && kernel_time_ns() > time);
    require(irq_ack_count(0) == kernel_ticks());
    arch_irq_restore(state);
    log_hex("Timer ticks: ", kernel_ticks());
    log_hex("Kernel time ns: ", kernel_time_ns());
    log_text("PASS: Timer delivery, monotonic time, EOI, HLT wake-up.\n");
#if SEYRIX_TEST_MODE == 11
    before = kernel_ticks(); time = kernel_time_ns();
    while (kernel_ticks() < before + 3000) { arch_idle_wait(); }
    state = arch_irq_save();
    require(kernel_time_ns() > time && irq_ack_count(0) == kernel_ticks());
    arch_irq_restore(state);
    log_hex("Extended timer ticks: ", kernel_ticks());
    log_hex("Extended kernel time ns: ", kernel_time_ns());
    log_text("PASS: Extended repeated timer delivery.\n");
#endif
}
