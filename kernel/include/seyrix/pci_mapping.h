#ifndef SEYRIX_PCI_MAPPING_H
#define SEYRIX_PCI_MAPPING_H
#include <seyrix/pci.h>
struct pci_mapping {
    uint64_t base, length, pages, table_frames;
    uint64_t physical_base, mapped_pages;
    uint32_t claim_generation, borrow_generation;
    uint16_t claim_slot, borrow_slot;
    volatile uint8_t *pointer;
    bool active, borrowed;
};
/* Maps only a size-known resource returned by active BAR sizing. A contained
 * request for an already-mapped page of the same BAR is a borrowed view; its
 * parent mapping remains pinned until that unique borrow handle is released.
 * Failed rollback leaves a permanent quarantined range reservation. This
 * function never probes PCI configuration space or modifies command bits. */
bool pci_map_bar(struct pci_device device, unsigned int index, const struct pci_bar *bar,
                 uint64_t offset, uint64_t length, uint64_t virtual_base,
                 struct pci_mapping *mapping);
bool pci_unmap_bar(struct pci_mapping *mapping);
uint64_t pci_bar_mapping_pages(void);
#endif

