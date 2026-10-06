#include "xhci_internal.h"
#include <seyrix/log.h>
void xhci_irq_disable(struct xhci_controller *c)
{
    if (c->pci_irq) { (void)pci_interrupt_disable(c->pci_irq); }
    pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|(1u<<10)) & ~4u));
}
bool xhci_irq_probe(struct xhci_controller *c)
{
    pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|(1u<<10)) & ~4u));
    return pci_interrupt_quiesce(c->pci);
}
bool xhci_irq_setup(struct xhci_controller *c,unsigned int index,irq_handler handler)
{
    (void)index;
    xhci_diagnostic(c->pci.msix_cap ? "USB IRQ: MSI-X supported\n" : "USB IRQ: MSI-X not supported\n");
    xhci_diagnostic(c->pci.msi_cap ? "USB IRQ: MSI supported\n" : "USB IRQ: MSI not supported\n");
    struct pci_mmio_range reserved[3]={
        {c->bar.base,c->op+0x400u+c->ports*16u},
        {c->bar.base+c->runtime,0x20u+((xhci_read(c,4)>>8)&0x7ffu)*0x20u},
        {c->bar.base+c->doorbell,(c->slots+1u)*4u}
    };
    if (!pci_request_interrupt_ex(c->pci,handler,c,PCI_IRQ_DEFAULT,reserved,3,&c->pci_irq)) { return false; }
    c->irq=pci_interrupt_vector(c->pci_irq); c->irq_owned=true;
    enum pci_irq_mode mode=pci_interrupt_mode(c->pci_irq);
    c->message_irq=mode!=PCI_IRQ_INTX; c->using_msix=mode==PCI_IRQ_MSIX;
    c->mapping_pages+=pci_interrupt_mapping_pages(c->pci_irq);
    return true;
}
bool xhci_irq_enable(struct xhci_controller *c)
{
    if (!pci_interrupt_enable(c->pci_irq)) { return false; }
    if (c->message_irq) {
        const char *hex="0123456789ABCDEF";
        char text[]={hex[c->irq>>4],hex[c->irq&15],'\n',0};
        xhci_diagnostic(c->using_msix ? "USB IRQ: using MSI-X vector " : "USB IRQ: using MSI vector ");
        xhci_diagnostic(text); log_hex("USB message vector: ",c->irq);
    } else { xhci_diagnostic("USB IRQ: using INTx\n"); }
    return true;
}


