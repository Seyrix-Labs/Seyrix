#include <seyrix/pci.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>
#include <seyrix/sync.h>
static struct pci_device devices[2];
static unsigned int found, compared, multifunction, bridges;
static unsigned int calls[2];
static void require_here(bool value,unsigned int line)
{ if (!value) { log_hex("Phase6B2 failed source line: ",line); kernel_panic("Phase6B2 assertion"); } }
#define require(value) require_here((value),__LINE__)
static void handler(void *context) { ++*(unsigned int *)context; }
static void inject(unsigned int v)
{
    struct exception_frame frame={0}; frame.vector=v; irq_dispatch(&frame);
}
static bool inspect(struct pci_device d,uint32_t cls,void *context)
{
    (void)context; uint32_t a,b; uint8_t byte; uint16_t word;
    require(pci_config_read8(d,0,&byte) && byte==(uint8_t)d.vendor_id);
    require(pci_config_read16(d,0,&word) && word==d.vendor_id);
    require(pci_config_read32(d,0,&a) && a==((uint32_t)d.device_id<<16|d.vendor_id));
    if (!d.segment) {
        for (unsigned int at=0;at<256;at+=4) {
            require(pci_config_read32(d,at,&a) && pci_legacy_read32(d,at,&b) && a==b);
        }
        ++compared;
    }
    if ((d.header_type & 127)==1) { ++bridges; }
    if (d.header_type & 128) { ++multifunction; }
    /* Passive enumeration must stay read-only. Config writes are exercised by
     * the separate active IRQ and BAR initialization fixtures below. */
    uint8_t msi,msix; require(pci_probe_capabilities(d,&msi,&msix));
    require(msi==d.msi_cap && msix==d.msix_cap);
    if (cls==0x0c0330 && found<2) { devices[found++]=d; }
    return true;
}
#if SEYRIX_PHASE6B2
static uint32_t fixture[64], masks[6];
static bool fixture_active, reject_enable, reject_disable;
bool pci_fixture_access(unsigned int offset,unsigned int width,uint32_t *value,bool write)
{
    if (!fixture_active || offset>=256 || width>256-offset) { return false; }
    if (write && reject_disable && offset==0x42 && !(*value & 1)) { return false; }
    if (write && reject_enable && offset==devices[0].msix_cap+2u && (*value & 0x8000)) { return false; }
    if (write && width==4 && offset>=16 && offset<40 && *value==UINT32_MAX) {
        fixture[offset/4]=masks[(offset-16)/4]; return true;
    }
    uint8_t *bytes=(uint8_t *)fixture;
    if (write) { for (unsigned int i=0;i<width;++i) { bytes[offset+i]=(uint8_t)(*value>>(8*i)); } }
    else { *value=0; for (unsigned int i=0;i<width;++i) { *value|=(uint32_t)bytes[offset+i]<<(8*i); } }
    return true;
}
static struct pci_device fixture_reset(void)
{
    for (unsigned int i=0;i<64;++i) { fixture[i]=pci_read(devices[0],(uint8_t)(i*4)); }
    for (unsigned int i=0;i<6;++i) { masks[i]=0; }
    for (unsigned int i=0;i<6;++i) {
        struct pci_bar bar;
        if (pci_probe_bar_size(devices[0],i,&bar)) {
            uint64_t mask=~(bar.size-1); masks[i]=(uint32_t)mask|(fixture[4+i]&15);
            if (bar.wide) { masks[i+1]=(uint32_t)(mask>>32); ++i; }
        }
    }
    fixture_active=true; reject_enable=false; reject_disable=false;
    struct pci_device d=devices[0]; d.segment=0xfffe; return d;
}
static void rejected(struct pci_device d,unsigned int mode)
{
    struct pci_irq *h=0; struct pci_irq_accounting before,after;
    pci_interrupt_accounting(&before); uint64_t pmm=pmm_free_count();
    require(!pci_request_interrupt(d,handler,&calls[0],mode,&h) && !h);
    pci_interrupt_accounting(&after);
    require(after.live==before.live && after.table_pages==before.table_pages &&
        pmm-pmm_free_count()==after.architecture_frames-before.architecture_frames);
}
static void interrupt_fixtures(void)
{
    struct pci_device d=fixture_reset(); struct pci_bar bar; require(pci_probe_bar_size(d,0,&bar));
    fixture[9]=4; require(!pci_probe_bar_size(d,5,&bar));
    d=fixture_reset(); uint8_t at=d.msix_cap; require(at);
    fixture[(at+4)/4]=(uint32_t)devices[0].bars[0].base; /* far beyond BAR length */
    rejected(d,PCI_IRQ_MSIX);
    d=fixture_reset(); fixture[(at+8)/4]=UINT32_C(0xfffffff8); rejected(d,PCI_IRQ_MSIX);
    d=fixture_reset(); fixture[(at+4)/4]=6; rejected(d,PCI_IRQ_MSIX);
    d=fixture_reset(); fixture[at/4]|=0x7ffu<<16;
    fixture[(at+4)/4]=(uint32_t)(bar.size-16); rejected(d,PCI_IRQ_MSIX);
    d=fixture_reset(); reject_enable=true;
    unsigned int expected; static const char owner;
    require(irq_allocate_message(&owner,handler,&calls[0],&expected) && irq_release_vector(expected,&owner));
    rejected(d,PCI_IRQ_MSIX);
    require(!(fixture[at/4] & (1u<<31)) && (fixture[at/4] & (1u<<30)));
    unsigned int next; require(irq_allocate_message(&owner,handler,&calls[0],&next) && next==expected && irq_release_vector(next,&owner));
    for (unsigned int layout=0;layout<4;++layout) {
        d=fixture_reset(); fixture[13]=0x40; fixture[16]=5u|((layout&1) ? 1u<<23 : 0)|((layout&2) ? 1u<<24 : 0);
        struct pci_irq *h; require(pci_request_interrupt(d,handler,&calls[0],PCI_IRQ_MSI,&h));
        require(pci_interrupt_enable(h) && !pci_interrupt_enable(h));
        require((fixture[16] & (1u<<16)) && !(fixture[16] & (7u<<20)));
        if (layout&2) { require(!(fixture[(layout&1) ? 20 : 19] & 1)); }
        require(pci_release_interrupt(h) && !(fixture[16] & (1u<<16)));
    }
    d=fixture_reset(); fixture[13]=0x40; fixture[16]=5;
    struct pci_irq *retry;
    require(pci_request_interrupt(d,handler,&calls[0],PCI_IRQ_MSI,&retry) && pci_interrupt_enable(retry));
    unsigned int retry_vector=pci_interrupt_vector(retry); reject_disable=true;
    require(!pci_release_interrupt(retry) && !pci_interrupt_enable(retry));
    inject(retry_vector); require(!calls[0]);
    reject_disable=false; require(pci_release_interrupt(retry));
    d=fixture_reset(); fixture[13]=0xfc; fixture[63]=5; rejected(d,PCI_IRQ_MSI);
    d=fixture_reset(); fixture[13]=0x40; fixture[16]=5u|(6u<<17); rejected(d,PCI_IRQ_MSI);
    d=fixture_reset(); fixture[13]=0xf0; fixture[60]=5u|(1u<<23)|(1u<<24); rejected(d,PCI_IRQ_MSI);
    fixture_active=false;
    unsigned int list[160],count=0,vector; static const char pool_owner;
    while (irq_allocate_vector(&pool_owner,handler,&calls[0],&vector)) {
        require(count<160); list[count++]=vector;
    }
    require(count && count<159); rejected(devices[0],PCI_IRQ_MSIX);
    for (unsigned int i=0;i<count;++i) { require(irq_release_vector(list[i],&pool_owner)); }
    struct pci_mapping mapping={0}; uint64_t before=pmm_free_count();
    struct pci_bar unknown=devices[0].bars[0];
    require(unknown.assigned && !unknown.size_known && !unknown.size);
    struct pci_mapping rejected_mapping={0};
    require(!pci_map_bar(devices[0],0,&unknown,0,4096,UINT64_C(0xffffffffad010000),&rejected_mapping));
    struct pci_bar map_bar; require(pci_probe_bar_size(devices[0],0,&map_bar));
    require(pci_map_bar(devices[0],0,&map_bar,4092,32,UINT64_C(0xffffffffad010000),&mapping));
    require(mapping.pages==2 && pci_bar_mapping_pages()==2);
    struct pci_mapping borrowed={0};
    require(pci_map_bar(devices[0],0,&map_bar,4092,32,UINT64_C(0xffffffffad020000),&borrowed));
    require(borrowed.active && borrowed.borrowed && !borrowed.pages && borrowed.pointer==mapping.pointer);
    struct pci_mapping stale_borrow=borrowed;
    require(!pci_unmap_bar(&mapping) && pci_bar_mapping_pages()==2);
    struct pci_device other_device=devices[0]; ++other_device.device;
    require(!pci_map_bar(other_device,0,&map_bar,4092,32,UINT64_C(0xffffffffad030000),&rejected_mapping));
    require(!pci_map_bar(devices[0],0,&map_bar,map_bar.size-8,16,UINT64_C(0xffffffffad030000),&rejected_mapping));
    if (map_bar.size>=UINT64_C(0x3000)) {
        require(!pci_map_bar(devices[0],0,&map_bar,8192,4096,UINT64_C(0xffffffffad010000),&rejected_mapping));
    }
    struct page_mapping page;
    require(vmm_query_page(mapping.base,&page) && !page.user && !page.executable && page.writable);
    require(vmm_query_page(mapping.base+4096,&page) && !page.user && !page.executable);
    require(pci_unmap_bar(&borrowed) && !pci_unmap_bar(&stale_borrow) && pci_bar_mapping_pages()==2);
    require(pci_unmap_bar(&mapping) && !pci_unmap_bar(&mapping) && !pci_bar_mapping_pages());
    require(pci_map_bar(devices[0],0,&map_bar,4092,32,UINT64_C(0xffffffffad010000),&mapping));
    require(pci_unmap_bar(&mapping) && !pci_bar_mapping_pages());
    require(pmm_free_count()==before);
    log_text("PASS: Phase6B2 MSI layouts/masks/MSI-X invalid regions/BIR/count/function-mask rollback/vector recovery.\n");
}
#else
static void interrupt_fixtures(void) { }
#endif
static void fixtures(void)
{
    struct acpi_ecam r={.base=0x80000000,.segment=7,.first_bus=32,.last_bus=33};
    struct pci_device d={.segment=7,.bus=33,.device=31,.function=7}; uint64_t p;
    require(pci_ecam_address(&r,d,4092,4,&p) && p==UINT64_C(0x821ffffc));
    require(!pci_ecam_address(&r,d,4096,1,&p) && !pci_ecam_address(&r,d,1,2,&p) && !pci_ecam_address(&r,d,0,3,&p));
    require(!pci_ecam_address(&r,d,4095,2,&p)); d.device=32; require(!pci_ecam_address(&r,d,0,4,&p));
    d.device=31; d.function=8; require(!pci_ecam_address(&r,d,0,4,&p)); d.function=7;
    d.bus=31; require(!pci_ecam_address(&r,d,0,4,&p)); d.bus=33;
    r.first_bus=34; require(!pci_ecam_address(&r,d,0,4,&p)); r.first_bus=32;
    r.base=UINT64_MAX-0xfffff; require(!pci_ecam_address(&r,d,0,4,&p));
    d.segment=0xffff; require(pci_config_backend(d)==PCI_CONFIG_NONE && !pci_config_read32(d,0,(uint32_t *)&p));
    struct pci_bar bar={.base=0x100000,.size=0x10000,.assigned=true,.size_known=true};
    require(pci_bar_region(&bar,0,4092,32,&p) && p==0x100ffc); /* page crossing */
    require(!pci_bar_region(&bar,6,0,16,&p));
    require(!pci_bar_region(&bar,0,65528,16,&p));
    bar.base=UINT64_MAX-4095; require(!pci_bar_region(&bar,0,0,16,&p));
    uint32_t config[64]={0}; uint8_t msi,msix;
    config[1]=1u<<20; config[13]=0x40; config[16]=1u|(0x44u<<8); config[17]=1u|(0x40u<<8);
    require(!pci_message_capabilities(config,&msi,&msix));
    config[16]=1u|(0x43u<<8); require(!pci_message_capabilities(config,&msi,&msix));
    config[16]=1u|(0x3cu<<8); require(!pci_message_capabilities(config,&msi,&msix));
    config[16]=1; require(pci_message_capabilities(config,&msi,&msix));
    config[13]=0xfc; config[63]=5; require(!pci_message_capabilities(config,&msi,&msix));
    config[13]=0xec; config[59]=5u|(1u<<24); require(pci_message_capabilities(config,&msi,&msix));
    config[59]|=1u<<23; require(!pci_message_capabilities(config,&msi,&msix));
    config[13]=0x40; config[16]=5u|(6u<<17); require(!pci_message_capabilities(config,&msi,&msix));
    for (unsigned int i=16;i<64;++i) { config[i]=1u|((i<63 ? (i+1)*4u : 0u)<<8); }
    config[13]=0x40;
    require(pci_message_capabilities(config,&msi,&msix));
    config[63]=1u|(0x40u<<8); require(!pci_message_capabilities(config,&msi,&msix));
    log_text("PASS: Phase6B2 ECAM/capability/BAR negative fixtures.\n");
}
void phase6b2_self_test(void)
{
    pci_self_test(); fixtures(); uint64_t baseline=pmm_free_count();
    pci_enumerate(inspect,0); require(found==2 && compared && multifunction);
#if SEYRIX_PCI_LEGACY
    require(devices[0].backend==PCI_CONFIG_LEGACY && devices[1].backend==PCI_CONFIG_LEGACY);
#else
    const struct acpi_platform *platform=acpi_get_platform();
    require(platform && platform->has_mcfg && devices[0].backend==PCI_CONFIG_ECAM && devices[1].backend==PCI_CONFIG_ECAM);
    struct page_mapping config_page; uint32_t extended;
    require(vmm_query_page(UINT64_C(0xffffffffac000000),&config_page) && !config_page.user && !config_page.executable);
    require(vmm_query_page(UINT64_C(0xffffffffac1ff000),&config_page) && !config_page.user && !config_page.executable);
    require(pci_config_read32(devices[0],4092,&extended) && !pci_config_read32(devices[0],4096,&extended));
#endif
    require(pmm_free_count()==baseline);
    for (unsigned int i=0;i<2;++i) { pci_command(devices[i],(uint16_t)(pci_read(devices[i],4)&~4u)); }
    log_text("PASS: Phase6B2 config widths/writes/legacy comparison/BAR/capabilities/multifunction/xHCI.\n");
    for (unsigned int mode=PCI_IRQ_MSI;mode<=PCI_IRQ_MSIX;mode*=2) {
        struct pci_irq *a=0,*b=0,*duplicate=0;
        require(pci_request_interrupt(devices[0],handler,&calls[0],mode,&a));
        require(pci_request_interrupt(devices[1],handler,&calls[1],mode,&b));
        require(pci_interrupt_mode(a)==mode && pci_interrupt_mode(b)==mode);
        unsigned int va=pci_interrupt_vector(a),vb=pci_interrupt_vector(b); require(va!=vb);
        require(!pci_request_interrupt(devices[0],handler,&calls[1],mode,&duplicate) && !duplicate);
        require(pci_interrupt_enable(a) && pci_interrupt_enable(b) && !pci_interrupt_enable(a));
        inject(va); require(calls[0]==1 && !calls[1]); inject(vb); require(calls[1]==1 && calls[0]==1);
        require(pci_release_interrupt(a) && !pci_release_interrupt(a));
        inject(va); require(calls[0]==1); inject(vb); require(calls[1]==2);
        require(pci_release_interrupt(b)); calls[0]=calls[1]=0;
        struct pci_irq_accounting stats; pci_interrupt_accounting(&stats);
        require(!stats.live && !stats.table_pages);
        log_hex("Phase6B2 quarantined vectors: ",stats.quarantined);
    }
    uint64_t warm=pmm_free_count();
    struct pci_irq *unpublished;
    require(pci_request_interrupt(devices[0],handler,&calls[0],PCI_IRQ_MSI,&unpublished));
    unsigned int vector=pci_interrupt_vector(unpublished); require(pci_release_interrupt(unpublished));
    require(pci_request_interrupt(devices[1],handler,&calls[1],PCI_IRQ_MSI,&unpublished));
    require(pci_interrupt_vector(unpublished)==vector && pci_release_interrupt(unpublished));
    require(pmm_free_count()==warm);
    struct pci_irq_accounting final; pci_interrupt_accounting(&final);
    require(!final.live && !final.table_pages && baseline-pmm_free_count()==final.architecture_frames);
    log_hex("Phase6B2 architecture page-table frames: ",final.architecture_frames);
    log_text("PASS: Phase6B2 dual IRQ dispatch/ownership/release/quarantine/MSI/MSI-X.\n");
    interrupt_fixtures();
    unsigned int allocations=0;
    while (pci_request_interrupt(devices[0],handler,&calls[0],PCI_IRQ_MSI,&unpublished)) {
        require(++allocations<=32 && pci_release_interrupt(unpublished));
    }
    require(!unpublished);
    pci_interrupt_accounting(&final);
    require(final.released==32);
    require(!final.live && !final.table_pages && baseline-pmm_free_count()==final.architecture_frames);
    log_hex("Phase6B2 PMM baseline: ",baseline); log_hex("Phase6B2 PMM final: ",pmm_free_count());
    log_hex("Phase6B2 config pages: ",pci_config_mapping_count());
    log_hex("Phase6B2 bridges: ",bridges);
    log_hex("Phase6B2 released IRQ handles: ",final.released);
    log_hex("Phase6B2 quarantined vectors final: ",final.quarantined);
    log_hex("Phase6B2 live BAR pages final: ",pci_bar_mapping_pages());
    log_text("PASS: Phase6B2 complete runtime tests.\n");
}












