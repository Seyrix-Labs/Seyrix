#include <seyrix/pci.h>
#include <seyrix/boot_checkpoint.h>
void boot_checkpoint(enum boot_stage stage, enum boot_event event) { (void)stage; (void)event; }
#include <seyrix/pci_mapping.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/lapic.h>
#include <seyrix/pmm.h>
static uint32_t config[2][64];
__attribute__((aligned(4096))) static uint32_t tables[2][2048];
static unsigned int mapped_pages, calls[2], bar_writes;
static unsigned int config_writes, passive_count;
static struct pci_device passive_devices[2];
static bool map_failure, enable_failure;
static bool fail_config_write, fail_write_applies, fail_write_success_no_effect;
static unsigned int fail_write_offset, fail_write_width;
static uint32_t fail_write_value;
static uint32_t sizing_low_mask=0xffffe000, sizing_high_mask=UINT32_MAX;
struct slot { const void *owner; irq_handler handler; void *context; bool masked, published, reserved; };
static struct slot slots[256];
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state flags) { (void)flags; }
bool irq_in_dispatch(void) { return false; }
uint64_t pmm_free_count(void) { return 4096; }
bool lapic_init(void) { return true; }
uint32_t lapic_msi_address(void) { return 0xfee00000; }
void log_text(const char *s) { (void)s; }
void log_hex(const char *s,uint64_t v) { (void)s; (void)v; }
_Noreturn void kernel_panic(const char *s) { (void)s; __builtin_trap(); }
void __chkstk(void) { }
const struct acpi_platform *acpi_get_platform(void) { return 0; }
enum pci_backend pci_config_backend(struct pci_device d) { (void)d; return PCI_CONFIG_LEGACY; }
static bool access(struct pci_device d,unsigned int offset,unsigned int width,uint32_t *value,bool write)
{
    if (d.device>=2 || offset>=256 || width>256-offset || (offset & (width-1))) { return false; }
    if (write) {
        ++config_writes;
        if (width==4 && offset>=16 && offset<40) { ++bar_writes; }
    }
    if (write && enable_failure && d.device==0 && offset==0x42 && (*value & 0x8000)) { return false; }
    bool injected = write && fail_config_write && offset == fail_write_offset &&
                    width == fail_write_width && *value == fail_write_value;
    if (injected) { fail_config_write = false; }
    if (injected && fail_write_success_no_effect) {
        fail_write_success_no_effect = false;
        return true;
    }
    if (injected && !fail_write_applies) { return false; }
    if (write && width==4 && offset==16 && *value==UINT32_MAX) {
        config[d.device][4]=sizing_low_mask;
        return !injected;
    }
    if (write && width==4 && offset==20 && *value==UINT32_MAX) {
        config[d.device][5]=sizing_high_mask;
        return !injected;
    }
    uint8_t *bytes=(uint8_t *)config[d.device];
    if (write) { for (unsigned int i=0;i<width;++i) { bytes[offset+i]=(uint8_t)(*value>>(i*8)); } }
    else { *value=0; for (unsigned int i=0;i<width;++i) { *value|=(uint32_t)bytes[offset+i]<<(i*8); } }
    return !injected;
}
#define READ(bits) bool pci_config_read##bits(struct pci_device d,unsigned int o,uint##bits##_t *v) { uint32_t x; if (!v || !access(d,o,bits/8,&x,false)) { return false; } *v=(uint##bits##_t)x; return true; }
#define WRITE(bits) bool pci_config_write##bits(struct pci_device d,unsigned int o,uint##bits##_t v) { uint32_t x=v; return access(d,o,bits/8,&x,true); }
READ(8)
READ(16)
READ(32)
WRITE(8)
WRITE(16)
WRITE(32)
uint32_t pci_read(struct pci_device d,uint8_t o) { uint32_t value=UINT32_MAX; (void)pci_config_read32(d,o,&value); return value; }
void pci_write(struct pci_device d,uint8_t o,uint32_t v) { (void)pci_config_write32(d,o,v); }
bool pci_map_bar(struct pci_device d,unsigned int index,const struct pci_bar *bar,uint64_t offset,uint64_t length,uint64_t va,struct pci_mapping *m)
{
    (void)bar;
    if (map_failure || d.device>=2 || index || offset>8192 || length>8192-offset) { return false; }
    uint64_t pages=((offset & 4095)+length+4095)/4096;
    *m=(struct pci_mapping){.base=va,.length=length,.pages=pages,.active=true,
        .pointer=(volatile uint8_t *)tables[d.device]+offset};
    mapped_pages+=(unsigned int)pages; return true;
}
bool pci_unmap_bar(struct pci_mapping *m)
{
    if (!m->active) { return false; } mapped_pages-=(unsigned int)m->pages;
    m->active=false; m->pages=0; m->pointer=0; return true;
}
bool irq_allocate_message(const void *owner,irq_handler handler,void *context,unsigned int *vector)
{
    for (unsigned int i=0x50;i<=0xef;++i) {
        if (i==0x80 || slots[i].reserved) { continue; }
        slots[i]=(struct slot){.owner=owner,.handler=handler,.context=context,.masked=true,.reserved=true};
        *vector=i; return true;
    }
    return false;
}
bool irq_set_mask(unsigned int v,const void *owner,bool masked)
{
    if (v>=256 || slots[v].owner!=owner) { return false; }
    slots[v].masked=masked; if (!masked) { slots[v].published=true; } return true;
}
bool irq_release_vector(unsigned int v,const void *owner)
{
    if (v>=256 || slots[v].owner!=owner || slots[v].published || !slots[v].masked) { return false; }
    slots[v]=(struct slot){0}; return true;
}
bool irq_remove(unsigned int v,const void *owner)
{
    if (v>=256 || slots[v].owner!=owner) { return false; }
    slots[v].owner=0; slots[v].handler=0; slots[v].context=0; slots[v].masked=true; return true;
}
bool irq_register(unsigned int line,const void *owner,irq_handler handler,void *context)
{ (void)line; (void)owner; (void)handler; (void)context; return false; }
bool irq_is_masked(unsigned int line) { (void)line; return true; }
static void handler(void *context) { ++*(unsigned int *)context; }
static void invoke(unsigned int v)
{ if (!slots[v].masked && slots[v].handler) { slots[v].handler(slots[v].context); } }
#define CHECK(value) do { if (!(value)) { return __LINE__; } } while (0)
static bool passive_visit(struct pci_device device,uint32_t class_code,void *context)
{
    (void)class_code; (void)context;
    if (passive_count>=2) { return false; }
    passive_devices[passive_count++]=device;
    return true;
}
__declspec(dllexport) int validate_pci(void)
{
    for (unsigned int i=0;i<2;++i) {
        config[i][0]=0x12345678; config[i][1]=(1u<<20)|3;
        config[i][4]=0x100000+i*0x100000;
        config[i][13]=0x40; config[i][16]=17u|(1u<<16); /* two entries */
        config[i][17]=0xff8; config[i][18]=0x1f00;
    }
    struct pci_device da={.device=0},db={.device=1}; struct pci_irq *a,*b,*failed;
    config_writes=0; passive_count=0;
    pci_enumerate(passive_visit,0);
    CHECK(passive_count==2 && config_writes==0);
    CHECK(passive_devices[0].bars[0].assigned && passive_devices[0].bars[0].base==0x100000);
    CHECK(!passive_devices[0].bars[0].size_known && passive_devices[0].bars[0].size==0);
    CHECK(passive_devices[1].bars[0].assigned && !passive_devices[1].bars[0].size_known);
    config[0][13]=0x41; config_writes=0; passive_count=0;
    pci_enumerate(passive_visit,0);
    CHECK(passive_count==2 && !passive_devices[0].capabilities_valid && config_writes==0);
    config[0][13]=0x40;
    config[0][1]|=4; config_writes=0;
    struct pci_bar sized;
    CHECK(!pci_probe_bar_size(passive_devices[0],0,&sized) && config_writes==0);
    config[0][1]&=~4u;
    config_writes=0;
    CHECK(pci_probe_bar_size(passive_devices[0],0,&sized));
    CHECK(sized.assigned && sized.size_known && sized.base==0x100000 && sized.size==0x2000);
    CHECK(config_writes>0 && config[0][4]==0x100000 && (config[0][1]&0xffff)==3);

    /* A write reporting success does not prove decode was disabled. The BAR
     * must remain untouched when readback shows that decode is still active. */
    unsigned int bar_writes_before=bar_writes;
    fail_config_write=true; fail_write_applies=false; fail_write_success_no_effect=true;
    fail_write_offset=4; fail_write_width=2; fail_write_value=0;
    CHECK(!pci_probe_bar_size(passive_devices[1],0,&sized));
    CHECK(!pci_resource_probe_quarantined(passive_devices[1]));
    CHECK(bar_writes==bar_writes_before && config[1][4]==0x200000 &&
          (config[1][1]&0xffff)==3);

    /* A failed disable that took effect is restored and verified; the probe
     * itself fails, but later use remains available because state is known. */
    fail_config_write=true; fail_write_applies=true; fail_write_success_no_effect=false;
    fail_write_offset=4; fail_write_width=2; fail_write_value=0;
    CHECK(!pci_probe_bar_size(passive_devices[1],0,&sized));
    CHECK(!pci_resource_probe_quarantined(passive_devices[1]));
    CHECK(config[1][4]==0x200000 && (config[1][1]&0xffff)==3);
    CHECK(pci_probe_bar_size(passive_devices[1],0,&sized));

    /* An injected probe-write error is recoverable when both BAR and command
     * readbacks prove that the original configuration was restored. */
    fail_config_write=true; fail_write_applies=true;
    fail_write_offset=16; fail_write_width=4; fail_write_value=UINT32_MAX;
    CHECK(!pci_probe_bar_size(passive_devices[1],0,&sized));
    CHECK(!pci_resource_probe_quarantined(passive_devices[1]));
    CHECK(config[1][4]==0x200000 && (config[1][1]&0xffff)==3);

    /* If the all-ones BAR write reports success but is silently ignored, the
     * assigned base must not be decoded as a size mask (0xffff0000 would
     * otherwise look like a plausible 64 KiB BAR). */
    config[1][4]=0xffff0000;
    bar_writes_before=bar_writes;
    fail_config_write=true; fail_write_applies=false; fail_write_success_no_effect=true;
    fail_write_offset=16; fail_write_width=4; fail_write_value=UINT32_MAX;
    CHECK(!pci_probe_bar_size(passive_devices[1],0,&sized));
    CHECK(!pci_resource_probe_quarantined(passive_devices[1]));
    CHECK(bar_writes==bar_writes_before+2 && config[1][4]==0xffff0000 &&
          (config[1][1]&0xffff)==3);
    config[1][4]=0x200000;

    /* I/O BAR sizing stays in the active path and the MMIO-only entry point
     * rejects it without issuing a sizing write. */
    config[1][4]=0x2001; sizing_low_mask=0xffffe000;
    unsigned int io_probe_writes=config_writes;
    CHECK(pci_probe_bar_size(passive_devices[1],0,&sized));
    CHECK(sized.io && sized.base==0x2000 && sized.size==0x2000);
    io_probe_writes=config_writes;
    CHECK(!pci_probe_mmio_bar_size(passive_devices[1],0,&sized));
    CHECK(config_writes==io_probe_writes);
    config[1][4]=0x200000;

    /* 64-bit MMIO probes restore both halves and decode size from the mask,
     * never from the assigned base. */
    config[1][4]=0x200004; config[1][5]=0;
    sizing_low_mask=0xffffe004; sizing_high_mask=UINT32_MAX;
    CHECK(pci_probe_bar_size(passive_devices[1],0,&sized));
    CHECK(sized.wide && sized.base==0x200000 && sized.size==0x2000);
    CHECK(config[1][4]==0x200004 && config[1][5]==0);
    config[1][4]=0x200000; config[1][5]=0;
    sizing_low_mask=0xffffe000; sizing_high_mask=UINT32_MAX;

    config[0][9]=4; /* A malformed 64-bit BAR in the final slot has no upper half. */
    config_writes=0; passive_count=0;
    pci_enumerate(passive_visit,0);
    CHECK(passive_count==2 && config_writes==0);
    CHECK(passive_devices[0].bars[5].wide && !passive_devices[0].bars[5].assigned &&
          !passive_devices[0].bars[5].size_known);
    config[0][9]=0;
    passive_count=0; pci_enumerate(passive_visit,0);

    config_writes=0;
    CHECK(pci_request_interrupt(da,handler,&calls[0],PCI_IRQ_MSIX,&a));
    CHECK(pci_request_interrupt(db,handler,&calls[1],PCI_IRQ_MSIX,&b));
    CHECK(mapped_pages==4); /* each actual programmed table crosses a page */
    unsigned int va=pci_interrupt_vector(a),vb=pci_interrupt_vector(b); CHECK(va!=vb);
    CHECK(tables[0][0xff8/4]==0xfee00000 && tables[0][0xff8/4+2]==va);
    CHECK(tables[1][0xff8/4+2]==vb && (tables[0][0xff8/4+3]&1) && (tables[0][0xff8/4+7]&1));
    CHECK(pci_interrupt_enable(a) && pci_interrupt_enable(b));
    CHECK(!(tables[0][0xff8/4+3]&1) && (tables[0][0xff8/4+7]&1));
    invoke(va); CHECK(calls[0]==1 && !calls[1]); invoke(vb); CHECK(calls[1]==1);
    CHECK(pci_release_interrupt(a) && !pci_release_interrupt(a) && mapped_pages==2);
    invoke(va); CHECK(calls[0]==1); invoke(vb); CHECK(calls[1]==2);
    CHECK((tables[0][0xff8/4+3]&1) && !(config[0][16] & (1u<<31)) && (config[0][16] & (1u<<30)));
    map_failure=true; CHECK(!pci_request_interrupt(da,handler,&calls[0],PCI_IRQ_MSIX,&failed) && !failed && mapped_pages==2);
    map_failure=false; enable_failure=true;
    CHECK(!pci_request_interrupt(da,handler,&calls[0],PCI_IRQ_MSIX,&failed) && !failed && mapped_pages==2);
    CHECK(!slots[0x52].reserved && (tables[0][0xff8/4+3]&1));
    CHECK(!(config[0][16] & (1u<<31)) && (config[0][16] & (1u<<30)));
    invoke(vb); CHECK(calls[1]==3 && calls[0]==1);
    CHECK(pci_release_interrupt(b) && !mapped_pages);
    struct pci_irq_accounting stats; pci_interrupt_accounting(&stats);
    CHECK(!stats.live && !stats.table_pages && stats.quarantined==2 && stats.released==2 && !stats.architecture_frames);
    enable_failure=false; CHECK(pci_request_interrupt(da,handler,&calls[0],PCI_IRQ_MSIX,&a));
    CHECK(pci_interrupt_vector(a)==0x52 && pci_release_interrupt(a) && !mapped_pages);

    /* If BAR restoration cannot be proven, decoders remain disabled and that
     * function is permanently quarantined from later probes. */
    fail_config_write=true; fail_write_applies=false;
    fail_write_offset=16; fail_write_width=4; fail_write_value=0x100000;
    CHECK(!pci_probe_bar_size(passive_devices[0],0,&sized));
    CHECK(pci_resource_probe_quarantined(passive_devices[0]));
    CHECK(config[0][4]==0xffffe000 && !(config[0][1]&3));
    unsigned int writes_after_quarantine=config_writes;
    CHECK(!pci_probe_bar_size(passive_devices[0],0,&sized));
    CHECK(config_writes==writes_after_quarantine);

    /* A failed command restore is independently quarantined even after BAR
     * readback succeeds. */
    fail_config_write=true; fail_write_applies=false;
    fail_write_offset=4; fail_write_width=2; fail_write_value=config[1][1]&0xffff;
    CHECK((fail_write_value&3)!=0);
    CHECK(!pci_probe_bar_size(passive_devices[1],0,&sized));
    CHECK(pci_resource_probe_quarantined(passive_devices[1]));
    CHECK(config[1][4]==0x200000 && !(config[1][1]&3));
    return 0;
}

/* Phase6B2 host suite never requests INTx. Firmware and IOAPIC are unavailable
 * in this isolated message-IRQ fixture; modern routing is tested separately. */
#include <seyrix/pci_routing.h>
#include <seyrix/ioapic.h>
bool pci_resolve_intx(struct pci_device d,uint8_t p,struct pci_intx_route *r) { (void)d; (void)p; (void)r; return false; }
const char *acpi_routing_path(uint16_t n) { (void)n; return "?"; }
bool ioapic_init(void) { return false; }
bool ioapic_request(uint32_t g,bool l,bool t,const void *o,irq_handler h,void *c,unsigned int *v) { (void)g;(void)l;(void)t;(void)o;(void)h;(void)c;(void)v;return false; }
bool ioapic_request_shared(uint32_t g,bool l,bool t,const void *o,irq_claim_handler h,void *c,unsigned int *v) { (void)g;(void)l;(void)t;(void)o;(void)h;(void)c;(void)v;return false; }
bool ioapic_shared_mask(uint32_t g,const void *o,bool m) { (void)g;(void)o;(void)m;return false; }
bool ioapic_set_mask(uint32_t g,const void *o,bool m) { (void)g;(void)o;(void)m;return false; }
bool ioapic_shared_release(uint32_t g,const void *o) { (void)g;(void)o;return false; }
bool ioapic_release(uint32_t g,const void *o) { (void)g;(void)o;return false; }
bool ioapic_shared_accounting(uint32_t g,struct ioapic_shared_stats *s) { (void)g;(void)s;return false; }
const struct ioapic_info *ioapic_get_info(unsigned int *n) { *n=0;return 0; }
bool ioapic_find_gsi(const struct ioapic_info *i,unsigned int n,uint32_t g,unsigned int *c,unsigned int *e) { (void)i;(void)n;(void)g;(void)c;(void)e;return false; }
unsigned int acpi_pci_roots(const struct acpi_pci_root **out) { if (out) { *out=0; } return 0; }
