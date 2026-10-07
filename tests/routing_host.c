#include <seyrix/pci_routing.h>
#include <seyrix/sync.h>
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state flags) { (void)flags; }
bool irq_in_dispatch(void) { return false; }
void __chkstk(void) { }
static struct pci_device bridges[2];
static uint8_t secondaries[2];
static unsigned int bridge_count;
uint32_t pci_read(struct pci_device d,uint8_t offset) {
    if (offset==0x18) { for (unsigned int i=0;i<bridge_count;++i) {
        if (d.segment==bridges[i].segment && d.bus==bridges[i].bus && d.device==bridges[i].device) { return d.bus | (uint32_t)secondaries[i]<<8 | 255u<<16; }
    } } return UINT32_MAX;
}
void pci_enumerate(pci_visit visit,void *context) { for (unsigned int i=0;i<bridge_count;++i) { visit(bridges[i],0x060400,context); } }
/* Export stable wrappers so Python drives the real bounded parser. */
__declspec(dllexport) int routing_load(const uint8_t *p,unsigned int n) { acpi_routing_reset(); pci_routing_reset(); bridge_count=0; return acpi_routing_load(p,n) && acpi_routing_finish(); }
__declspec(dllexport) unsigned int routing_roots(void) { return acpi_pci_roots(0); }
__declspec(dllexport) int routing_get(unsigned int dev,unsigned int fn,unsigned int pin,uint32_t *gsi,unsigned int *flags)
{
    const struct acpi_pci_root *roots;
    if (!acpi_pci_roots(&roots)) { return 0; }
    struct pci_intx_route r;
    if (!acpi_prt_lookup(roots[0].node,(uint8_t)dev,(uint8_t)fn,(uint8_t)pin,&r)) { return 0; }
    *gsi=r.gsi; *flags=(r.low ? 1u : 0u)|(r.level ? 2u : 0u)|(r.shared ? 4u : 0u); return 1;
}
__declspec(dllexport) int routing_swizzle(unsigned int pin,unsigned int device) { uint8_t out; return pci_intx_swizzle((uint8_t)pin,(uint8_t)device,&out) ? out : 0; }
__declspec(dllexport) int routing_resource(const uint8_t *p,unsigned int n,unsigned int index)
{
    struct pci_intx_route r={0}; return acpi_irq_resource(p,n,index,&r);
}

__declspec(dllexport) void routing_bridge(unsigned int index,unsigned int segment,unsigned int bus,unsigned int dev,unsigned int secondary)
{
    if (index>=2) { return; }
    bridges[index]=(struct pci_device){.segment=(uint16_t)segment,.bus=(uint8_t)bus,.device=(uint8_t)dev,.header_type=1};
    secondaries[index]=(uint8_t)secondary; if (index>=bridge_count) { bridge_count=index+1; }
}
__declspec(dllexport) int routing_resolve(unsigned int segment,unsigned int bus,unsigned int dev,unsigned int fn,unsigned int pin,uint32_t *gsi)
{
    struct pci_intx_route route;
    if (!pci_resolve_intx((struct pci_device){.segment=(uint16_t)segment,.bus=(uint8_t)bus,.device=(uint8_t)dev,.function=(uint8_t)fn},(uint8_t)pin,&route)) { return 0; }
    *gsi=route.gsi; return 1;
}
