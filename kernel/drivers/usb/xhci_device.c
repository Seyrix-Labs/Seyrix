#include "xhci_internal.h"
#include <seyrix/sync.h>
#include <seyrix/keyboard.h>
#include <seyrix/time.h>
#include <seyrix/log.h>
static uint32_t *input_context(struct xhci_device *d, unsigned int index)
{
    return d->input+index*(d->controller->context_size/4);
}
static void clear_input(struct xhci_device *d)
{
    for (unsigned int i = 0; i < 4096/4; ++i) { d->input[i] = 0; }
}
static void endpoint_context(uint32_t *ep, unsigned int type, unsigned int packet,
                             unsigned int interval, uint64_t ring)
{
    ep[0] = interval << 16; ep[1] = (3u << 1) | (type << 3) | (packet << 16);
    ep[2] = (uint32_t)ring | 1; ep[3] = (uint32_t)(ring >> 32);
    ep[4] = type == 4 ? 8u : (8u | (packet << 16));
}
static bool control_transfer(struct xhci_device *d, uint8_t type, uint8_t request,
                             uint16_t value, uint16_t index, uint16_t length, size_t *actual)
{
    struct xhci_controller *c = d->controller;
    if (c->failed || length > USB_CONFIG_MAX) { return false; }
    uint64_t setup = (uint64_t)type | (uint64_t)request << 8 | (uint64_t)value << 16 |
        (uint64_t)index << 32 | (uint64_t)length << 48;
    bool in = (type & 128) != 0;
    irq_state flags = arch_irq_save();
    c->request = (struct xhci_request){.slot=d->slot,.endpoint=1};
    /* Keep a complete control TD within one segment. Padding No-op Transfer
     * TRBs avoids splitting Setup/Data/Status across the Link TRB. */
    unsigned int needed = length ? 3u : 2u;
    while (d->control.next < XHCI_TRBS-1 && d->control.next+needed > XHCI_TRBS-1) {
        (void)xhci_ring_push(&d->control,0,0,8u << 10);
    }
    uint32_t transfer = !length ? 0u : in ? 3u : 2u;
    c->request.setup = xhci_ring_push(&d->control,setup,8,(2u << 10) | (1u << 6) | (transfer << 16));
    if (length) {
        for (unsigned int i = 0; i < length; ++i) { d->buffer[i] = 0; }
        c->request.data = xhci_ring_push(&d->control,d->buffer_phys,length,
            (3u << 10) | (1u << 2) | (in ? 1u << 16 : 0));
    }
    c->request.expected = xhci_ring_push(&d->control,0,0,(4u << 10) | (1u << 5) |
        ((!length || !in) ? 1u << 16 : 0));
    xhci_doorbell(c,d->slot,1); arch_irq_restore(flags);
    if (!xhci_request_wait(c) || c->request.remaining > length) { return false; }
    if (actual) { *actual = length-c->request.remaining; }
    return true;
}
static bool descriptor(struct xhci_device *d, unsigned int type, uint16_t size, size_t *actual)
{
    return control_transfer(d,128,6,(uint16_t)(type << 8),0,size,actual);
}
static bool allocate_device(struct xhci_controller *c, struct xhci_device *d)
{
    d->input_phys = xhci_dma_page(c); d->output_phys = xhci_dma_page(c);
    d->buffer_phys = xhci_dma_page(c); d->report_phys = xhci_dma_page(c);
    uint64_t control = xhci_dma_page(c), interrupt = xhci_dma_page(c);
    if (!d->input_phys || !d->output_phys || !d->buffer_phys || !d->report_phys || !control || !interrupt) { return false; }
    d->input = xhci_dma_pointer(d->input_phys); d->output = xhci_dma_pointer(d->output_phys);
    d->buffer = xhci_dma_pointer(d->buffer_phys); d->report = xhci_dma_pointer(d->report_phys);
    xhci_ring_init(&d->control,xhci_dma_pointer(control),control);
    xhci_ring_init(&d->interrupt,xhci_dma_pointer(interrupt),interrupt); return true;
}
static void submit_report(struct xhci_device *d)
{
    /* Exactly one outstanding 8-byte report TD. Buffer owned by HC until its
     * matching Transfer Event; ISR copies/translates before submitting again. */
    d->report_trb = xhci_ring_push(&d->interrupt,d->report_phys,8,(1u << 10) | (1u << 5) | (1u << 2));
    xhci_doorbell(d->controller,d->slot,d->dci);
}
static bool enumerate_device(struct xhci_device *d)
{
    struct xhci_controller *c = d->controller;
    if (!allocate_device(c,d)) { return false; }
    if (!xhci_command(c,0,9u << 10,&d->slot) || !d->slot || d->slot > c->slots) { return false; }
    c->dcbaa[d->slot] = d->output_phys;
    d->input[1] = 3; /* Input Control: add Slot + EP0. */
    uint32_t *slot = input_context(d,1), *ep0 = input_context(d,2);
    slot[0] = (d->speed_id << 20) | (1u << 27); slot[1] = d->port << 16;
    unsigned int packet = d->speed == 3 ? 64u : 8u;
    endpoint_context(ep0,4,packet,0,d->control.physical);
    if (!xhci_command(c,d->input_phys,(11u << 10) | (d->slot << 24),0)) { return false; }
    xhci_diagnostic("USB PHASE: device addressed.\n");
    size_t actual;
    /* Read first eight bytes using the speed-specific default EP0 size, then
     * Evaluate Context for full-speed keyboards with larger EP0 packets. */
    if (!descriptor(d,1,8,&actual) || actual != 8 || d->buffer[0] != 18 || d->buffer[1] != 1) { return false; }
    unsigned int advertised = d->buffer[7];
    if ((d->speed == 2 && advertised != 8) || (d->speed == 3 && advertised != 64) ||
        (d->speed == 1 && advertised != 8 && advertised != 16 && advertised != 32 && advertised != 64)) { return false; }
    if (advertised != packet) {
        clear_input(d); d->input[1] = 2;
        uint32_t *old = d->output+c->context_size/4;
        ep0 = input_context(d,2);
        for (unsigned int i = 0; i < c->context_size/4; ++i) { ep0[i] = old[i]; }
        ep0[1] = (ep0[1] & 65535u) | (advertised << 16);
        if (!xhci_command(c,d->input_phys,(13u << 10) | (d->slot << 24),0)) { return false; }
    }
    uint16_t validated;
    if (!descriptor(d,1,18,&actual) || !usb_device_descriptor(d->buffer,actual,d->speed,&validated)) { return false; }
    log_hex("USB device class: ",d->buffer[4]);
    if (d->buffer[4] == 9) { xhci_diagnostic("USB: hub detected; downstream keyboard topology needs hardware evidence.\n"); return false; }
    xhci_diagnostic("USB PHASE: device descriptor validated.\n");
    if (!descriptor(d,2,9,&actual) || actual != 9 || d->buffer[0] != 9 || d->buffer[1] != 2) { return false; }
    unsigned int total = (unsigned int)d->buffer[2] | (unsigned int)d->buffer[3] << 8;
    if (total < 9 || total > USB_CONFIG_MAX) { return false; }
    if (!descriptor(d,2,(uint16_t)total,&actual) || actual != total ||
        !usb_keyboard_configuration(d->buffer,actual,&d->interface)) { xhci_diagnostic("USB: unsupported interface or malformed configuration.\n"); return false; }
    xhci_diagnostic("USB PHASE: HID keyboard interface found.\n");
    if ((d->speed == 2 && d->interface.packet > 8) || (d->speed == 1 && d->interface.packet > 64)) { return false; }
    if (!control_transfer(d,0,9,d->interface.configuration,0,0,0)) { return false; }
    xhci_diagnostic("USB PHASE: configuration selected.\n");
    if (!control_transfer(d,0x21,11,0,d->interface.interface,0,0)) { return false; }
    /* Boot protocol is mandatory. SET_IDLE(0) is requested to suppress idle
     * retransmission; a STALL is optional and does not invalidate Boot mode. */
    (void)control_transfer(d,0x21,10,0,d->interface.interface,0,0);
    if (c->failed) { return false; }
    d->dci = (d->interface.endpoint & 15)*2+1;
    unsigned int interval;
    if (d->speed == 3) {
        if (d->interface.interval > 16) { return false; }
        interval = d->interface.interval-1;
    } else {
        /* Round full/low-speed bInterval down to its power-of-two frame rate,
         * expressed as microframe exponent (xHCI 6.2.3.6). */
        interval = 3; unsigned int frames = d->interface.interval;
        while (frames > 1) { ++interval; frames >>= 1; }
    }
    clear_input(d); d->input[1] = 1u | (1u << d->dci);
    slot = input_context(d,1);
    for (unsigned int i = 0; i < c->context_size/4; ++i) { slot[i] = d->output[i]; }
    slot[0] = (slot[0] & ~(31u << 27)) | (d->dci << 27);
    endpoint_context(input_context(d,d->dci+1),7,d->interface.packet,interval,d->interrupt.physical);
    if (!xhci_command(c,d->input_phys,(12u << 10) | (d->slot << 24),0)) { return false; }
    xhci_diagnostic("USB PHASE: endpoint configured.\n");
    irq_state flags = arch_irq_save(); d->active = true; submit_report(d); arch_irq_restore(flags);
    xhci_diagnostic("USB PHASE: HID boot keyboard configured, interrupt IN armed.\n"); return true;
}
void xhci_ports(struct xhci_controller *c)
{
    bool powered = false;
    if (c->port_power_control) {
        for (unsigned int port = 1; port <= c->ports; ++port) {
            uint32_t offset = c->op+0x400+(port-1)*16, value = xhci_read(c,offset);
            if (!(value & 512)) {
                xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | 512); powered = true;
            }
        }
    }
    if (powered) {
        uint64_t deadline = kernel_ticks()+10;
        for (unsigned int i = 0; i < 100000000u && kernel_ticks() < deadline; ++i) { __asm__ volatile ("pause" : : : "memory"); }
    }
    for (unsigned int port = 1; port <= c->ports && !c->failed; ++port) {
        uint32_t offset = c->op+0x400+(port-1)*16, value = xhci_read(c,offset);
        if (!(value & 1)) { continue; }
        xhci_diagnostic("USB PHASE: connected root port.\n"); log_hex("USB root port: ",port);
        if (c->port_major[port] == 3) { xhci_diagnostic("USB: SuperSpeed device deferred; boot keyboards use USB2 ports.\n"); continue; }
        if (!(value & 512)) { xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | 512); }
        uint64_t settle = kernel_ticks()+10;
        for (unsigned int i = 0; i < 100000000u && kernel_ticks() < settle; ++i) { __asm__ volatile ("pause" : : : "memory"); }
        value = xhci_read(c,offset);
        xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | 16); /* PR */
        if (!xhci_wait(c,offset,16,0,100) || !xhci_wait(c,offset,3,3,100)) { xhci_diagnostic("USB: port reset/enable timeout.\n"); continue; }
        value = xhci_read(c,offset); unsigned int speed = (value >> 10) & 15;
        log_hex("USB port speed ID: ",speed);
        if (speed < 1 || speed > 3) { xhci_diagnostic("USB: unsupported root-port speed.\n"); continue; }
        if (c->device_count == XHCI_DEVICES) { xhci_diagnostic("USB: device pool full.\n"); break; }
        struct xhci_device *d = &c->devices[c->device_count++];
        d->controller = c; d->port = port; d->speed = speed; d->speed_id = speed;
        unsigned int first_page = c->page_count;
        if (!enumerate_device(d)) {
            xhci_diagnostic("USB: device rejected; shell continues.\n");
            bool disabled = !d->slot;
            if (d->slot && !c->failed) { disabled = xhci_command(c,0,(10u << 10) | (d->slot << 24),0); }
            if (disabled && !c->failed) {
                if (d->slot) { c->dcbaa[d->slot] = 0; }
                xhci_dma_release_tail(c,first_page);
            }
        }
    }
}
static void emit(char c, void *context)
{
    struct xhci_controller *controller = context;
    controller->first_input = true; keyboard_push(c);
}
void xhci_report_event(struct xhci_controller *c, const struct xhci_trb *e)
{
    unsigned int slot = e->control >> 24, endpoint = (e->control >> 16) & 31;
    for (unsigned int i = 0; i < c->device_count; ++i) {
        struct xhci_device *d = &c->devices[i];
        if (!d->active || d->slot != slot || d->dci != endpoint || (e->parameter & ~UINT64_C(15)) != d->report_trb) { continue; }
        unsigned int code = e->status >> 24, remaining = e->status & 0xffffff;
        if (code != 1 && code != 13) { ++c->errors; d->active = false; return; }
        if (!remaining && hid_keyboard_report(&d->keyboard,d->report,8,emit,c)) { if (!c->reports) { xhci_diagnostic("USB PHASE: first HID report.\n"); } ++c->reports; }
        else { ++c->errors; }
        submit_report(d); return;
    }
    ++c->unexpected;
}
