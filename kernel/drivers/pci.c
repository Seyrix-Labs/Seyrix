#include <seyrix/boot_checkpoint.h>
#include <seyrix/pci.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/pci_routing.h>
void pci_command(struct pci_device d, uint16_t command)
{
    /* Upper half is status/W1C: never echo it in a command write. */
    (void)pci_config_write16(d,4,command);
}
static bool scan_bus(uint16_t segment, uint8_t bus, bool seen[256], pci_visit visit, void *context)
{
    if (seen[bus]) { return true; } seen[bus]=true;
    uint8_t queue[256]; unsigned int head=0,tail=1; queue[0]=bus;
    while (head<tail) { bus=queue[head++];
    for (unsigned int dev=0;dev<32;++dev) {
        struct pci_device d={.segment=segment,.bus=bus,.device=(uint8_t)dev};
        if ((pci_read(d,0) & 65535)==65535) { continue; }
        unsigned int count=(pci_read(d,12) & 0x800000) ? 8 : 1;
        for (unsigned int fn=0;fn<count;++fn) {
            d.function=(uint8_t)fn; uint32_t id=pci_read(d,0);
            if ((id & 65535)==65535) { continue; }
            uint32_t cls=pci_read(d,8)>>8;
            d.vendor_id=(uint16_t)id; d.device_id=(uint16_t)(id>>16);
            d.class_code=(uint8_t)(cls>>16); d.subclass=(uint8_t)(cls>>8); d.prog_if=(uint8_t)cls;
            d.header_type=(uint8_t)(pci_read(d,12)>>16); d.backend=pci_config_backend(d);
            log_hex("PCI segment: ",segment); log_hex("PCI bus: ",bus);
            log_hex("PCI device/function: ",dev*8+fn);
            log_text(d.backend==PCI_CONFIG_ECAM ? "PCI backend: ECAM\n" : "PCI backend: mechanism #1\n");
            d.msi_cap=0; d.msix_cap=0;
            for (unsigned int i=0;i<6;++i) { d.bars[i]=(struct pci_bar){0}; }
            d.capabilities_valid=pci_probe_capabilities(d,&d.msi_cap,&d.msix_cap);
            unsigned int bar_count=(d.header_type & 127)==0 ? 6u : ((d.header_type & 127)==1 ? 2u : 0u);
            for (unsigned int i=0;i<bar_count;++i) {
                uint32_t low=pci_read(d,(uint8_t)(16+4*i));
                struct pci_bar *bar=&d.bars[i]; *bar=(struct pci_bar){0};
                if (low==UINT32_MAX || !low) { continue; }
                bar->io=(low & 1)!=0; bar->prefetchable=!bar->io && (low & 8)!=0;
                bar->base=low & (bar->io ? ~3u : ~15u);
                if (!bar->io && ((low>>1)&3)==2) {
                    bar->wide=true;
                    if (i+1==bar_count) { bar->base=0; continue; }
                    bar->base|=(uint64_t)pci_read(d,(uint8_t)(20+4*i))<<32;
                    bar->upper_half=false;
                    d.bars[++i]=(struct pci_bar){.upper_half=true};
                } else if (!bar->io && ((low>>1)&3)) { bar->base=0; }
                bar->assigned=bar->base!=0;
                /* Passive enumeration deliberately leaves size unknown. */
                bar->size=0; bar->size_known=false;
            }
            if (!visit(d,cls,context)) { return false; }
            if (cls>>8==0x0604 && (d.header_type & 127)==1) {
                uint32_t buses=pci_read(d,0x18); uint8_t secondary=(uint8_t)(buses>>8), subordinate=(uint8_t)(buses>>16);
                if ((uint8_t)buses==bus && secondary && secondary!=bus && secondary<=subordinate &&
                    !seen[secondary] && tail<256) { seen[secondary]=true; queue[tail++]=secondary; }
            }
        }
    }
    }
    return true;
}
void pci_enumerate(pci_visit visit, void *context)
{
    if (!visit) { return; }
    boot_checkpoint(BOOT_PCI_ENUM,BOOT_ENTER);
    bool seen[ACPI_MAX_ECAM+ACPI_MAX_ROOTS+1][256]={{0}};
    uint16_t segments[ACPI_MAX_ECAM+ACPI_MAX_ROOTS+1]={0}; unsigned int segment_count=1;
    if (!scan_bus(0,0,seen[0],visit,context)) { return; }
    const struct acpi_pci_root *roots; unsigned int root_count=acpi_pci_roots(&roots);
    for (unsigned int i=0;i<root_count;++i) {
#if SEYRIX_PCI_LEGACY
        if (roots[i].segment) { continue; }
#endif
        unsigned int index=0;
        while (index<segment_count && segments[index]!=roots[i].segment) { ++index; }
        if (index==segment_count) { segments[segment_count++]=roots[i].segment; }
        if (!scan_bus(roots[i].segment,roots[i].first_bus,seen[index],visit,context)) { return; }
    }
#if !SEYRIX_PCI_LEGACY
    const struct acpi_platform *p=acpi_get_platform();
    if (p) { for (unsigned int i=0;i<p->ecam_count;++i) {
        unsigned int index=0;
        while (index<segment_count && segments[index]!=p->ecam[i].segment) { ++index; }
        if (index==segment_count) {
            if (segment_count==ACPI_MAX_ECAM+ACPI_MAX_ROOTS+1) { return; }
            segments[segment_count++]=p->ecam[i].segment;
        }
        /* An MCFG allocation explicitly permits access across its bus range. */
        for (unsigned int b=p->ecam[i].first_bus;b<=p->ecam[i].last_bus;++b) {
            if (!scan_bus(p->ecam[i].segment,(uint8_t)b,seen[index],visit,context)) { return; }
        }
    } }
#else
    (void)segments; (void)segment_count;
#endif
    boot_checkpoint(BOOT_PCI_ENUM,BOOT_DONE);
}
bool pci_decode_mmio_bar(uint32_t low, uint32_t high, uint32_t ml, uint32_t mh, struct pci_bar *bar)
{
    unsigned int type = (low >> 1) & 3;
    if (!bar || low == UINT32_MAX || (low & 1) || (type != 0 && type != 2)) { return false; }
    uint64_t base = low & ~UINT32_C(15), mask = ml & ~UINT32_C(15);
    bool wide = type == 2;
    if (wide) { base |= (uint64_t)high << 32; mask |= (uint64_t)mh << 32; }
    else { mask |= UINT64_C(0xffffffff00000000); }
    uint64_t size = ~mask + 1;
    if (!base || !size || (size & (size-1)) || (base & (size-1)) ||
        size < 16 || size-1 > UINT64_C(0x000fffffffffffff) ||
        base > UINT64_C(0x000fffffffffffff) - (size-1)) { return false; }
    *bar = (struct pci_bar){.base=base,.size=size,.assigned=true,.size_known=true,
                            .wide=wide,.prefetchable=(low & 8)!=0}; return true;
}
bool pci_probe_mmio_bar_size(struct pci_device d, unsigned int index, struct pci_bar *bar)
{
    if (index >= ((((pci_read(d,12) >> 16) & 127)==1) ? 2u : 6u) || ((pci_read(d,12) >> 16) & 127)>1) { return false; }
    /* Reject an index that is the upper half of a preceding wide BAR. */
    for (unsigned int i = 0; i < index; ++i) {
        uint32_t prior = pci_read(d,(uint8_t)(16+4*i));
        if (!(prior & 1) && ((prior >> 1) & 3) == 2) {
            if (++i == index) { return false; }
        }
    }
    uint8_t offset = (uint8_t)(16+4*index);
    uint32_t low = pci_read(d,offset); bool wide = ((low >> 1) & 3) == 2;
    if ((low==UINT32_MAX) || !low || (low & 1) ||
        (wide && index+1 >= ((((pci_read(d,12)>>16)&127)==1) ? 2u : 6u))) { return false; }
    irq_state flags = arch_irq_save();
    uint16_t command;
    if (!pci_config_read16(d,4,&command) || (command & 4u)) { arch_irq_restore(flags); return false; }
    uint32_t high = wide ? pci_read(d,(uint8_t)(offset+4)) : 0;
    uint32_t ml=0, mh=0;
    bool command_disabled=!(command & 3u) || pci_config_write16(d,4,(uint16_t)(command & ~3u));
    bool probe_written=command_disabled && pci_config_write32(d,offset,UINT32_MAX);
    if (probe_written && wide) { probe_written=pci_config_write32(d,(unsigned int)offset+4,UINT32_MAX); }
    if (probe_written) {
        probe_written=pci_config_read32(d,offset,&ml) &&
                      (!wide || pci_config_read32(d,(unsigned int)offset+4,&mh));
    }
    bool bar_restored=pci_config_write32(d,offset,low);
    if (wide) { bar_restored=pci_config_write32(d,(unsigned int)offset+4,high) && bar_restored; }
    bool command_restored=!(command & 3u) || pci_config_write16(d,4,command);
    arch_irq_restore(flags);
    if (!probe_written || !bar_restored || !command_restored) { return false; }
    return pci_decode_mmio_bar(low,high,ml,mh,bar);
}
void pci_self_test(void)
{
    struct pci_bar b;
    if (!pci_decode_mmio_bar(0xf0000000,0,0xffff0000,0,&b) || b.size != 65536 || b.wide ||
        !pci_decode_mmio_bar(0x100004,1,0xffff0004,UINT32_MAX,&b) || !b.wide || b.base != UINT64_C(0x100100000) ||
        pci_decode_mmio_bar(1,0,0,0,&b) || pci_decode_mmio_bar(6,0,0,0,&b) ||
        pci_decode_mmio_bar(0xf0001000,0,0xffff0000,0,&b) ||
        pci_decode_mmio_bar(0xf0000000,0,0xffff5000,0,&b)) { kernel_panic("PCI BAR validation"); }
    uint32_t config[64] = {0}; uint8_t msi,msix;
    config[1] = 1u << 20; config[13] = 0x70;
    config[28] = 17u | (0x40u << 8); config[16] = 5u | (1u << 23) | (1u << 24);
    if (!pci_message_capabilities(config,&msi,&msix) || msi != 0x40 || msix != 0x70) { kernel_panic("PCI nonmonotonic MSI chain"); }
    config[16] |= 0x70u << 8;
    if (pci_message_capabilities(config,&msi,&msix)) { kernel_panic("PCI capability cycle"); }
    config[16] = 5u | (1u << 23) | (1u << 24) | (0x44u << 8);
    config[28] = 17u | (0x40u << 8); config[17] = 1;
    if (pci_message_capabilities(config,&msi,&msix)) { kernel_panic("PCI overlapping MSI bodies"); }
    config[13] = 0xfc; config[63] = 17;
    if (pci_message_capabilities(config,&msi,&msix)) { kernel_panic("PCI truncated MSI-X"); }
    config[13] = 0x41;
    if (pci_message_capabilities(config,&msi,&msix)) { kernel_panic("PCI unaligned capability"); }
    config[13] = 0x40; config[16] = 5u | (0x70u << 8); config[28] = 5;
    if (pci_message_capabilities(config,&msi,&msix)) { kernel_panic("PCI duplicate MSI"); }
    config[1] = 0;
    if (!pci_message_capabilities(config,&msi,&msix) || msi || msix) { kernel_panic("PCI capability status gating"); }
    log_text("PASS: Phase6A PCI MSI capability cycles, alignment, bounds, overlaps and duplicates.\n");
    log_text("PASS: Phase6A PCI 32/64-bit BAR and malformed layout validation.\n");
}

/* Conventional config space only. Reject bad alignment, cycles, duplicate
 * message capabilities and overlapping known bodies, including backward links. */
bool pci_message_capabilities(const uint32_t config[64], uint8_t *msi, uint8_t *msix)
{
    if (!config || !msi || !msix) { return false; }
    *msi = 0; *msix = 0;
    if (!(config[1] & (1u << 20))) { return true; }
    if (((config[3] >> 16) & 127) > 1) { return false; }
    unsigned int at = config[13] & 255;
    uint64_t occupied = 0;
    for (unsigned int count = 0; at && count < 48; ++count) {
        if (at < 0x40 || at > 0xfc || (at & 3)) { return false; }
        uint32_t header = config[at/4]; unsigned int id = header & 255, bytes = 4;
        if (id == 5) {
            if (*msi) { return false; }
            *msi = (uint8_t)at;
            bytes = (header & (1u << 23)) ? 14u : 10u;
            if (header & (1u << 24)) { bytes = (header & (1u << 23)) ? 24u : 20u; }
            if (((header >> 17) & 7) > 5) { return false; }
        } else if (id == 17) {
            if (*msix) { return false; }
            *msix = (uint8_t)at; bytes = 12;
        }
        if (bytes > 256-at) { return false; }
        uint64_t body = ((UINT64_C(1) << ((bytes+3)/4))-1) << (at/4);
        if (occupied & body) { return false; } occupied |= body;
        at = (header >> 8) & 255;
    }
    return !at;
}

bool pci_probe_capabilities(struct pci_device d, uint8_t *msi, uint8_t *msix)
{
    if (!msi || !msix) { return false; } *msi=0; *msix=0;
    uint32_t config[64];
    for (unsigned int i=0;i<64;++i) { if (!pci_config_read32(d,i*4,&config[i])) { return false; } }
    return pci_message_capabilities(config,msi,msix);
}
bool pci_probe_bar_size(struct pci_device d, unsigned int index, struct pci_bar *bar)
{
    if (!bar || index>=((((pci_read(d,12)>>16) & 127)==1) ? 2u : 6u) || ((pci_read(d,12)>>16) & 127)>1) { return false; }
    for (unsigned int i=0;i<index;++i) {
        uint32_t low=pci_read(d,(uint8_t)(16+4*i));
        if (!(low & 1) && ((low>>1)&3)==2 && ++i==index) { return false; }
    }
    uint8_t at=(uint8_t)(16+index*4); uint32_t low=pci_read(d,at);
    if (low==UINT32_MAX || !low) { return false; }
    if (!(low & 1)) { return pci_probe_mmio_bar_size(d,index,bar); }
    irq_state flags=arch_irq_save(); uint16_t command;
    if (!pci_config_read16(d,4,&command) || (command & 4u)) { arch_irq_restore(flags); return false; }
    uint32_t mask=0;
    bool command_disabled=!(command & 3u) || pci_config_write16(d,4,(uint16_t)(command & ~3u));
    bool probe_written=command_disabled && pci_config_write32(d,at,UINT32_MAX);
    if (probe_written) { probe_written=pci_config_read32(d,at,&mask); }
    bool bar_restored=pci_config_write32(d,at,low);
    bool command_restored=!(command & 3u) || pci_config_write16(d,4,command);
    arch_irq_restore(flags);
    if (!probe_written || !bar_restored || !command_restored) { return false; }
    uint32_t size=~(mask & ~3u)+1, base=low & ~3u;
    if (!base || !size || (size & (size-1)) || (base & (size-1)) || base>UINT32_MAX-(size-1)) { return false; }
    *bar=(struct pci_bar){.base=base,.size=size,.assigned=true,.size_known=true,.io=true}; return true;
}

bool pci_find_capability(struct pci_device d, uint8_t id, uint8_t *location)
{
    uint8_t msi,msix;
    if (!location || !pci_probe_capabilities(d,&msi,&msix)) { return false; }
    *location=0;
    if (!(pci_read(d,4) & (1u<<20))) { return true; }
    unsigned int at=pci_read(d,0x34)&255;
    for (unsigned int n=0;at && n<48;++n) {
        uint32_t header=pci_read(d,(uint8_t)at);
        if ((header & 255)==id) { *location=(uint8_t)at; return true; }
        at=(header>>8)&255;
    }
    return !at;
}

bool pci_bar_region(const struct pci_bar *bar,unsigned int bir,uint64_t offset,uint64_t bytes,uint64_t *physical)
{
    if (!bar || !physical || bir>=6 || bar->io || !bar->assigned || !bar->size_known ||
        !bar->base || !bytes || !bar->size || bar->size>UINT64_MAX-bar->base ||
        offset>bar->size || bytes>bar->size-offset) { return false; }
    *physical=bar->base+offset; return true;
}



