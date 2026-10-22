#include <seyrix/xhci.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
void xhci_ring_init(struct xhci_ring *r, void *memory, uint64_t device_address)
{
    *r = (struct xhci_ring){memory,device_address,0,true};
    for (unsigned int i = 0; i < XHCI_TRBS; ++i) { r->trbs[i] = (struct xhci_trb){0,0,0}; }
}
uint64_t xhci_ring_push(struct xhci_ring *r, uint64_t parameter, uint32_t status, uint32_t control)
{
    if (r->next == XHCI_TRBS-1) {
        volatile struct xhci_trb *link = &r->trbs[r->next];
        link->parameter = r->device_address; link->status = 0;
        __asm__ volatile ("sfence" : : : "memory");
        link->control = (6u << 10) | 2u | (r->cycle ? 1u : 0u);
        r->next = 0; r->cycle = !r->cycle;
    }
    unsigned int index = r->next++;
    volatile struct xhci_trb *trb = &r->trbs[index];
    trb->parameter = parameter; trb->status = status;
    __asm__ volatile ("sfence" : : : "memory");
    trb->control = (control & ~1u) | (r->cycle ? 1u : 0u);
    return r->device_address + index * 16u;
}
void xhci_ring_self_test(void)
{
    static struct xhci_trb memory[XHCI_TRBS]; struct xhci_ring r;
    xhci_ring_init(&r,memory,4096);
    for (unsigned int i = 0; i < 255; ++i) {
        if (xhci_ring_push(&r,i,0,9u << 10) != 4096+i*16u || !(memory[i].control & 1)) { kernel_panic("xHCI ring producer"); }
    }
    if (xhci_ring_push(&r,255,0,9u << 10) != 4096 || r.cycle || r.next != 1 ||
        memory[0].control & 1 || memory[255].control != ((6u << 10) | 3u) || memory[255].parameter != 4096) { kernel_panic("xHCI ring wrap"); }
    for (unsigned int i = 1; i < 256; ++i) { (void)xhci_ring_push(&r,i,0,9u << 10); }
    if (!r.cycle || memory[255].control != ((6u << 10) | 2u) || !(memory[0].control & 1)) { kernel_panic("xHCI second cycle"); }
    log_text("PASS: Phase6A ring Link TRB and two cycle transitions.\n");
}
