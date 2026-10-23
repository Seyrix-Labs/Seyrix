#ifndef SEYRIX_PCI_H
#define SEYRIX_PCI_H
#include <stdbool.h>
#include <stdint.h>
#include <seyrix/acpi.h>
#include <seyrix/irq.h>
enum pci_backend { PCI_CONFIG_NONE, PCI_CONFIG_LEGACY, PCI_CONFIG_ECAM };
/* Passive discovery can report the currently assigned base and BAR type, but
 * it cannot know the implemented size without an active configuration write.
 * An unassigned zero base does not establish that no BAR is implemented. */
struct pci_bar {
    uint64_t base, size;
    bool assigned, size_known, wide, io, prefetchable, upper_half;
};
struct pci_device {
    uint8_t bus, device, function;
    uint16_t segment, vendor_id, device_id;
    uint8_t class_code, subclass, prog_if, header_type, msi_cap, msix_cap;
    enum pci_backend backend;
    bool capabilities_valid;
    struct pci_bar bars[6];
};
typedef bool (*pci_visit)(struct pci_device device, uint32_t class_code, void *context);
bool pci_ecam_address(const struct acpi_ecam *allocation, struct pci_device device,
                      unsigned int offset, unsigned int width, uint64_t *physical);
enum pci_backend pci_config_backend(struct pci_device device);
bool pci_config_read8(struct pci_device device, unsigned int offset, uint8_t *value);
bool pci_config_read16(struct pci_device device, unsigned int offset, uint16_t *value);
bool pci_config_read32(struct pci_device device, unsigned int offset, uint32_t *value);
bool pci_config_write8(struct pci_device device, unsigned int offset, uint8_t value);
bool pci_config_write16(struct pci_device device, unsigned int offset, uint16_t value);
bool pci_config_write32(struct pci_device device, unsigned int offset, uint32_t value);
/* True after an active BAR probe cannot verify restoration. Quarantine is
 * permanent until reboot; resource mappings must reject the function. */
bool pci_resource_probe_quarantined(struct pci_device device);
bool pci_legacy_read32(struct pci_device device, unsigned int offset, uint32_t *value);
uint64_t pci_config_mapping_count(void);
void pci_config_init(void);
uint32_t pci_read(struct pci_device device, uint8_t offset);
void pci_write(struct pci_device device, uint8_t offset, uint32_t value);
void pci_enumerate(pci_visit visit, void *context);
bool pci_decode_mmio_bar(uint32_t low, uint32_t high, uint32_t mask_low,
                         uint32_t mask_high, struct pci_bar *bar);
/* ACTIVE probe: temporarily disables I/O and memory decode and writes BAR
 * sizing masks. Call only during authorized device initialization with bus
 * mastering already disabled. */
bool pci_probe_mmio_bar_size(struct pci_device device, unsigned int index, struct pci_bar *bar);
bool pci_probe_bar_size(struct pci_device device, unsigned int index, struct pci_bar *bar);
void pci_command(struct pci_device device, uint16_t command);
bool pci_message_capabilities(const uint32_t config[64], uint8_t *msi, uint8_t *msix);
bool pci_probe_capabilities(struct pci_device device, uint8_t *msi, uint8_t *msix);
void pci_self_test(void);
bool pci_find_capability(struct pci_device device, uint8_t id, uint8_t *location);
void phase6b2_self_test(void);
struct pci_irq;
struct pci_mmio_range { uint64_t base, length; };
bool pci_interrupt_quiesce(struct pci_device device);
bool pci_request_interrupt_ex(struct pci_device device,irq_handler handler,void *context,unsigned int allowed,
                              const struct pci_mmio_range *excluded,unsigned int count,struct pci_irq **handle);
struct pci_irq_accounting { uint64_t live, released, quarantined, table_pages, architecture_frames; };
void pci_interrupt_accounting(struct pci_irq_accounting *out);
bool pci_bar_region(const struct pci_bar *bar,unsigned int bir,uint64_t offset,uint64_t bytes,uint64_t *physical);
#if defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
uint64_t pci_diagnostic_config_write_attempts(void);
uint64_t pci_diagnostic_bar_probe_attempts(void);
void pci_diagnostic_note_bar_probe_attempt(void);
#endif
enum pci_irq_mode { PCI_IRQ_INTX=1, PCI_IRQ_MSI=2, PCI_IRQ_MSIX=4, PCI_IRQ_DEFAULT=7 };
bool pci_request_interrupt(struct pci_device device, irq_handler handler, void *context,
                           unsigned int allowed, struct pci_irq **handle);
bool pci_interrupt_enable(struct pci_irq *handle);
bool pci_interrupt_disable(struct pci_irq *handle);
bool pci_release_interrupt(struct pci_irq *handle);
unsigned int pci_interrupt_vector(const struct pci_irq *handle);
enum pci_irq_mode pci_interrupt_mode(const struct pci_irq *handle);
uint64_t pci_interrupt_mapping_pages(const struct pci_irq *handle);
struct pci_irq_route_info {
    struct pci_device device;
    uint32_t gsi, source_index;
    unsigned int vector, ioapic_chip, ioapic_entry;
    uint16_t acpi_root, acpi_scope, acpi_source;
    uint8_t pin;
    bool low, level, shared, ioapic;
};
bool pci_interrupt_route(const struct pci_irq *handle, struct pci_irq_route_info *out);
void pci_interrupt_diagnostics(const struct pci_irq *handle);
#endif





