#ifndef SEYRIX_XHCI_INTERNAL_H
#define SEYRIX_XHCI_INTERNAL_H
#include <seyrix/xhci.h>
#include <seyrix/log.h>
#include <seyrix/irq.h>
#include <seyrix/usb.h>
#include <seyrix/usb_storage.h>
#include <seyrix/pci_mapping.h>
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
#include <seyrix/usb_preflight.h>
#endif
#define XHCI_DEVICES 8u
#define XHCI_DMA_PAGES 128u
struct xhci_controller;
enum xhci_dma_ownership { XHCI_DMA_CPU_OWNED, XHCI_DMA_DEVICE_OWNED, XHCI_DMA_QUARANTINED };
/* physical_address backs the HHDM pointer; device_address is controller-visible.
 * They currently match because the xHCI path has no verified IOMMU. */
struct xhci_dma_page {
    uint64_t physical_address;
    uint64_t device_address;
    enum xhci_dma_ownership ownership;
};
struct xhci_root_port {
    uint32_t capability;
    uint8_t major, minor, slot_type, speed_id;
    uint8_t speeds[16];
    bool connected, enabled, resetting, attempted;
    volatile bool changed;
};
struct xhci_device {
    struct xhci_controller *controller;
    unsigned int slot, port, speed, speed_id, dci;
    uint64_t input_device_address, output_device_address, buffer_device_address, report_device_address;
    uint32_t *input, *output;
    uint8_t *buffer, *report;
    struct xhci_ring control, interrupt;
    struct hid_keyboard keyboard;
    struct usb_keyboard_interface interface;
    struct usb_storage_interface storage_interface;
    struct usb_bot bot;
    struct block_device *block;
    struct xhci_ring bulk_out;
    bool storage, storage_retired;
    bool mouse, input_notified;
    uint64_t report_trb;
    uint16_t vid, pid;
#if defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) || defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) || defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
    uint16_t bcd_device;
    uint8_t serial_index;
    char usb_serial[64];
    size_t usb_serial_length, vpd80_length, vpd83_length;
    uint8_t vpd80[255], vpd83[255];
    uint8_t preflight_device_descriptor[18];
    uint8_t preflight_storage_configuration[USB_CONFIG_MAX];
    uint16_t preflight_storage_configuration_length;
    bool usb_serial_valid, preflight_inquiry_valid, preflight_discovery_complete;
#endif
    uint32_t report_length, report_completions, report_valid, report_invalid, report_arms;
    uint32_t report_code, report_remaining;
    unsigned int diagnostic_samples;
    uint8_t diagnostic_device_class, diagnostic_device_subclass, diagnostic_device_protocol;
    uint8_t diagnostic_interface_class, diagnostic_interface_subclass, diagnostic_interface_protocol;
    uint8_t diagnostic_interface_number, diagnostic_interface_alternate;
    bool diagnostic_device_descriptor_valid, diagnostic_interface_descriptor_valid;
    bool retirement_logged, rejection_logged, valid_logged, invalid_logged;
    uint32_t report_prefix;
    uint64_t report_last_ns, report_interval_min_ns, report_interval_max_ns;
    uint64_t report_intervals, report_service_max_ns;
    bool active;
    bool occupied, hub, quarantined, multi_tt, hub_pending, suppressed, report_pending, retiring;
    struct xhci_device *parent;
    unsigned int parent_port, depth, tt_slot, tt_port;
    uint32_t route;
    uint64_t dma_device_address[6];
    struct usb_hub_descriptor hub_descriptor;
    uint16_t hub_attempted;
};
struct xhci_request {
    uint64_t expected, data, setup;
    unsigned int slot, endpoint;
    volatile unsigned int code, result_slot, remaining;
    volatile bool done;
    bool stop_command;
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    uint8_t fault_point;
#endif
};
struct xhci_controller {
    struct pci_device pci;
    struct pci_bar bar;
    struct pci_mapping bar_mapping;
    volatile uint8_t *mmio;
    uint32_t op, runtime, doorbell, context_size;
    unsigned int ports, slots, irq, device_count, event_index;
    bool event_cycle, running, failed, stopping, quarantined, first_input, published, capabilities_valid, port_power_control;
    bool containment_interrupt_masked, containment_halt_requested, containment_halt_confirmed, containment_bus_master_disabled;
    bool irq_owned, message_irq, using_msix, first_transfer, poll_mode;
    struct pci_irq *pci_irq;
    uint64_t poll_events, isr_calls;
    uint64_t mapping_pages;
    struct xhci_dma_page pages[XHCI_DMA_PAGES]; unsigned int page_count;
    /* xHCI DMA is direct physical addressing here; no IOMMU is verified. */
    uint64_t dcbaa_device_address, event_device_address, erst_device_address;
    uint64_t *dcbaa;
    volatile struct xhci_trb *events;
    struct xhci_ring command;
    struct xhci_request request;
    struct xhci_device devices[XHCI_DEVICES];
    uint8_t port_major[256];
    struct xhci_root_port root_ports[256];
    bool servicing, topology_ready, dma64;
    bool storage_busy;
    uint64_t topology_owner;
    bool preflight_busy;
    uint64_t preflight_owner;
    uint64_t next_poll;
    uint64_t interrupts, reports, unexpected, errors;
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    bool fault_event_fired, fault_gate_fired, fault_completion_deferred;
    uint64_t fault_completion_release_tick;
    struct xhci_trb fault_completion_event;
#endif
};
uint32_t xhci_read(struct xhci_controller *c, uint32_t offset);
void xhci_write(struct xhci_controller *c, uint32_t offset, uint32_t value);
void xhci_write64(struct xhci_controller *c, uint32_t offset, uint64_t value);
uint64_t xhci_dma_page(struct xhci_controller *c);
/* Publish before programming any controller-visible address. Quiesce only
 * after a verified halt/reset and PCI bus-master disable. Quarantine is final. */
bool xhci_dma_publish_all(struct xhci_controller *c);
bool xhci_dma_quiesced(struct xhci_controller *c);
void xhci_dma_quarantine_all(struct xhci_controller *c);
void xhci_dma_release_tail(struct xhci_controller *c, unsigned int first);
void *xhci_dma_cpu_pointer(struct xhci_controller *c, uint64_t device_address);
bool xhci_wait(struct xhci_controller *c, uint32_t offset, uint32_t mask, uint32_t value, unsigned int ticks);
void xhci_doorbell(struct xhci_controller *c, unsigned int slot, unsigned int endpoint);
bool xhci_command(struct xhci_controller *c, uint64_t parameter, uint32_t control, unsigned int *slot);
bool xhci_request_wait(struct xhci_controller *c);
void xhci_delay(unsigned int ticks);
void xhci_input_disconnect(struct xhci_device *);
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
bool xhci_storage_experimental_controller(struct xhci_controller *);
bool xhci_storage_experimental_run(void);
#endif
#ifdef SEYRIX_USB_STORAGE_REBOOT_VERIFIER
bool xhci_storage_reboot_verify_controller(struct xhci_controller *,const void *,size_t);
#endif
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
bool xhci_storage_preflight_identity(struct xhci_device *,struct usb_preflight_identity *);
enum usb_preflight_result xhci_storage_preflight_test(struct xhci_device *,const struct usb_preflight_identity *);
#endif
void xhci_mouse_diagnostics(struct xhci_controller *);
void xhci_ports(struct xhci_controller *c);
void xhci_topology_service(struct xhci_controller *c);
void xhci_report_event(struct xhci_controller *c, const struct xhci_trb *event);
bool xhci_retire_event(struct xhci_controller *c, const struct xhci_trb *event);
bool xhci_irq_probe(struct xhci_controller *c);
bool xhci_irq_setup(struct xhci_controller *c, unsigned int index, irq_handler handler);
bool xhci_irq_enable(struct xhci_controller *c);
void xhci_irq_disable(struct xhci_controller *c);

void xhci_diagnostic_hex(const char *label, uint64_t value);
void xhci_diagnostic(const char *text);
void xhci_diagnostic_at_level(enum seyrix_log_level level, const char *text);
void xhci_diagnostic_hex_at_level(enum seyrix_log_level level, const char *label, uint64_t value);
#define xhci_error(text) xhci_diagnostic_at_level(SEYRIX_LOG_ERROR,(text))
#define xhci_warn(text) xhci_diagnostic_at_level(SEYRIX_LOG_WARN,(text))
#define xhci_debug(text) xhci_diagnostic_at_level(SEYRIX_LOG_DEBUG,(text))
#define xhci_trace(text) xhci_diagnostic_at_level(SEYRIX_LOG_TRACE,(text))
#define xhci_debug_hex(label,value) xhci_diagnostic_hex_at_level(SEYRIX_LOG_DEBUG,(label),(value))
#define xhci_trace_hex(label,value) xhci_diagnostic_hex_at_level(SEYRIX_LOG_TRACE,(label),(value))
#endif



