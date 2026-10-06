#ifndef SEYRIX_PCI_MAPPING_H
#define SEYRIX_PCI_MAPPING_H
#include <seyrix/pci.h>
struct pci_mapping { uint64_t base, length, pages, table_frames; volatile uint8_t *pointer; bool active; };
bool pci_map_bar(struct pci_device device, unsigned int index, uint64_t offset,
                 uint64_t length, uint64_t virtual_base, struct pci_mapping *mapping);
bool pci_unmap_bar(struct pci_mapping *mapping);
uint64_t pci_bar_mapping_pages(void);
#endif

