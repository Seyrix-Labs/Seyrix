#include <seyrix/irq.h>
#include <seyrix/lapic.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>
static const struct irq_controller *controller;
static struct spinlock lock = SPINLOCK_INIT;
static struct { const void *owner; irq_handler handler; void *context; uint64_t acks; } slots[256];
static bool dispatching;
bool irq_in_dispatch(void) { return dispatching; }
static bool message_mask[256], message_reserved[256], vector_published[256];
static bool message_vector(unsigned int vector) { return vector >= 0x50 && vector <= 0xef && vector != 0x80; }
bool irq_allocate_vector(const void *owner, irq_handler handler, void *context, unsigned int *vector)
{
    irq_state state = spin_lock_irqsave(&lock);
    bool ok = false;
    if (controller && owner && handler && vector && !dispatching) {
        for (unsigned int i = 0x50; i <= 0xef; ++i) {
            if (!message_vector(i) || message_reserved[i]) { continue; }
            slots[i].owner = owner; slots[i].handler = handler; slots[i].context = context;
            message_reserved[i] = true; message_mask[i] = true; *vector = i; ok = true; break;
        }
    }
    spin_unlock_irqrestore(&lock,state); return ok;
}
bool irq_allocate_message(const void *owner, irq_handler handler, void *context, unsigned int *vector)
{
    return irq_allocate_vector(owner,handler,context,vector);
}
bool irq_claim_vector(unsigned int vector, const void *owner, irq_handler handler, void *context)
{
    irq_state state = spin_lock_irqsave(&lock);
    bool ok = controller && message_vector(vector) && owner && handler && !dispatching && !message_reserved[vector];
    if (ok) {
        slots[vector].owner = owner; slots[vector].handler = handler; slots[vector].context = context;
        message_reserved[vector] = true; message_mask[vector] = true;
    }
    spin_unlock_irqrestore(&lock,state); return ok;
}
bool irq_release_vector(unsigned int vector, const void *owner)
{
    irq_state state = spin_lock_irqsave(&lock);
    bool ok = message_vector(vector) && owner && !dispatching && slots[vector].owner == owner &&
        message_reserved[vector] && message_mask[vector] && !vector_published[vector] && !lapic_vector_pending(vector);
    if (ok) {
        slots[vector].owner = 0; slots[vector].handler = 0; slots[vector].context = 0;
        slots[vector].acks = 0; message_reserved[vector] = false;
    }
    spin_unlock_irqrestore(&lock,state); return ok;
}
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
    if (message_vector(line)) {
        bool ok = owner && !dispatching && slots[line].owner == owner;
        if (ok) { message_mask[line] = masked; if (!masked) { vector_published[line] = true; } }
        spin_unlock_irqrestore(&lock,state); return ok;
    }
    bool ok = controller && line < controller->lines && owner && !dispatching && slots[line].owner == owner;
    if (ok) { ok = controller->mask(line, masked); }
    spin_unlock_irqrestore(&lock, state);
    return ok;
}
bool irq_remove(unsigned int line, const void *owner)
{
    irq_state state = spin_lock_irqsave(&lock);
    if (message_vector(line)) {
        bool ok = owner && !dispatching && slots[line].owner == owner;
        if (ok) { message_mask[line] = true; slots[line].owner = 0; slots[line].handler = 0; slots[line].context = 0; }
        spin_unlock_irqrestore(&lock,state); return ok;
    }
    bool ok = controller && line < controller->lines && owner && !dispatching && slots[line].owner == owner;
    if (ok) { ok = controller->mask(line, true); }
    if (ok) { slots[line].owner = 0; slots[line].handler = 0; slots[line].context = 0; }
    spin_unlock_irqrestore(&lock, state);
    return ok;
}
bool irq_is_masked(unsigned int line)
{
    irq_state state = spin_lock_irqsave(&lock);
    if (message_vector(line)) { bool masked = !message_reserved[line] || message_mask[line]; spin_unlock_irqrestore(&lock,state); return masked; }
    bool masked = !controller || line >= controller->lines || controller->is_masked(line);
    spin_unlock_irqrestore(&lock, state);
    return masked;
}
bool irq_vector_valid(uint64_t vector)
{
    if (!controller || vector < 32 || vector >= 256) { return false; }
    if (vector == 255 || (message_vector((unsigned int)vector) && message_reserved[vector])) { return true; }
    int line = controller->line_for_vector(vector);
    return line >= 0 && (unsigned int)line < controller->lines;
}
void irq_dispatch(const struct exception_frame *frame)
{
    if (!irq_vector_valid(frame->vector)) { kernel_panic("Unrouted interrupt vector"); }
    if (frame->vector == 255) { return; }
    if (message_vector((unsigned int)frame->vector)) {
        unsigned int vector = (unsigned int)frame->vector;
        if (dispatching || arch_irq_enabled()) { kernel_panic("Nested MSI dispatch"); }
        dispatching = true;
        if (!message_mask[vector] && slots[vector].handler) { slots[vector].handler(slots[vector].context); }
        dispatching = false; lapic_eoi(); ++slots[vector].acks; return;
    }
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
    uint64_t count = controller && (line < controller->lines || message_vector(line)) ? slots[line].acks : 0;
    spin_unlock_irqrestore(&lock, state);
    return count;
}
