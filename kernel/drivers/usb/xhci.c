#include "xhci_internal.h"
#if SEYRIX_LOG_LEVEL >= SEYRIX_LOG_TRACE_VALUE
static uint32_t trace_event_count;
#endif
#include <seyrix/boot.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>
#include <seyrix/sync.h>
#include <seyrix/time.h>
#include <seyrix/irq.h>
#include <seyrix/log.h>
#include <seyrix/framebuffer.h>
#include <seyrix/keyboard.h>
#include <seyrix/panic.h>
#include <seyrix/scheduler.h>
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
#include <usb_storage_write_config.h>
#endif
#define CONTROLLERS 2u
#define MMIO_BASE UINT64_C(0xffffffffa8000000)
static struct xhci_controller controllers[CONTROLLERS];
static unsigned int controller_count;
static uint64_t topology_wake, topology_worker_id, topology_worker_pages;
void xhci_delay(unsigned int ticks)
{
    if (topology_worker_id && thread_current_id() == topology_worker_id) {
        irq_state flags = arch_irq_save(); topology_wake = kernel_ticks()+ticks;
        thread_block_locked(); arch_irq_restore(flags); return;
    }
    uint64_t deadline = kernel_ticks()+ticks;
    for (unsigned int i = 0; i < 10000000u && kernel_ticks() < deadline; ++i) { thread_yield(); }
}
static void topology_worker(void *argument)
{
    (void)argument;
    topology_worker_id = thread_current_id(); /* also valid if preempted before creator returns */
    unsigned int diagnostic_ticks=0;
    for (;;) {
        for (unsigned int i = 0; i < controller_count; ++i) {
            struct xhci_controller *c = &controllers[i];
            if (c->topology_ready && !c->failed) { xhci_topology_service(c); }
            if (diagnostic_ticks==20 && c->topology_ready) { xhci_mouse_diagnostics(c); }
        }
        diagnostic_ticks=diagnostic_ticks==20 ? 0 : diagnostic_ticks+1;
        xhci_delay(25); /* 250ms sleeping poll fallback; keyboard worker remains independent. */
    }
}
void usb_topology_start(void)
{
    bool ready = false;
    for (unsigned int i = 0; i < controller_count; ++i) { ready |= controllers[i].topology_ready; }
    if (!ready || topology_worker_id) { return; }
    uint64_t before = pmm_free_count();
    topology_worker_id = thread_create(topology_worker,0);
    if (!topology_worker_id) { kernel_panic("USB topology worker allocation"); }
    topology_worker_pages = before-pmm_free_count();
}
void usb_topology_tick(void)
{
    if (topology_worker_id && topology_wake && kernel_ticks() >= topology_wake) {
        topology_wake = 0; (void)thread_wake(topology_worker_id);
    }
}
static bool extended_capabilities(struct xhci_controller *c, uint32_t hcc);
void usb_input_notice(void)
{
    static bool reported;
    if (reported) { return; }
    for (unsigned int i = 0; i < controller_count; ++i) {
        if (controllers[i].first_input) {
            reported = true; xhci_diagnostic_hex("USB xHCI ISR count: ",controllers[i].isr_calls); xhci_diagnostic(!controllers[i].isr_calls && controllers[i].poll_events ?
                "USB DIAG: keyboard input received through polling and generic queue.\nUSB PHASE: key delivered to TTY.\n" :
                "USB PHASE: keyboard input received through IRQ and generic queue.\nUSB PHASE: key delivered to TTY.\n"); return;
        }
    }
}
void xhci_diagnostic_hex(const char *label, uint64_t value)
{
    xhci_diagnostic_hex_at_level(SEYRIX_LOG_INFO,label,value);
}
void xhci_diagnostic_hex_at_level(enum seyrix_log_level level, const char *label, uint64_t value)
{
    if (!log_level_enabled(level)) { return; }
    char text[] = "0x0000000000000000\n";
    const char *digits = "0123456789abcdef";
    for (unsigned int i = 0; i < 16; ++i) { text[17-i] = digits[value & 15]; value >>= 4; }
    xhci_diagnostic_at_level(level,label); xhci_diagnostic_at_level(level,text);
}
void xhci_diagnostic(const char *text)
{
    xhci_diagnostic_at_level(SEYRIX_LOG_INFO,text);
}
void xhci_diagnostic_at_level(enum seyrix_log_level level, const char *text)
{
    if (!log_level_enabled(level)) { return; }
    log_text(text);
    irq_state flags = arch_irq_save();
    while (*text) { framebuffer_console_put(*text++); }
    arch_irq_restore(flags);
}
uint32_t xhci_read(struct xhci_controller *c, uint32_t offset)
{
    uint32_t value = *(volatile uint32_t *)(c->mmio+offset);
#if SEYRIX_USB_FAULT == 2
    if (c->op && offset == c->op) { value |= 2; }
#elif SEYRIX_USB_FAULT == 3
    if (c->op && offset == c->op+4) { value |= 1u << 11; }
#endif
    return value;
}
void xhci_write(struct xhci_controller *c, uint32_t offset, uint32_t value)
{
    *(volatile uint32_t *)(c->mmio+offset) = value;
}
void xhci_write64(struct xhci_controller *c, uint32_t offset, uint64_t value)
{
    xhci_write(c,offset,(uint32_t)value); xhci_write(c,offset+4,(uint32_t)(value >> 32));
}
void *xhci_dma_cpu_pointer(struct xhci_controller *c, uint64_t device_address)
{
    for (unsigned int i = 0; i < c->page_count; ++i) {
        if (c->pages[i].device_address == device_address) {
            if (c->pages[i].ownership == XHCI_DMA_QUARANTINED) { return 0; }
            return (void *)(boot_info.hhdm+c->pages[i].physical_address);
        }
    }
    return 0;
}
uint64_t xhci_dma_page(struct xhci_controller *c)
{
    irq_state flags = arch_irq_save();
    if (c->page_count == XHCI_DMA_PAGES) { arch_irq_restore(flags); return 0; }
    uint64_t physical = pmm_alloc_pages_below(1, c->dma64 ? UINT64_MAX : UINT64_C(0x100000000));
    if (physical && pmm_pin_page(physical)) {
        uint8_t *p = (uint8_t *)(boot_info.hhdm+physical);
        for (unsigned int i = 0; i < 4096; ++i) { p[i] = 0; }
        /* This host controller has no verified translation domain. The
         * device-visible address is therefore the same physical address. */
        uint64_t device_address=physical;
        c->pages[c->page_count++]=(struct xhci_dma_page){
            .physical_address=physical,.device_address=device_address,
            .ownership=c->published ? XHCI_DMA_DEVICE_OWNED : XHCI_DMA_CPU_OWNED
        };
        arch_irq_restore(flags); return device_address;
    }
    if (physical && !pmm_free_page(physical)) { kernel_panic("USB DMA pin rollback"); }
    arch_irq_restore(flags); return 0;
}
bool xhci_dma_publish_all(struct xhci_controller *c)
{
    irq_state flags=arch_irq_save(); bool ok=true;
    for (unsigned int i=0;i<c->page_count;++i) {
        if (c->pages[i].ownership!=XHCI_DMA_CPU_OWNED) { ok=false; break; }
    }
    if (ok) { for (unsigned int i=0;i<c->page_count;++i) { c->pages[i].ownership=XHCI_DMA_DEVICE_OWNED; } }
    arch_irq_restore(flags); return ok;
}
bool xhci_dma_quiesced(struct xhci_controller *c)
{
    irq_state flags=arch_irq_save(); bool ok=true;
    for (unsigned int i=0;i<c->page_count;++i) {
        if (c->pages[i].ownership==XHCI_DMA_QUARANTINED) { ok=false; break; }
    }
    if (ok) { for (unsigned int i=0;i<c->page_count;++i) { c->pages[i].ownership=XHCI_DMA_CPU_OWNED; } }
    arch_irq_restore(flags); return ok;
}
void xhci_dma_quarantine_all(struct xhci_controller *c)
{
    irq_state flags=arch_irq_save();
    for (unsigned int i=0;i<c->page_count;++i) { c->pages[i].ownership=XHCI_DMA_QUARANTINED; }
    arch_irq_restore(flags);
}
void xhci_dma_release_tail(struct xhci_controller *c, unsigned int first)
{
    irq_state flags = arch_irq_save();
    while (c->page_count > first) {
        struct xhci_dma_page *page=&c->pages[--c->page_count];
        if (page->ownership!=XHCI_DMA_CPU_OWNED || !pmm_unpin_and_free_page(page->physical_address)) {
            kernel_panic("USB DMA ownership release");
        }
        *page=(struct xhci_dma_page){0};
    }
    arch_irq_restore(flags);
}
bool xhci_wait(struct xhci_controller *c, uint32_t offset, uint32_t mask, uint32_t value, unsigned int ticks)
{
    uint64_t deadline = kernel_ticks()+ticks;
    /* Iteration ceiling also bounds waits if IRQ0 or IF is accidentally lost. */
    for (unsigned int i = 0; i < 100000000u; ++i) {
        if ((xhci_read(c,offset) & mask) == value) { return true; }
        if (kernel_ticks() >= deadline) { break; }
        __asm__ volatile ("pause" : : : "memory");
    }
    return false;
}
void xhci_doorbell(struct xhci_controller *c, unsigned int slot, unsigned int endpoint)
{
    __asm__ volatile ("sfence" : : : "memory");
    xhci_write(c,c->doorbell+slot*4,endpoint);
}
static void xhci_mask_interrupter(struct xhci_controller *c)
{
    if (!c || !c->runtime) { return; }
    uint32_t iman=xhci_read(c,c->runtime+0x20);
    /* IMAN.IP is write-one-to-clear; IMAN.IE is a separate writable bit. */
    xhci_write(c,c->runtime+0x20,iman&1u);
}
static void xhci_mark_devices_quarantined(struct xhci_controller *c,bool disconnect_inputs)
{
    for (unsigned int i=0;i<XHCI_DEVICES;++i) {
        struct xhci_device *d=&c->devices[i];
        if (!d->occupied) { continue; }
        d->active=false; d->quarantined=true;
        if (d->storage) { d->bot.online=false; }
        if (disconnect_inputs) { xhci_input_disconnect(d); }
    }
}
static void xhci_timeout_quarantine(struct xhci_controller *c)
{
    c->failed=true; c->quarantined=true;
    xhci_dma_quarantine_all(c);
    xhci_mark_devices_quarantined(c,true);
    if (c->published && c->capabilities_valid) {
        xhci_mask_interrupter(c);
        uint32_t command=xhci_read(c,c->op);
        xhci_write(c,c->op,command&~(1u<<2)); /* USBCMD.INTE */
        bool pci_irq_masked=!c->pci_irq || pci_interrupt_disable(c->pci_irq);
        uint16_t pci_command_value=(uint16_t)pci_read(c->pci,4);
        pci_command(c->pci,(uint16_t)(pci_command_value|(1u<<10))); /* Disable legacy INTx. */
        bool intx_masked=(pci_read(c->pci,4)&(1u<<10))!=0;
        c->containment_interrupt_masked=!(xhci_read(c,c->runtime+0x20)&2u) &&
            !(xhci_read(c,c->op)&(1u<<2)) && pci_irq_masked && intx_masked;
        command=xhci_read(c,c->op);
        xhci_write(c,c->op,command&~1u); /* Ask the controller to halt. */
        c->containment_halt_requested=true;
        c->containment_halt_confirmed=xhci_wait(c,c->op+4,1u,1u,100);
    }
    uint16_t pci_command_value=(uint16_t)pci_read(c->pci,4);
    pci_command(c->pci,(uint16_t)(pci_command_value&~4u)); /* PCI Command.BusMaster */
    c->containment_bus_master_disabled=(pci_read(c->pci,4)&4u)==0;
    if (!c->containment_bus_master_disabled) { xhci_dma_quarantine_all(c); }
    log_text("USB_XHCI_QUARANTINE_RESULT {\"interrupts_masked\":");
    log_text(c->containment_interrupt_masked ? "true" : "false");
    log_text(",\"halt_requested\":"); log_text(c->containment_halt_requested ? "true" : "false");
    log_text(",\"halt_confirmed\":"); log_text(c->containment_halt_confirmed ? "true" : "false");
    log_text(",\"pci_bus_master_disabled\":"); log_text(c->containment_bus_master_disabled ? "true" : "false");
    log_text(",\"dma_resources_retained\":true,\"controller_submissions_blocked\":true,\"device_slots_invalidated\":true}\n");
    log_hex("USB_XHCI_DMA_PAGES_RETAINED: ",c->page_count);
}
static void request_event(struct xhci_controller *c, const struct xhci_trb *e)
{
    struct xhci_request *r = &c->request;
    unsigned int type = (e->control >> 10) & 63, code = e->status >> 24;
#if SEYRIX_USB_FAULT == 6
    if (type == 33) { return; }
#endif
    if (!r->expected || r->done || (r->endpoint ? type != 32 : type != 33)) { ++c->unexpected; return; }
    if (type == 33 && r->slot && (e->control >> 24) != r->slot) { ++c->unexpected; return; }
    if (type == 32 && ((e->control >> 24) != r->slot || ((e->control >> 16) & 31) != r->endpoint)) { ++c->unexpected; return; }
    uint64_t pointer = e->parameter & ~UINT64_C(15);
    if (pointer == r->data && type == 32 && code == 13) { r->remaining = e->status & 0xffffff; return; }
    if (pointer != r->expected && !(type == 32 && code != 1 && code != 13 &&
        (pointer == r->data || pointer == r->setup))) { ++c->unexpected; return; }
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    if (!c->fault_event_fired && type==32 && code==1 && r->endpoint &&
        r->fault_point==USBW_FAULT_POINT &&
        (USBW_FAULT_TYPE==USB_STORAGE_FAULT_LOSE_XHCI_WRITE_DATA_COMPLETION ||
         USBW_FAULT_TYPE==USB_STORAGE_FAULT_DELAY_XHCI_WRITE_DATA_COMPLETION ||
         USBW_FAULT_TYPE==USB_STORAGE_FAULT_LOSE_XHCI_FLUSH_CSW_COMPLETION)) {
        c->fault_event_fired=true;
        log_text("USB_XHCI_FAULT_FIRED {\"fault_id\":\""); log_text(USBW_FAULT_ID);
        log_text("\",\"point\":\""); log_text(usb_storage_experiment_fault_point_name((enum usb_storage_experiment_fault_point)r->fault_point));
        log_text("\",\"event_code\":1,\"controller_transfer_completed\":true,\"completion_delivered_to_request\":false}\n");
        if (USBW_FAULT_TYPE==USB_STORAGE_FAULT_DELAY_XHCI_WRITE_DATA_COMPLETION) {
            c->fault_completion_event=*e;
            c->fault_completion_release_tick=kernel_ticks()+USBW_FAULT_DELAY_TICKS;
            c->fault_completion_deferred=true;
        }
        return;
    }
#endif
    r->code = code; r->result_slot = e->control >> 24;
    if (type == 32 && pointer == r->expected && (r->endpoint!=1 || code != 1)) { r->remaining = e->status & 0xffffff; }
    __asm__ volatile ("" : : : "memory"); r->done = true;
}
void xhci_event_self_test(void)
{
#if SEYRIX_USB_FAULT != 6
    static struct xhci_controller fixture;
    fixture.request = (struct xhci_request){.expected=4096}; fixture.unexpected = 0;
    struct xhci_trb event = {8192,1u << 24,(33u << 10) | (1u << 24)};
    request_event(&fixture,&event);
    if (fixture.request.done || fixture.unexpected != 1) { kernel_panic("xHCI unexpected pointer"); }
    event.parameter = 4096; event.control = 63u << 10;
    request_event(&fixture,&event);
    if (fixture.request.done || fixture.unexpected != 2) { kernel_panic("xHCI unexpected event type"); }
    event.control = (33u << 10) | (1u << 24); event.status = 5u << 24;
    request_event(&fixture,&event);
    if (!fixture.request.done || fixture.request.code != 5) { kernel_panic("xHCI command error matching"); }
    event.status = 1u << 24; request_event(&fixture,&event);
    if (fixture.request.code != 5 || fixture.unexpected != 3) { kernel_panic("xHCI stale completion"); }
    fixture.request = (struct xhci_request){.expected=4096,.data=8192,.setup=12288,.slot=1,.endpoint=1};
    event = (struct xhci_trb){8192,1u << 24,(32u << 10) | (1u << 16) | (1u << 24)};
    request_event(&fixture,&event);
    if (fixture.request.done) { kernel_panic("xHCI premature data success"); }
    event.status = (13u << 24) | 7; request_event(&fixture,&event);
    if (fixture.request.done || fixture.request.remaining != 7) { kernel_panic("xHCI control short packet"); }
    event.parameter = 4096; event.status = 1u << 24; request_event(&fixture,&event);
    if (!fixture.request.done || fixture.request.code != 1 || fixture.request.remaining != 7) { kernel_panic("xHCI status completion"); }
    fixture.request.done = false; event.parameter = 12288; event.status = 6u << 24;
    request_event(&fixture,&event);
    if (!fixture.request.done || fixture.request.code != 6) { kernel_panic("xHCI Setup-stage error"); }
    static uint32_t capability_memory[64];
    fixture.mmio = (volatile uint8_t *)capability_memory; fixture.bar.size = sizeof(capability_memory); fixture.ports = 8;
    capability_memory[16] = 2u | (8u << 8) | (3u << 24);
    capability_memory[17] = UINT32_C(0x20425355); capability_memory[18] = 1u | (4u << 8) | (2u << 28);
    capability_memory[20] = (5u << 16) | (3u << 4) | 4u;
    capability_memory[21] = (10u << 16) | (3u << 4) | 5u; /* Gen2, not used by USB2 enumeration. */
    capability_memory[24] = 2u | (2u << 24);
    capability_memory[25] = UINT32_C(0x20425355); capability_memory[26] = 5u | (4u << 8) | (3u << 28);
    capability_memory[28] = (12u << 16) | (2u << 4) | 1u;
    capability_memory[29] = (1500u << 16) | (1u << 4) | 2u;
    capability_memory[30] = (480u << 16) | (2u << 4) | 3u;
    if (!extended_capabilities(&fixture,16u << 16) || fixture.port_major[1] != 3 || fixture.port_major[5] != 2) { kernel_panic("xHCI USB3 Gen2/USB2 companion capabilities"); }
    capability_memory[26] = 4u | (4u << 8) | (3u << 28);
    if (extended_capabilities(&fixture,16u << 16)) { kernel_panic("xHCI overlapping protocol port ranges"); }
    capability_memory[26] = 7u | (4u << 8) | (3u << 28);
    if (extended_capabilities(&fixture,16u << 16)) { kernel_panic("xHCI out-of-range protocol ports"); }
    fixture.bar.size = 128;
    capability_memory[26] = 5u | (4u << 8) | (15u << 28);
    if (extended_capabilities(&fixture,16u << 16)) { kernel_panic("xHCI truncated PSI table"); }
    fixture.bar.size = sizeof(capability_memory);
    capability_memory[26] = 5u | (4u << 8) | (3u << 28);
    capability_memory[28] = (12u << 16) | (2u << 4) | 7u;
    if (!extended_capabilities(&fixture,16u << 16) || fixture.root_ports[5].speeds[7] != 1) { kernel_panic("xHCI nonstandard PSIV mapping"); }
    capability_memory[28] = (12u << 16) | (2u << 4) | 1u;
    log_text("PASS: Phase6B4 protocol overlap/range/PSI bounds and arbitrary USB2 speed IDs.\n");
    capability_memory[28] = (13u << 16) | (2u << 4) | 1u;
    if (extended_capabilities(&fixture,16u << 16)) { kernel_panic("xHCI unsupported USB2 PSI rate"); }
    capability_memory[28] = (12u << 16) | (2u << 4) | 1u;
    capability_memory[16] = 2u | (1u << 8) | (3u << 24);
    if (extended_capabilities(&fixture,16u << 16)) { kernel_panic("xHCI overlapping extended capabilities"); }
    capability_memory[16] = 2u | (8u << 8) | (3u << 24);
    capability_memory[18] = 1u | (2u << 8) | (2u << 28);
    capability_memory[24] = 2u | (8u << 8) | (2u << 24);
    capability_memory[26] = 5u | (2u << 8) | (3u << 28);
    capability_memory[32] = 2u | (16u << 8) | (2u << 24);
    capability_memory[33] = UINT32_C(0x20425355); capability_memory[34] = 7u | (2u << 8);
    capability_memory[35] = 3u; /* independent protocol slot type */
    capability_memory[48] = 255u; fixture.bar.size = 196;
    if (!extended_capabilities(&fixture,16u << 16) || fixture.root_ports[3].capability ||
        fixture.root_ports[5].capability != 96 || fixture.root_ports[7].capability != 128 ||
        fixture.root_ports[7].slot_type != 3 || fixture.root_ports[7].speeds[1] != 1) {
        kernel_panic("xHCI multiple noncontiguous protocol owners/unknown final header");
    }
    log_text("PASS: Phase6B4 multiple USB2 protocol records, noncontiguous ranges and unknown capability bounds.\n");
    log_text("PASS: Phase6A Gen2 capability coexistence, USB2 speed validation and capability bounds.\n");
    log_text("PASS: Phase6A command error matching, unexpected event and stale completion rejection.\n");
#endif
}
static void drain_events(struct xhci_controller *c, bool polling)
{

    uint32_t status = xhci_read(c,c->op+4);
    if (status & ((1u << 2) | (1u << 12))) {
        ++c->errors;
        xhci_timeout_quarantine(c);
        return;
    }
    if (!polling && !(status & (1u << 3))) { return; }
    if (!polling) {
        if (!c->interrupts) { xhci_debug("USB PHASE: first xHCI interrupt.\n"); }
        ++c->interrupts;
    }
    for (unsigned int count = 0; count < 64; ++count) {
        volatile struct xhci_trb *source = &c->events[c->event_index];
        uint32_t control = source->control;
        if ((control & 1) != (c->event_cycle ? 1u : 0u)) { break; }
        __asm__ volatile ("lfence" : : : "memory");
        struct xhci_trb e = {source->parameter,source->status,control};
        if (polling) { ++c->poll_events; }
        unsigned int type = (control >> 10) & 63;
#if SEYRIX_LOG_LEVEL >= SEYRIX_LOG_TRACE_VALUE
        if(trace_event_count<32u) {
            log_trace_hex("USB TRACE: xHCI event type: ",type);
            ++trace_event_count;
        }
#endif
        if (type == 32 && !c->first_transfer) {
            c->first_transfer = true; xhci_debug("USB PHASE: first transfer event.\n");
        }
        if (type == 33) { request_event(c,&e); }
        else if (type == 32) {
            if (xhci_retire_event(c,&e)) { /* Stopped ring ownership reclaimed; no producer. */ }
            else if (((control >> 16) & 31) == 1 || (c->request.endpoint &&
                c->request.slot == (control >> 24) && c->request.endpoint == ((control >> 16) & 31))) { request_event(c,&e); }
            else { xhci_report_event(c,&e); }
        } else if (type == 34) {
            unsigned int port = (unsigned int)(e.parameter >> 24) & 255;
            if (port && port <= c->ports) {
                uint32_t offset = c->op+0x400+(port-1)*16;
                uint32_t value = xhci_read(c,offset);
                if (value & (1u << 17)) {
                    c->root_ports[port].changed = true;
                    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
                        if (c->devices[i].occupied && c->devices[i].port == port) { c->devices[i].active = false; }
                    }
                }
                /* Preserve only RW power/wake fields; acknowledge change bits.
                 * Never echo PED (RW1C), PR or PLS/LWS into PORTSC. */
                xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | (value & UINT32_C(0x00fe0000)));
            }
        } else { ++c->unexpected; }
        if (++c->event_index == XHCI_TRBS) { c->event_index = 0; c->event_cycle = !c->event_cycle; }
    }
    xhci_write(c,c->op+4,1u << 3); /* EINT W1C. */
    xhci_write(c,c->runtime+0x20,c->poll_mode ? 1u : 3u); /* IP W1C. */
    xhci_write64(c,c->runtime+0x38,c->event_device_address+c->event_index*16u+8u); /* ERDP + EHB W1C. */
}
static void interrupt(void *context)
{
    struct xhci_controller *c = context;
    ++c->isr_calls; drain_events(c,false);
}
static void diagnostic_poll(struct xhci_controller *c)
{
#if SEYRIX_USB_POLL
    if (!c->poll_mode) { return; }
    irq_state flags = arch_irq_save(); drain_events(c,true); arch_irq_restore(flags);
#else
    (void)c;
#endif
}
bool xhci_request_wait(struct xhci_controller *c)
{
    uint64_t deadline = kernel_ticks()+200;
    for (unsigned int i = 0; i < 100000000u && !c->request.done && !c->failed; ++i) {
        diagnostic_poll(c);
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
        if (c->fault_completion_deferred && kernel_ticks()>=c->fault_completion_release_tick) {
            struct xhci_trb deferred=c->fault_completion_event;
            c->fault_completion_deferred=false;
            request_event(c,&deferred);
        }
#endif
        if (kernel_ticks() >= deadline) { break; }
        __asm__ volatile ("pause" : : : "memory");
    }
    bool ok = c->request.done && (c->request.code == 1 || (c->request.endpoint && c->request.code == 13)) && !c->failed;
    /* Stop may race an asynchronous endpoint halt. The retirement caller
     * verifies final endpoint state before deciding whether ownership is safe. */
    bool stop_race = c->request.stop_command && c->request.done && c->request.code == 19 && !c->failed;
    if (!ok && !stop_race) {
        xhci_warn("USB: command/transfer failed or timed out.\n");
        log_warn_hex("USB completion code: ",c->request.code);
        ++c->errors;
        /* Timed-out ring cannot be reused: late completion must never satisfy
         * another request at the same address after wrap. Quarantine controller. */
        if (!c->request.done) {
            xhci_timeout_quarantine(c);
        }
    }
    /* Keep the timed-out request's TRB and DMA addresses as evidence while
     * quarantined pages remain resident. A future completion must not be
     * mistaken for a new submission using the same ring address. */
    if (!c->quarantined) { c->request.expected = 0; c->request.data = 0; c->request.setup = 0; }
    return ok;
}
bool xhci_command(struct xhci_controller *c, uint64_t parameter, uint32_t control, unsigned int *slot)
{
    if (c->failed || c->stopping) { return false; }
#if SEYRIX_USB_FAULT == 5
    if (((control >> 10) & 63) == 9) { control = 11u << 10; }
#endif
    irq_state flags = arch_irq_save();
    c->request = (struct xhci_request){.slot=control >> 24,.stop_command=((control >> 10) & 63u) == 15};
    c->request.expected = xhci_ring_push(&c->command,parameter,0,control);
    xhci_doorbell(c,0,0); arch_irq_restore(flags);
    bool ok = xhci_request_wait(c);
    if (slot) { *slot = c->request.result_slot; }
    return ok;
}
static bool extended_capabilities(struct xhci_controller *c, uint32_t hcc)
{
    for (unsigned int i = 0; i < 256; ++i) {
        c->root_ports[i] = (struct xhci_root_port){0}; c->port_major[i] = 0;
    }
    uint32_t at = (hcc >> 16)*4;
    for (unsigned int entries = 0; at && entries < 256; ++entries) {
        if (c->bar.size < 4 || at > c->bar.size-4 || (at & 3)) { return false; }
        uint32_t header = xhci_read(c,at); unsigned int id = header & 255;
        uint32_t next = ((header >> 8) & 255)*4;
        if ((id == 1 && c->bar.size-at < 8) || (id == 2 && c->bar.size-at < 16)) { return false; }
        unsigned int minimum = id == 1 ? 8u : id == 2 ? 16u+4u*(xhci_read(c,at+8) >> 28) : 4u;
        if (minimum > c->bar.size-at || (next && next < minimum)) { return false; }
        if (id == 1) {
            xhci_write(c,at,header | (1u << 24));
            if (!xhci_wait(c,at,1u << 16,0,200)) { xhci_error("USB: firmware ownership timeout.\n"); return false; }
            /* USBLEGCTLSTS: disable SMI enables, clear defined SMI status. */
            xhci_write(c,at+4,UINT32_C(0xe0000000));
        } else if (id == 2) {
            uint32_t ports = xhci_read(c,at+8), major = header >> 24;
            unsigned int first = ports & 255, count = (ports >> 8) & 255, psi = ports >> 28, minor = (header >> 16) & 255u;
            if (xhci_read(c,at+4) != UINT32_C(0x20425355) || !first || !count || first+count-1 > c->ports ||
                (major != 2 && major != 3) || (minor & 15u) > 9u || (minor >> 4) > 9u || at+16u+psi*4u > c->bar.size) { return false; }
            uint8_t speeds[16] = {0};
            if (!psi) {
                if (major == 2) { speeds[1] = 1; speeds[2] = 2; speeds[3] = 3; }
                else { speeds[4] = 4; }
            }
            for (unsigned int i = 0; i < psi; ++i) {
                uint32_t p = xhci_read(c,at+16+4*i); unsigned int speed = p & 15;
                /* USB3 Gen2/Gen2x2 speed entries do not constrain a USB2
                 * companion keyboard. Validate their bounds, but do not
                 * enumerate those ports or interpret their speed identities. */
                if (!speed || !((p >> 16) & 65535u) || ((p >> 6) & 3) == 3) { return false; }
                uint64_t rate = p >> 16; unsigned int exponent = (p >> 4) & 3;
                for (unsigned int j = 0; j < exponent; ++j) { rate *= 1000; }
                unsigned int kind = rate == 1500000 ? 2u : rate == 12000000 ? 1u : rate == 480000000 ? 3u :
                    rate >= UINT64_C(5000000000) ? 4u : 0u;
                if (major == 2 && (!kind || kind == 4 || ((p >> 6) & 3) || speeds[speed])) { return false; }
                if (major == 3 && kind != 4) { return false; }
                speeds[speed] = (uint8_t)kind;
            }
            for (unsigned int i = first; i < first+count; ++i) {
                if (c->root_ports[i].capability) { return false; }
                struct xhci_root_port *port = &c->root_ports[i];
                port->capability = at; port->major = (uint8_t)major; port->minor = (uint8_t)(header >> 16);
                port->slot_type = (uint8_t)(xhci_read(c,at+12) & 31u);
                for (unsigned int j = 0; j < 16; ++j) { port->speeds[j] = speeds[j]; }
                c->port_major[i] = (uint8_t)major;
            }
            log_debug_hex("USB protocol major: ",major); log_debug_hex("USB protocol first port: ",first); log_debug_hex("USB protocol port count: ",count);
        }
        if (!next) { return true; }
        if (at > UINT32_MAX-next) { return false; } at += next;
    }
    return !at;
}
static bool map_mmio(struct xhci_controller *c, unsigned int index)
{
#if SEYRIX_USB_FAULT == 1
    (void)c; (void)index; return false;
#else
    if (!pci_probe_mmio_bar_size(c->pci,0,&c->bar) || c->bar.size < 4096 || c->bar.size > UINT64_C(0x100000) || (c->bar.base & 4095)) { return false; }
    bool ok=pci_map_bar(c->pci,0,&c->bar,0,c->bar.size,MMIO_BASE+index*UINT64_C(0x200000),&c->bar_mapping);
    c->mmio=c->bar_mapping.pointer;
    c->mapping_pages=c->bar_mapping.table_frames;
    return ok;
#endif
}
static bool initialize(struct xhci_controller *c, unsigned int index)
{
    c->poll_mode = SEYRIX_USB_POLL != 0;
    if (!map_mmio(c,index)) { xhci_error("USB: malformed/unsupported MMIO BAR or mapping.\n"); return false; }
    uint16_t pci_cmd = (uint16_t)pci_read(c->pci,4);
    pci_command(c->pci,(uint16_t)((pci_cmd | 2u) & ~4u));
    xhci_diagnostic("USB PHASE: xHCI MMIO mapped.\n");
    uint32_t cap = xhci_read(c,0), hcs = xhci_read(c,4), hcc = xhci_read(c,16);
    c->op = cap & 255; c->slots = hcs & 255; c->ports = hcs >> 24;
    c->context_size = (hcc & 4) ? 64 : 32;
    c->dma64 = (hcc & 1) != 0;
    c->port_power_control = (hcc & 8) != 0;
    log_debug_hex("USB xHCI version: ",cap >> 16); log_debug_hex("USB xHCI MaxSlots: ",c->slots);
    log_debug_hex("USB xHCI MaxPorts: ",c->ports); log_debug_hex("USB xHCI MaxInterrupters: ",(hcs >> 8) & 0x7ff);
    log_debug_hex("USB xHCI context bytes: ",c->context_size);
    log_debug_hex("USB xHCI HCSPARAMS2: ",xhci_read(c,8)); log_debug_hex("USB xHCI HCSPARAMS3: ",xhci_read(c,12));
    log_debug_hex("USB xHCI HCCPARAMS1: ",hcc); log_debug_hex("USB xHCI HCCPARAMS2: ",xhci_read(c,28));
    c->doorbell = xhci_read(c,20) & ~3u; c->runtime = xhci_read(c,24) & ~31u;
    unsigned int version = cap >> 16;
#if SEYRIX_USB_FAULT == 4
    version = 0;
#endif
    if (c->op < 32 || (c->op & 3) || version < 0x100 || version > 0x120 || !c->slots || !c->ports ||
        (uint64_t)c->op+0x400u+c->ports*16u > c->bar.size ||
        c->runtime < c->op+0x400u+c->ports*16u || (uint64_t)c->runtime+0x40u > c->bar.size ||
        c->doorbell < c->op+0x400u+c->ports*16u || (uint64_t)c->doorbell+(c->slots+1u)*4u > c->bar.size ||
        (c->doorbell < c->runtime+0x40u && c->runtime < (uint64_t)c->doorbell+(c->slots+1u)*4u) ||
        !((hcs >> 8) & 0x7ff) || !extended_capabilities(c,hcc)) {
        xhci_error("USB: unsupported capabilities/firmware handoff.\n"); return false;
    }
    c->capabilities_valid = true;
    if (!xhci_wait(c,c->op+4,1u << 11,0,200)) { xhci_error("USB: controller-not-ready timeout before reset.\n"); return false; }
    xhci_write(c,c->op,xhci_read(c,c->op) & ~5u);
    if (!xhci_wait(c,c->op+4,1,1,100)) { xhci_error("USB: halt timeout.\n"); return false; }
    xhci_write(c,c->op,2);
    if (!xhci_wait(c,c->op,2,0,200)) { xhci_error("USB: controller reset timeout.\n"); return false; }
    if (!xhci_wait(c,c->op+4,1u << 11,0,200)) { xhci_error("USB: controller-not-ready timeout after reset.\n"); return false; }
    xhci_diagnostic("USB PHASE: reset complete, controller ready.\n");
    if (!(xhci_read(c,c->op+8) & 1)) { xhci_error("USB: 4KiB controller page size unsupported.\n"); return false; }
    c->dcbaa_device_address = xhci_dma_page(c); uint64_t command_device_address = xhci_dma_page(c);
    c->event_device_address = xhci_dma_page(c); c->erst_device_address = xhci_dma_page(c);
    if (!c->dcbaa_device_address || !command_device_address || !c->event_device_address || !c->erst_device_address) { return false; }
    c->dcbaa = xhci_dma_cpu_pointer(c, c->dcbaa_device_address); c->events = xhci_dma_cpu_pointer(c, c->event_device_address);
    if (!c->dcbaa || !c->events) { return false; }
    void *command_memory=xhci_dma_cpu_pointer(c, command_device_address); if (!command_memory) { return false; }
    xhci_ring_init(&c->command,command_memory,command_device_address);
    c->event_cycle = true;
    uint32_t hcs2 = xhci_read(c,8);
    unsigned int scratch = ((hcs2 >> 27) & 31) | ((hcs2 >> 16) & 0x3e0);
    if (scratch > 64) { xhci_error("USB: scratchpad pool limit exceeded.\n"); return false; }
    if (scratch) {
        uint64_t array_device_address = xhci_dma_page(c); if (!array_device_address) { return false; }
        uint64_t *pointers = xhci_dma_cpu_pointer(c, array_device_address); if (!pointers) { return false; } c->dcbaa[0] = array_device_address;
        for (unsigned int i = 0; i < scratch; ++i) { pointers[i] = xhci_dma_page(c); if (!pointers[i]) { return false; } }
    }
    uint32_t *erst = xhci_dma_cpu_pointer(c, c->erst_device_address);
    if (!erst) { return false; }
    erst[0] = (uint32_t)c->event_device_address; erst[1] = (uint32_t)(c->event_device_address >> 32); erst[2] = XHCI_TRBS;
    if (!xhci_irq_setup(c,index,interrupt)) { return false; }
    if (!xhci_dma_publish_all(c)) { return false; }
    /* ERSTBA publication may itself trigger a DMA read while HC is halted.
     * All referenced pages are initialized before bus mastering is enabled. */
    __asm__ volatile ("sfence" : : : "memory");
    pci_command(c->pci,(uint16_t)((pci_read(c->pci,4) | 6u | (c->message_irq ? 1u << 10 : 0)) & ~(c->message_irq ? 0u : 1u << 10)));
    c->published = true;
    xhci_write64(c,c->op+0x18,command_device_address | 1);
    xhci_write64(c,c->op+0x30,c->dcbaa_device_address);
    xhci_write(c,c->op+0x38,c->slots);
    xhci_write(c,c->runtime+0x28,1);
    xhci_write64(c,c->runtime+0x30,c->erst_device_address);
    xhci_write64(c,c->runtime+0x38,c->event_device_address);
    xhci_write(c,c->runtime+0x24,4000); /* 1ms moderation. */
    xhci_write(c,c->op+4,0x1c);
    xhci_write(c,c->runtime+0x20,c->poll_mode ? 1u : 3u);
    xhci_diagnostic("USB PHASE: DMA rings and contexts installed.\n");
    if (!xhci_irq_enable(c)) { return false; }
    xhci_write(c,c->op,5);
    if (!xhci_wait(c,c->op+4,1,0,100)) { xhci_error("USB: run timeout.\n"); return false; }
    c->running = true;
    xhci_diagnostic(c->poll_mode ? "USB PHASE: controller running, diagnostic polling enabled.\n" :
        c->message_irq ? "USB PHASE: controller running, message interrupts enabled.\n" : "USB PHASE: controller running, INTx enabled.\n");
    log_debug_hex("USB interrupt dispatch ID: ",c->irq);
#if SEYRIX_USB_POLL
    xhci_debug("USB DIAG: bounded polling, controller interrupt enable suppressed.\n");
#endif
#if SEYRIX_PCI_IRQ_DELIVERY && !SEYRIX_USB_POLL && SEYRIX_USB_FAULT == 0
    /* Test-only existing command-ring exercise: force hardware delivery even
     * on the second controller with no attached USB device. No new protocol. */
    uint64_t before_irq=c->isr_calls;
    if (!xhci_command(c,0,23u<<10,0) || c->isr_calls<=before_irq) { return false; }
    log_text("PASS: PCI IRQ hardware command completion.\n");
#endif
    xhci_ports(c);
    c->topology_ready = !c->failed;
#if SEYRIX_USB_POLL
    uint64_t deadline = kernel_ticks()+500;
    for (unsigned int i = 0; i < 100000000u && !c->failed && kernel_ticks() < deadline; ++i) {
        diagnostic_poll(c); __asm__ volatile("pause" : : : "memory");
    }
    xhci_debug("USB DIAG: polling window ended; restoring interrupt delivery.\n");
    c->poll_mode = false; xhci_write(c,c->runtime+0x20,2); /* Enable IE without clearing a newly pending IP. */
#endif
    xhci_debug_hex("USB xHCI ISR calls after enumeration: ",c->isr_calls);
    xhci_debug_hex("USB polled events after enumeration: ",c->poll_events);
    return !c->failed;
}
bool xhci_init(struct pci_device pci)
{
    if (controller_count == CONTROLLERS) { xhci_warn("USB: controller pool full.\n"); return false; }
    unsigned int index = controller_count++; struct xhci_controller *c = &controllers[index]; c->pci = pci;
    bool ok = xhci_irq_probe(c) && initialize(c,index);
    if (!ok) {
        /* Quarantine: disable DMA before releasing any resource. Conservatively
         * retain frames/mapping if a controller might still have fetched them.
         * Fixed lifetime, no retry allocator and no free while HC references. */
        xhci_irq_disable(c);
        bool quiesced = !c->published;
        if (c->published && c->capabilities_valid) {
            xhci_mask_interrupter(c);
            xhci_write(c,c->op,xhci_read(c,c->op) & ~5u);
            if (xhci_wait(c,c->op+4,1,1,100)) {
                xhci_write(c,c->op,2);
                quiesced = xhci_wait(c,c->op,2,0,200) && xhci_wait(c,c->op+4,1u << 11,0,200);
            }
        }
        pci_command(pci,(uint16_t)(pci_read(pci,4) & ~4u));
        c->containment_bus_master_disabled=(pci_read(pci,4)&4u)==0;
        if (!c->containment_bus_master_disabled) { quiesced=false; }
        if (quiesced && !xhci_dma_quiesced(c)) { quiesced=false; }
        if (!quiesced && c->page_count) { c->quarantined=true; xhci_dma_quarantine_all(c); }
        if (quiesced && !c->quarantined) { xhci_dma_release_tail(c,0); }
        if (c->pci_irq && pci_release_interrupt(c->pci_irq)) { c->pci_irq=0; c->irq_owned=false; }
        if (quiesced && !c->pci_irq && c->bar_mapping.active) {
            if (pci_unmap_bar(&c->bar_mapping)) { c->mmio=0; c->poll_mode=false; c->running=false; }
        }
        c->failed = true;
        xhci_error("USB: initialization failed; DMA quarantined, shell continues.\n");
    }
    log_debug_hex("USB resident DMA pages: ",c->page_count);
    log_debug_hex("USB resident MMIO page-table pages: ",c->mapping_pages);
    return ok;
}
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
#if defined(SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID) && \
    (!defined(SEYRIX_USB_PREFLIGHT_EXPECTED_USB_VID) || !defined(SEYRIX_USB_PREFLIGHT_EXPECTED_USB_PID) || \
     !defined(SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_VENDOR) || !defined(SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_PRODUCT) || \
     !defined(SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_REVISION))
#error "A VPD83 selection pin requires the complete reviewed USB/SCSI identity fingerprint"
#endif
static void preflight_log_u64(const char *label,uint64_t value)
{
    char digits[21]; size_t n=0;
    do { digits[n++]=(char)('0'+value%10); value/=10; } while (value && n<sizeof(digits));
    log_text(label);
    while (n) { char digit[2]={digits[--n],0}; log_text(digit); }
    log_text("\n");
}
#ifdef SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID
static bool preflight_text_equal(const char *a,const char *b)
{
    if (!a || !b) { return false; }
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static bool preflight_expected_identity_matches(const struct usb_preflight_identity *d)
{
    return d && d->usb_vid==SEYRIX_USB_PREFLIGHT_EXPECTED_USB_VID &&
        d->usb_pid==SEYRIX_USB_PREFLIGHT_EXPECTED_USB_PID &&
        preflight_text_equal(d->inquiry_vendor,SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_VENDOR) &&
        preflight_text_equal(d->inquiry_product,SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_PRODUCT) &&
        preflight_text_equal(d->inquiry_revision,SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_REVISION);
}
#endif
static void preflight_print_identity(size_t index,const struct usb_preflight_identity *d)
{
    char identifier[40];
    preflight_log_u64("USB_PREFLIGHT_DEVICE_INDEX=",index);
    preflight_log_u64("USB_PREFLIGHT_CONTROLLER_PCI_SEGMENT=",d->pci_segment);
    preflight_log_u64("USB_PREFLIGHT_CONTROLLER_PCI_BUS=",d->pci_bus);
    preflight_log_u64("USB_PREFLIGHT_CONTROLLER_PCI_DEVICE=",d->pci_slot);
    preflight_log_u64("USB_PREFLIGHT_CONTROLLER_PCI_FUNCTION=",d->pci_function);
    preflight_log_u64("USB_PREFLIGHT_CONTROLLER_VENDOR_ID=",d->pci_vendor);
    preflight_log_u64("USB_PREFLIGHT_CONTROLLER_DEVICE_ID=",d->pci_device);
    preflight_log_u64("USB_PREFLIGHT_ROOT_PORT=",d->root_port);
    preflight_log_u64("USB_PREFLIGHT_HUB_DEPTH=",d->hub_depth);
    preflight_log_u64("USB_PREFLIGHT_HUB_ROUTE=",d->route);
    preflight_log_u64("USB_PREFLIGHT_USB_VID=",d->usb_vid);
    preflight_log_u64("USB_PREFLIGHT_USB_PID=",d->usb_pid);
    preflight_log_u64("USB_PREFLIGHT_USB_REVISION=",d->usb_revision);
    preflight_log_u64("USB_PREFLIGHT_USB_DEVICE_CLASS=",d->device_class);
    preflight_log_u64("USB_PREFLIGHT_USB_DEVICE_SUBCLASS=",d->device_subclass);
    preflight_log_u64("USB_PREFLIGHT_USB_DEVICE_PROTOCOL=",d->device_protocol);
    preflight_log_u64("USB_PREFLIGHT_STORAGE_INTERFACE_CLASS=",d->storage_interface_class);
    preflight_log_u64("USB_PREFLIGHT_STORAGE_INTERFACE_SUBCLASS=",d->storage_interface_subclass);
    preflight_log_u64("USB_PREFLIGHT_STORAGE_INTERFACE_PROTOCOL=",d->storage_interface_protocol);
    log_text("USB_PREFLIGHT_STORAGE_TRANSPORT=USB_MASS_STORAGE_BULK_ONLY_TRANSPORT\n");
    preflight_log_u64("USB_PREFLIGHT_LUN=",d->lun);
    log_text(d->usb_serial_valid ? "USB_PREFLIGHT_USB_SERIAL=" : "USB_PREFLIGHT_USB_SERIAL=UNAVAILABLE\n");
    if (d->usb_serial_valid) { log_text(d->usb_serial); log_text("\n"); }
    log_text("USB_PREFLIGHT_SCSI_INQUIRY_VALID="); log_text(d->inquiry_valid ? "YES\n" : "NO\n");
    if (d->inquiry_valid) {
        log_text("USB_PREFLIGHT_SCSI_VENDOR="); log_text(d->inquiry_vendor); log_text("\n");
        log_text("USB_PREFLIGHT_SCSI_PRODUCT="); log_text(d->inquiry_product); log_text("\n");
        log_text("USB_PREFLIGHT_SCSI_REVISION="); log_text(d->inquiry_revision); log_text("\n");
    }
    log_text("USB_PREFLIGHT_REMOVABLE="); log_text(d->removable ? "YES\n" : "NO_OR_UNKNOWN\n");
    log_text("USB_PREFLIGHT_BOT_ONLINE="); log_text(d->bot_supported ? "YES\n" : "NO\n");
    if (d->geometry_valid) {
        preflight_log_u64("USB_PREFLIGHT_LOGICAL_BLOCK_COUNT=",d->logical_blocks);
        preflight_log_u64("USB_PREFLIGHT_LOGICAL_SECTOR_SIZE=",d->logical_sector_size);
        preflight_log_u64("USB_PREFLIGHT_CAPACITY_BYTES=",d->capacity_bytes);
    } else { log_text("USB_PREFLIGHT_GEOMETRY=UNAVAILABLE\n"); }
    enum usb_preflight_vpd83_status vpd83_status=usb_preflight_vpd83_identifier_status(
        d->vpd83,d->vpd83_length,identifier,sizeof(identifier));
    log_text("USB_PREFLIGHT_VPD83_LU_IDENTIFIER_STATUS=");
    log_text(usb_preflight_vpd83_status_name(vpd83_status)); log_text("\n");
    if (vpd83_status==USB_PREFLIGHT_VPD83_VALID) {
        log_text("USB_PREFLIGHT_VPD83_LU_IDENTIFIER="); log_text(identifier); log_text("\n");
    } else { log_text("USB_PREFLIGHT_VPD83_LU_IDENTIFIER=UNAVAILABLE_OR_AMBIGUOUS\n"); }
    preflight_log_u64("USB_PREFLIGHT_VPD80_PAGE_BYTES=",d->vpd80_length);
    preflight_log_u64("USB_PREFLIGHT_VPD83_PAGE_BYTES=",d->vpd83_length);
    log_text("USB_PREFLIGHT_USB_DESCRIPTOR_IDENTITY=BRIDGE_REPORTED_ONLY\n");
    log_text("USB_PREFLIGHT_SCSI_IDENTITY=DEVICE_OR_BRIDGE_REPORTED\n");
}
void xhci_storage_physical_preflight_run(void)
{
    static struct usb_preflight_identity devices[CONTROLLERS*XHCI_DEVICES];
    static struct xhci_device *owners[CONTROLLERS*XHCI_DEVICES];
    size_t count=0,ready=0,candidates=0;
#ifdef SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID
    size_t matching_pin=0,selected=SIZE_MAX;
#endif
    xhci_diagnostic("USB PREFLIGHT: read-only inventory; detailed fields follow on serial.\n");
    log_text("USB_PREFLIGHT_STATE=DISCOVERING\n");
    /* Let bounded root-port and hub polling discover attached storage before
     * forming the complete candidate set. No target read occurs in this wait. */
    xhci_delay(500);
    for (unsigned int c=0;c<controller_count;++c) {
        for (unsigned int i=0;i<XHCI_DEVICES;++i) {
            struct xhci_device *device=&controllers[c].devices[i];
            if (!device->occupied || !device->storage || count>=CONTROLLERS*XHCI_DEVICES) { continue; }
            if (!xhci_storage_preflight_identity(device,&devices[count])) { continue; }
            owners[count]=device;
            if (devices[count].bot_supported && devices[count].inquiry_valid && devices[count].geometry_valid) { ++ready; }
            if (usb_preflight_target_candidate(&devices[count])) { ++candidates; }
            ++count;
        }
    }
    preflight_log_u64("USB_PREFLIGHT_DEVICE_COUNT=",count);
    for (size_t i=0;i<count;++i) { preflight_print_identity(i,&devices[i]); }
    log_text("USB_PREFLIGHT_READ_ONLY_SCSI_PROBE_SET=INQUIRY,TEST_UNIT_READY,REQUEST_SENSE,READ_CAPACITY_10,READ_CAPACITY_16,READ_10,READ_16\n");
    log_text("USB_PREFLIGHT_READ_16=NOT_PROBED\n");
    log_text("USB_PREFLIGHT_WRITE_COMMANDS=EXCLUDED\nUSB_PREFLIGHT_MEDIA_MUTATION=FORBIDDEN\n");
    preflight_log_u64("USB_PREFLIGHT_TARGET_CANDIDATE_COUNT=",candidates);
    log_text("USB_PREFLIGHT_TARGET_CANDIDATE_BASIS=BOT_SUPPORTED+VALID_PRINTABLE_INQUIRY+EXACT_160041885696_BYTE_GEOMETRY\n");
#ifdef SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID
    size_t vpd_pin_matches=0;
    bool candidate_has_identifier=false;
    for (size_t i=0;i<count;++i) {
        char identifier[40];
        if (!usb_preflight_target_candidate(&devices[i])) { continue; }
        if (!usb_preflight_vpd83_identifier(devices[i].vpd83,devices[i].vpd83_length,identifier,sizeof(identifier))) { continue; }
        candidate_has_identifier=true;
        if (preflight_text_equal(identifier,SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID)) {
            ++vpd_pin_matches;
            if (preflight_expected_identity_matches(&devices[i])) { selected=i; ++matching_pin; }
        }
    }
    bool explicit_selection=matching_pin==1 && candidates==1;
    enum usb_preflight_target_status status=usb_preflight_target_classify(devices,count,selected,explicit_selection,0);
    if (candidates>1 || vpd_pin_matches>1) { status=USB_PREFLIGHT_MULTIPLE_CANDIDATES; }
    else if (vpd_pin_matches && !matching_pin) { status=USB_PREFLIGHT_TARGET_MISMATCH; }
    else if (!vpd_pin_matches && candidates) {
        status=candidate_has_identifier ? USB_PREFLIGHT_TARGET_MISMATCH : USB_PREFLIGHT_IDENTITY_INSUFFICIENT;
    }
#else
    enum usb_preflight_target_status status=usb_preflight_target_classify(devices,count,SIZE_MAX,false,0);
    log_text("USB_PREFLIGHT_TARGET_AUTHORIZATION=NO_IDENTITY_PIN; CANDIDATE_STATUS_DOES_NOT_IDENTIFY_THE_PHYSICAL_DISK\n");
#endif
    if (!count || !ready) { status=USB_PREFLIGHT_DEVICE_UNAVAILABLE; }
    log_text("USB_PREFLIGHT_TARGET_STATUS="); log_text(usb_preflight_target_status_name(status)); log_text("\n");
    xhci_diagnostic("USB PREFLIGHT TARGET STATUS: ");
    xhci_diagnostic(usb_preflight_target_status_name(status));
    xhci_diagnostic("\n");
#ifdef SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID
    if (status==USB_PREFLIGHT_TARGET_CONFIRMED && selected<count) {
        log_text("USB_PREFLIGHT_IDENTITY=VPD83_LU_PIN_PLUS_USB_VID_PID_AND_SCSI_INQUIRY_FINGERPRINT_PLUS_EXACT_GEOMETRY\n");
        log_text("USB_PREFLIGHT_IDENTITY_POLICY=OPERATOR_REVIEWED_PIN_MATCHED_UNIQUELY_IN_CURRENT_INVENTORY; USB SERIAL IS CORROBORATIVE_ONLY\n");
        enum usb_preflight_result result=xhci_storage_preflight_test(owners[selected],&devices[selected]);
        log_text("USB_PREFLIGHT_FINAL_RESULT="); log_text(usb_preflight_result_name(result)); log_text("\n");
        xhci_diagnostic("USB PREFLIGHT FINAL: "); xhci_diagnostic(usb_preflight_result_name(result)); xhci_diagnostic("\n");
        return;
    }
#endif
    log_text("USB_PREFLIGHT_IDENTITY=INSUFFICIENT_FOR_TARGET_READS\n");
    log_text("USB_PREFLIGHT_GEOMETRY=NOT_TESTED\nUSB_PREFLIGHT_PARTITION_STATUS=NOT_TESTED\nUSB_PREFLIGHT_READ_TEST=NOT_TESTED\n");
    log_text("USB_PREFLIGHT_FINAL_RESULT=INCONCLUSIVE\n");
    xhci_diagnostic("USB PREFLIGHT FINAL: INCONCLUSIVE; no target-specific reads were issued.\n");
}
#endif
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
bool xhci_storage_experimental_run(void)
{
    if (controller_count!=1) { xhci_diagnostic("USB experimental run rejected: expected exactly one xHCI controller.\n"); return false; }
    return xhci_storage_experimental_controller(&controllers[0]);
}
#endif
#ifdef SEYRIX_USB_STORAGE_REBOOT_VERIFIER
bool xhci_storage_reboot_verify_run(const void *manifest,size_t length)
{
    if (controller_count!=1) {
        log_text("USB_REBOOT_VERIFY_RESULT {\"schema\":1,\"run_id\":\"\",\"classification\":\"VERIFICATION_ERROR\",\"reason\":\"controller_count\",\"lba\":0,\"count\":0,\"bytes\":0,\"snapshot_match\":false,\"pattern_match\":false}\n");
        return false;
    }
    return xhci_storage_reboot_verify_controller(&controllers[0],manifest,length);
}
#endif
static bool shutdown_wait_halted(struct xhci_controller *c)
{
#if defined(SEYRIX_PHASE7E_XHCI_TIMEOUT)
    (void)c; return false;
#else
    for (unsigned int i=0;i<10000000u;++i) {
        uint32_t status=xhci_read(c,c->op+4);
        if (status==UINT32_MAX) { return false; }
        if (status&1u) { return true; }
        __asm__ volatile("pause":::"memory");
    }
    return false;
#endif
}
struct shutdown_result xhci_shutdown(void)
{
    struct shutdown_result result={"xHCI",0,"none",SHUTDOWN_SUCCESS,0,false};
    topology_wake=0;
    for (unsigned int i=0;i<controller_count;++i) {
        struct xhci_controller *c=&controllers[i]; result.identity=i;
        c->stopping=true;c->topology_ready=false;
        for (unsigned int j=0;j<XHCI_DEVICES;++j) {
            c->devices[j].active=false; xhci_input_disconnect(&c->devices[j]);
            if (c->devices[j].storage) { c->devices[j].bot.online=false; }
        }
        if (!c->published || !c->capabilities_valid) {
            pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));continue;
        }
        result.stage="endpoint/ring ownership";
        if (c->storage_busy || c->servicing || c->request.expected) {
            xhci_mask_interrupter(c);xhci_irq_disable(c);
            pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));
            c->quarantined=true;xhci_dma_quarantine_all(c);result.state=SHUTDOWN_DEFERRED;result.dma_quarantined=true;return result;
        }
        result.stage="interrupt mask";xhci_mask_interrupter(c);xhci_irq_disable(c);
        result.stage="controller halt";xhci_write(c,c->op,xhci_read(c,c->op)&~5u);
        if (!shutdown_wait_halted(c)) {
            result.native_error=xhci_read(c,c->op+4);result.state=SHUTDOWN_TIMEOUT;
            pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));c->quarantined=true;xhci_dma_quarantine_all(c);result.dma_quarantined=true;return result;
        }
        result.stage="PCI bus master disable";
        pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));
        if (pci_read(c->pci,4)&4u) {
            c->quarantined=true;xhci_dma_quarantine_all(c);result.state=SHUTDOWN_FAILED;result.dma_quarantined=true;return result;
        }
        c->containment_bus_master_disabled=true;c->running=false;
        if (!xhci_dma_quiesced(c)) {
            c->quarantined=true;xhci_dma_quarantine_all(c);result.state=SHUTDOWN_FAILED;result.dma_quarantined=true;return result;
        }
        /* DMA remains resident through reset. This avoids freeing a ring if a
         * broken controller performed a late fetch despite HCHalted. */
    }
    return result;
}
void xhci_stats(void)
{
    for (unsigned int i = 0; i < controller_count; ++i) {
        struct xhci_controller *c = &controllers[i];
        unsigned int active = 0, hubs = 0, keyboards = 0, mice=0, storage = 0, quarantined = 0;
        for (unsigned int j = 0; j < XHCI_DEVICES; ++j) {
            struct xhci_device *d = &c->devices[j];
            if (d->active) { ++active; if (d->hub) { ++hubs; } else if (d->storage) { ++storage; } else if (d->mouse) { ++mice; } else { ++keyboards; } }
            if (d->quarantined) { ++quarantined; }
        }
        log_hex("Phase6B4 active USB devices: ",active); log_hex("Phase6B4 active USB hubs: ",hubs);
        log_hex("Phase6B4 active USB keyboards: ",keyboards); log_hex("Phase6B4 quarantined USB devices: ",quarantined);
        log_hex("Phase7C2 active USB storage: ",storage); log_hex("Phase8F active USB mice: ",mice);
        log_hex("Phase6A xHCI ISR calls: ",c->isr_calls); log_hex("Phase6A polled events: ",c->poll_events);
        log_hex("Phase6A USB IRQs: ",c->interrupts); log_hex("Phase6A HID reports: ",c->reports);
        log_hex("Phase6A unexpected events: ",c->unexpected); log_hex("Phase6A USB errors: ",c->errors);
        log_hex("Phase6A resident DMA pages: ",c->page_count);
        log_hex("Phase6A resident MMIO page-table pages: ",c->mapping_pages);
        pci_interrupt_diagnostics(c->pci_irq);
    }
    log_hex("Phase6A resident USB worker pages: ",topology_worker_pages);
    struct pci_irq_accounting accounting; pci_interrupt_accounting(&accounting);
    log_hex("Phase6B3 PCI IRQ live handles: ",accounting.live);
    log_hex("Phase6B3 PCI IRQ released handles: ",accounting.released);
    log_hex("Phase6B3 PCI IRQ quarantined vectors: ",accounting.quarantined);
    log_hex("Phase6B3 PCI IRQ table pages: ",accounting.table_pages);
}
