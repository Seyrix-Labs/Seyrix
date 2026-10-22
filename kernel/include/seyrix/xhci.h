#ifndef SEYRIX_XHCI_H
#define SEYRIX_XHCI_H
#include <stdbool.h>
#include <stdint.h>
#include <seyrix/pci.h>
#include <seyrix/shutdown.h>
#define XHCI_TRBS 256u
struct xhci_trb { uint64_t parameter; uint32_t status, control; };
_Static_assert(sizeof(struct xhci_trb) == 16, "xHCI TRB layout");
struct xhci_ring { volatile struct xhci_trb *trbs; uint64_t device_address; unsigned int next; bool cycle; };
/* CPU producer, controller consumer. One outstanding TD per endpoint/command.
 * device_address is controller-visible; page remains pinned for controller lifetime.
 * Publish control/cycle last. */
void xhci_ring_init(struct xhci_ring *ring, void *memory, uint64_t device_address);
uint64_t xhci_ring_push(struct xhci_ring *ring, uint64_t parameter, uint32_t status, uint32_t control);
bool xhci_init(struct pci_device pci);
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
bool xhci_storage_experimental_run(void);
#endif
#ifdef SEYRIX_USB_STORAGE_REBOOT_VERIFIER
bool xhci_storage_reboot_verify_run(const void *,size_t);
#endif
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
void xhci_storage_physical_preflight_run(void);
#endif
struct shutdown_result xhci_shutdown(void);
void xhci_stats(void);
void xhci_ring_self_test(void);
void xhci_event_self_test(void);
#endif
