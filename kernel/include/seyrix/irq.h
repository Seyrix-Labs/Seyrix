#ifndef SEYRIX_IRQ_H
#define SEYRIX_IRQ_H
#include <stdbool.h>
#include <stdint.h>
#include <seyrix/cpu.h>
/* Backend owns routing and acknowledgement; generic callers use line IDs.
 * Init once with IF clear; backend storage must have permanent lifetime.
 * Routes immutable until a future routing API exists. */
struct irq_controller {
    unsigned int lines;
    int (*line_for_vector)(uint64_t vector);
    bool (*mask)(unsigned int line, bool masked);
    bool (*is_masked)(unsigned int line);
    bool (*begin)(unsigned int line);
    void (*end)(unsigned int line);
};
const struct irq_controller *arch_interrupt_controller_init(void);
void irq_init(const struct irq_controller *controller);
typedef void (*irq_handler)(void *context);
/* Exclusive owner identity must remain alive through removal. Callback/context
 * remain alive until remove returns. Start masked; owner explicitly unmasks.
 * Single CPU: mutation from callbacks rejected; no nested IRQ dispatch.
 * No allocation, blocking, STI, PMM/VMM operations or NMI use in callbacks. */
bool irq_register(unsigned int line, const void *owner, irq_handler handler, void *context);
bool irq_remove(unsigned int line, const void *owner);
bool irq_set_mask(unsigned int line, const void *owner, bool masked);
bool irq_is_masked(unsigned int line);
bool irq_vector_valid(uint64_t vector);
void irq_dispatch(const struct exception_frame *frame);
uint64_t irq_ack_count(unsigned int line);
void irq_self_test(void);
#endif
