#ifndef SEYRIX_PCI_ROUTING_H
#define SEYRIX_PCI_ROUTING_H
#include <seyrix/pci.h>
#define AML_MAX_BYTES 131072u
#define AML_MAX_NODES 2048u
#define ACPI_MAX_PRT 1024u
#define ACPI_MAX_ROOTS 16u
struct pci_intx_route {
    uint32_t gsi;
    uint32_t source_index;
    uint16_t root, scope, source;
    uint8_t pin;
    bool low, level, shared;
};
struct acpi_pci_root { uint16_t segment, node; uint8_t first_bus, last_bus; };
/* Boot-only transactional namespace. No firmware writes or allocation. */
void acpi_routing_reset(void);
bool acpi_routing_load(const uint8_t *aml, size_t length);
bool acpi_routing_finish(void);
unsigned int acpi_pci_roots(const struct acpi_pci_root **roots);
bool acpi_prt_lookup(uint16_t scope, uint8_t device, uint8_t function, uint8_t pin, struct pci_intx_route *route);
bool acpi_pci_child(uint16_t parent, uint8_t device, uint8_t function, uint16_t *node);
const char *acpi_routing_path(uint16_t node);
bool acpi_irq_resource(const uint8_t *data, size_t length, uint32_t index, struct pci_intx_route *route);
bool acpi_bus_resource(const uint8_t *data, size_t length, uint8_t *first, uint8_t *last);
bool pci_resolve_intx(struct pci_device device, uint8_t pin, struct pci_intx_route *route);
void pci_routing_reset(void);
bool pci_intx_swizzle(uint8_t pin, uint8_t device, uint8_t *parent_pin);
#endif
