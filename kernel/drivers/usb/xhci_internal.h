#ifndef SEYRIX_XHCI_INTERNAL_H
#define SEYRIX_XHCI_INTERNAL_H
#include <seyrix/xhci.h>
#include <seyrix/irq.h>
#include <seyrix/usb.h>
#include <seyrix/pci_mapping.h>
#define XHCI_DEVICES 8u
#define XHCI_DMA_PAGES 128u
struct xhci_controller;
struct xhci_device {
    struct xhci_controller *controller;
    unsigned int slot, port, speed, speed_id, dci;
    uint64_t input_phys, output_phys, buffer_phys, report_phys;
    uint32_t *input, *output;
    uint8_t *buffer, *report;
    struct xhci_ring control, interrupt;
    struct hid_keyboard keyboard;
    struct usb_keyboard_interface interface;
    uint64_t report_trb;
    bool active;
};
struct xhci_request {
    uint64_t expected, data, setup;
    unsigned int slot, endpoint;
    volatile unsigned int code, result_slot, remaining;
    volatile bool done;
};
struct xhci_controller {
    struct pci_device pci;
    struct pci_bar bar;
    struct pci_mapping bar_mapping;
    volatile uint8_t *mmio;
    uint32_t op, runtime, doorbell, context_size;
    unsigned int ports, slots, irq, device_count, event_index;
    bool event_cycle, running, failed, first_input, published, capabilities_valid, port_power_control;
    bool irq_owned, message_irq, using_msix, first_transfer, poll_mode;
    struct pci_irq *pci_irq;
    uint64_t poll_events, isr_calls;
    uint64_t mapping_pages;
    uint64_t pages[XHCI_DMA_PAGES]; unsigned int page_count;
    uint64_t dcbaa_phys, event_phys, erst_phys;
    uint64_t *dcbaa;
    volatile struct xhci_trb *events;
    struct xhci_ring command;
    struct xhci_request request;
    struct xhci_device devices[XHCI_DEVICES];
    uint8_t port_major[256];
    uint64_t interrupts, reports, unexpected, errors;
};
uint32_t xhci_read(struct xhci_controller *c, uint32_t offset);
void xhci_write(struct xhci_controller *c, uint32_t offset, uint32_t value);
void xhci_write64(struct xhci_controller *c, uint32_t offset, uint64_t value);
uint64_t xhci_dma_page(struct xhci_controller *c);
void xhci_dma_release_tail(struct xhci_controller *c, unsigned int first);
void *xhci_dma_pointer(uint64_t physical);
bool xhci_wait(struct xhci_controller *c, uint32_t offset, uint32_t mask, uint32_t value, unsigned int ticks);
void xhci_doorbell(struct xhci_controller *c, unsigned int slot, unsigned int endpoint);
bool xhci_command(struct xhci_controller *c, uint64_t parameter, uint32_t control, unsigned int *slot);
bool xhci_request_wait(struct xhci_controller *c);
void xhci_ports(struct xhci_controller *c);
void xhci_report_event(struct xhci_controller *c, const struct xhci_trb *event);
bool xhci_irq_probe(struct xhci_controller *c);
bool xhci_irq_setup(struct xhci_controller *c, unsigned int index, irq_handler handler);
bool xhci_irq_enable(struct xhci_controller *c);
void xhci_irq_disable(struct xhci_controller *c);

void xhci_diagnostic_hex(const char *label, uint64_t value);
void xhci_diagnostic(const char *text);
#endif



