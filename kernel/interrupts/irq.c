#include <seyrix/irq.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>
static const struct irq_controller *controller;
static struct spinlock lock = SPINLOCK_INIT;
static struct { const void *owner; irq_handler handler; void *context; uint64_t acks; } slots[256];
static bool dispatching;
void irq_init(const struct irq_controller *backend)
{
    if (controller || arch_irq_enabled() || !backend || backend->lines > 256 ||
        !backend->mask || !backend->is_masked || !backend->line_for_vector || !backend->begin || !backend->end) {
        kernel_panic("Invalid IRQ initialization");
    }
    controller = backend;
}
bool irq_register(unsigned int line, const void *owner, irq_handler handler, void *context)
{
    irq_state state = spin_lock_irqsave(&lock);
    bool ok = controller && line < controller->lines && owner && handler && !dispatching && !slots[line].owner;
    if (ok) { ok = controller->mask(line, true); }
    if (ok) { slots[line].owner = owner; slots[line].handler = handler; slots[line].context = context; }
    spin_unlock_irqrestore(&lock, state);
    return ok;
}
bool irq_set_mask(unsigned int line, const void *owner, bool masked)
{
    irq_state state = spin_lock_irqsave(&lock);
    bool ok = controller && line < controller->lines && owner && !dispatching && slots[line].owner == owner;
    if (ok) { ok = controller->mask(line, masked); }
    spin_unlock_irqrestore(&lock, state);
    return ok;
}
bool irq_remove(unsigned int line, const void *owner)
{
    irq_state state = spin_lock_irqsave(&lock);
    bool ok = controller && line < controller->lines && owner && !dispatching && slots[line].owner == owner;
    if (ok) { ok = controller->mask(line, true); }
    if (ok) { slots[line].owner = 0; slots[line].handler = 0; slots[line].context = 0; }
    spin_unlock_irqrestore(&lock, state);
    return ok;
}
bool irq_is_masked(unsigned int line)
{
    irq_state state = spin_lock_irqsave(&lock);
    bool masked = !controller || line >= controller->lines || controller->is_masked(line);
    spin_unlock_irqrestore(&lock, state);
    return masked;
}
bool irq_vector_valid(uint64_t vector)
{
    if (!controller || vector < 32 || vector >= 256) { return false; }
    int line = controller->line_for_vector(vector);
    return line >= 0 && (unsigned int)line < controller->lines;
}
void irq_dispatch(const struct exception_frame *frame)
{
    if (!irq_vector_valid(frame->vector)) { kernel_panic("Unrouted interrupt vector"); }
    unsigned int line = (unsigned int)controller->line_for_vector(frame->vector);
    if (!controller->begin(line)) { return; }
    if (dispatching || arch_irq_enabled()) { kernel_panic("Nested IRQ dispatch"); }
    dispatching = true;
    if (slots[line].handler) { slots[line].handler(slots[line].context); }
    else { (void)controller->mask(line, true); }
    dispatching = false;
    controller->end(line);
    ++slots[line].acks;
}
uint64_t irq_ack_count(unsigned int line)
{
    irq_state state = spin_lock_irqsave(&lock);
    uint64_t count = controller && line < controller->lines ? slots[line].acks : 0;
    spin_unlock_irqrestore(&lock, state);
    return count;
}
