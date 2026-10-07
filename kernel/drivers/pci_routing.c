#include <seyrix/pci_routing.h>
#include <seyrix/irq.h>
#include <seyrix/sync.h>
#define CACHE_SIZE 128u
#define BRIDGE_DEPTH 32u
static struct { struct pci_device pci; uint8_t pin; struct pci_intx_route route; } cache[CACHE_SIZE];
static unsigned int cache_count;
void pci_routing_reset(void) { cache_count=0; }
bool pci_intx_swizzle(uint8_t pin,uint8_t device,uint8_t *out)
{
    if (!out || pin<1 || pin>4 || device>31) { return false; }
    *out=(uint8_t)(((pin-1+device)&3)+1); return true;
}
struct parent_search { struct pci_device child, bridge; unsigned int matches; };
static bool parent_visit(struct pci_device d,uint32_t cls,void *context)
{
    struct parent_search *s=context;
    if (d.segment!=s->child.segment || cls>>8!=0x0604 || (d.header_type & 127)!=1) { return true; }
    uint32_t buses=pci_read(d,0x18);
    if ((uint8_t)buses==d.bus && (uint8_t)(buses>>8)==s->child.bus && d.bus!=s->child.bus && s->child.bus<=(uint8_t)(buses>>16)) {
        s->bridge=d; ++s->matches;
    }
    return true;
}
bool pci_resolve_intx(struct pci_device d,uint8_t pin,struct pci_intx_route *out)
{
    if (!out || pin<1 || pin>4 || d.device>31 || d.function>7 || irq_in_dispatch()) { return false; }
    irq_state flags=arch_irq_save();
    for (unsigned int i=0;i<cache_count;++i) {
        if (cache[i].pci.segment==d.segment && cache[i].pci.bus==d.bus && cache[i].pci.device==d.device && cache[i].pci.function==d.function && cache[i].pin==pin) { *out=cache[i].route; arch_irq_restore(flags); return true; }
    }
    const struct acpi_pci_root *roots; unsigned int count=acpi_pci_roots(&roots); const struct acpi_pci_root *root=0;
    for (unsigned int i=0;i<count;++i) { if (d.segment==roots[i].segment && d.bus>=roots[i].first_bus && d.bus<=roots[i].last_bus) { if (root) { arch_irq_restore(flags); return false; } root=&roots[i]; } }
    if (!root || cache_count==CACHE_SIZE) { arch_irq_restore(flags); return false; }
    struct pci_device chain[BRIDGE_DEPTH]; unsigned int depth=0; chain[depth++]=d;
    while (chain[depth-1].bus!=root->first_bus) {
        struct parent_search s={.child=chain[depth-1]}; pci_enumerate(parent_visit,&s);
        if (s.matches!=1 || depth==BRIDGE_DEPTH) { arch_irq_restore(flags); return false; }
        for (unsigned int i=0;i<depth;++i) { if (chain[i].bus==s.bridge.bus) { arch_irq_restore(flags); return false; } }
        chain[depth++]=s.bridge;
    }
    /* Map root-to-leaf namespace scopes; an absent bridge node has no _PRT.
     * Walk back upward, rotating only when crossing a bridge without a match. */
    uint16_t scopes[BRIDGE_DEPTH]; scopes[depth-1]=root->node;
    for (unsigned int i=depth-1;i>0;--i) {
        uint16_t child;
        scopes[i-1]=scopes[i]!=UINT16_MAX && acpi_pci_child(scopes[i],chain[i].device,chain[i].function,&child) ? child : UINT16_MAX;
    }
    struct pci_intx_route route; bool found=false; uint8_t effective=pin;
    for (unsigned int i=0;i<depth;++i) {
        if (scopes[i]!=UINT16_MAX && acpi_prt_lookup(scopes[i],chain[i].device,chain[i].function,(uint8_t)(effective-1),&route)) { found=true; break; }
        if (i+1<depth && !pci_intx_swizzle(effective,chain[i].device,&effective)) { break; }
    }
    if (found) { route.root=root->node; route.pin=pin; cache[cache_count].pci=d; cache[cache_count].pin=pin; cache[cache_count++].route=route; *out=route; }
    arch_irq_restore(flags); return found;
}
