#include <seyrix/scheduler.h>
#include <seyrix/irq.h>
#include <seyrix/sync.h>
#include <seyrix/time.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/usb.h>
#include <seyrix/nvme.h>
#include <seyrix/ahci.h>
#include <seyrix/virtio_block.h>
#include <seyrix/framebuffer.h>
#include "io.h"
/* 1193182 Hz nominal PC PIT; divisor 11932 gives approximately 100 Hz.
 * Fixed divisor avoids drift from treating each tick as exactly 10 ms. */
#define PIT_DIVISOR 11932u
#define PIT_HZ UINT64_C(1193182)
static const char timer_owner;
static bool active;
static uint64_t ticks;
static void timer_interrupt(void *context)
{
    (void)context;
    if (ticks != UINT64_MAX) { ++ticks; }
    framebuffer_boot_trace_tick(ticks);
    scheduler_tick();
#ifndef SEYRIX_STORAGE_IDENTITY
    usb_topology_tick();
    nvme_tick();
#endif
    ahci_tick();
#ifndef SEYRIX_STORAGE_IDENTITY
    virtio_block_tick();
#endif
    framebuffer_visibility_tick();
}
bool timer_init(void)
{
    if (arch_irq_enabled() || active || !irq_register(0, &timer_owner, timer_interrupt, 0)) { return false; }
    outb(0x43, 0x34); /* Channel 0, lo/hi, periodic rate generator mode 2. */
    outb(0x40, (uint8_t)(PIT_DIVISOR & 255));
    outb(0x40, (uint8_t)(PIT_DIVISOR >> 8));
    active = true;
    if (!irq_set_mask(0, &timer_owner, false)) {
        (void)irq_remove(0, &timer_owner); active = false; return false;
    }
    return true;
}
bool timer_shutdown(void)
{
    if (arch_irq_enabled() || !active || !irq_remove(0, &timer_owner)) { return false; }
    outb(0x43, 0x30); /* Stop periodic operation: mode 0, maximum one-shot count. */
    outb(0x40, 0); outb(0x40, 0);
    active = false;
    return true;
}
uint64_t kernel_ticks(void)
{
    irq_state state = arch_irq_save();
    uint64_t value = ticks;
    arch_irq_restore(state);
    return value;
}
uint64_t timer_period_ns(void) { return PIT_DIVISOR * UINT64_C(1000000000) / PIT_HZ; }
static uint64_t benchmark_tsc(void)
{ uint32_t lo,hi; __asm__ volatile("rdtsc":"=a"(lo),"=d"(hi)::"memory"); return ((uint64_t)hi<<32)|lo; }
static unsigned int benchmark_count(void)
{
    /* Only the timer owner accesses the latch. Interrupt callback never reads
     * counter data, so interrupts can remain in the caller's original state. */
    outb(0x43,0); unsigned int low=inb(0x40); return low|((unsigned int)inb(0x40)<<8);
}
uint64_t timer_benchmark_tsc_hz(void)
{
    if (!active) { return 0; }
    uint64_t start=benchmark_tsc(), counts=0;
    unsigned int previous=benchmark_count();
    for (unsigned int attempts=0;attempts<2000000;++attempts) {
        unsigned int current=benchmark_count();
        if (previous>PIT_DIVISOR || current>PIT_DIVISOR) { return 0; }
        counts+=previous>=current ? previous-current : previous+PIT_DIVISOR-current;
        previous=current;
        if (counts>=4*PIT_DIVISOR) {
            uint64_t elapsed=benchmark_tsc()-start;
            return elapsed>UINT64_MAX/PIT_HZ ? 0 : elapsed*PIT_HZ/counts;
        }
    }
    return 0;
}
uint64_t kernel_time_ns(void)
{
    uint64_t value = kernel_ticks();
    /* Integer period rounded down (<1 ns error per tick), saturate at ~584 y. */
    uint64_t period = timer_period_ns();
    return value > UINT64_MAX / period ? UINT64_MAX : value * period;
}
void timer_mask_self_test(void)
{
    /* Test fixture only: PIT channel 2 one-shot measures ~30ms while IRQ0 is
     * masked and IF remains set. Bounded polling is never the kernel clock.
     * Preserve port 61 gate/speaker state; channel 2 otherwise has no owner. */
    irq_state state = arch_irq_save();
    if (!active || !irq_set_mask(0, &timer_owner, true)) { kernel_panic("Timer mask setup failed"); }
    uint64_t before = ticks;
    uint8_t speaker = inb(0x61);
    outb(0x61, (uint8_t)(speaker & 0xfc));
    outb(0x43, 0xb0);
    outb(0x42, 0xd3); outb(0x42, 0x8b); /* 35795 counts. */
    outb(0x61, (uint8_t)((speaker & 0xfc) | 1));
    arch_irq_restore(state);
    unsigned int attempts = 0;
    while ((inb(0x61) & 0x20) == 0 && attempts < 10000000) { ++attempts; }
    state = arch_irq_save();
    outb(0x61, speaker);
    if (attempts == 10000000 || ticks != before || !irq_is_masked(0)) {
        kernel_panic("Masked timer delivered or PIT test timed out");
    }
    if (!irq_set_mask(0, &timer_owner, false)) { kernel_panic("Timer unmask failed"); }
    arch_irq_restore(state);
    log_text("PASS: Hardware timer masking suppresses delivery with IF set.\n");
}
