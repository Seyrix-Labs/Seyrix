#ifndef SEYRIX_IOAPIC_H
#define SEYRIX_IOAPIC_H
#include <seyrix/acpi.h>
#include <seyrix/irq.h>
#define IOAPIC_MAX_ENTRIES 120u
struct ioapic_info { uint32_t address, gsi_base, version; unsigned int entries; uint8_t id; };
bool ioapic_ranges_valid(const struct ioapic_info *info, unsigned int count);
bool ioapic_find_gsi(const struct ioapic_info *info, unsigned int count, uint32_t gsi, unsigned int *chip, unsigned int *entry);
bool ioapic_init(void);
const struct ioapic_info *ioapic_get_info(unsigned int *count);
/* BSP, IF clear or IRQ-save protected; no callbacks/NMI. Routes start masked.
 * Removal masks hardware before quarantining its vector. Never reuse a posted
 * vector. Driver deasserts a level source before removal. */
bool ioapic_request(uint32_t gsi, bool low, bool level, const void *owner, irq_handler handler, void *context, unsigned int *vector);
bool ioapic_request_isa(unsigned int irq, const void *owner, irq_handler handler, void *context, unsigned int *vector);
bool ioapic_set_mask(uint32_t gsi, const void *owner, bool masked);
bool ioapic_release(uint32_t gsi, const void *owner);
typedef bool (*irq_claim_handler)(void *context);
struct ioapic_shared_stats { uint64_t total, claimed, unclaimed, eois; unsigned int handlers, enabled; bool storm_masked; };
/* Sharing is explicit and level-only. Each owner starts disabled. Dispatcher
 * invokes enabled owners and generic IRQ dispatch sends one LAPIC EOI after all. */
bool ioapic_request_shared(uint32_t gsi, bool low, bool level, const void *owner, irq_claim_handler handler, void *context, unsigned int *vector);
bool ioapic_shared_mask(uint32_t gsi, const void *owner, bool masked);
bool ioapic_shared_release(uint32_t gsi, const void *owner);
bool ioapic_shared_accounting(uint32_t gsi, struct ioapic_shared_stats *out);
void phase6b1_self_test(void);
#endif
