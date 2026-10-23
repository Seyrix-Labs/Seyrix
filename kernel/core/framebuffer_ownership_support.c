#include <seyrix/arch.h>
#include <seyrix/irq.h>
#include <seyrix/pci_routing.h>
#include <seyrix/process.h>

#if !defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
#error "ownership support is exclusive to the read-only diagnostic profile"
#endif

/* The diagnostic never enables interrupts or starts a process runtime. These
 * fail-closed symbols satisfy the shared IDT and PCI code without linking the
 * scheduler, process, IRQ routing, or device activation layers. */
bool irq_in_dispatch(void) { return false; }
void pci_routing_reset(void) { }
void process_reap(void) { }
void process_irq_check(const struct exception_frame *frame) { (void)frame; }

_Noreturn static void unexpected_entry(void)
{
    arch_disable_interrupts();
    arch_halt();
}

void process_gateway(struct exception_frame *frame)
{
    (void)frame;
    unexpected_entry();
}

_Noreturn void process_fault(const struct exception_frame *frame)
{
    (void)frame;
    unexpected_entry();
}

void irq_dispatch(const struct exception_frame *frame)
{
    (void)frame;
    unexpected_entry();
}

void scheduler_irq_return(void) { unexpected_entry(); }
