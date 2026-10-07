#include <seyrix/ioapic.h>
#include <seyrix/boot.h>
#include <seyrix/lapic.h>
#include <seyrix/sync.h>
#include <seyrix/vmm.h>
static uint32_t regs[256];
static unsigned int eois, diagnostics, calls[8], owners[9];
static bool pending[8], mutate_failed, corrupt;
static unsigned int attempted_vector;
struct boot_info boot_info;
static struct acpi_platform platform={.has_madt=true,.lapic_address=0xfee00000,.ioapic_count=1,.ioapics={{0xfec00000,0,0}}};
const struct acpi_platform *acpi_get_platform(void) { return &platform; }
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state state) { (void)state; }
bool arch_irq_enabled(void) { return false; }
bool lapic_init(void) { return true; }
uint32_t lapic_id(void) { return 3; }
bool lapic_vector_pending(unsigned int vector) { (void)vector; return false; }
void lapic_eoi(void) { ++eois; }
uint32_t ioapic_host_read(unsigned int chip,unsigned int reg) { (void)chip; return regs[reg] ^ ((corrupt && reg==0x10+20*2 && (regs[reg]&255)>=0x50) ? (1u<<13) : 0); }
void ioapic_host_write(unsigned int chip,unsigned int reg,uint32_t value) { (void)chip; regs[reg]=value; if (reg==0x10+20*2 && (value & 255)>=0x50) { attempted_vector=value & 255; } }
bool vmm_map_device_page(uint64_t v,uint64_t p) { (void)v;(void)p; return true; }
bool vmm_unmap_page(uint64_t v) { (void)v; return true; }
void log_hex(const char *s,uint64_t value) { (void)s;(void)value; ++diagnostics; }
void log_text(const char *s) { (void)s; }
_Noreturn void kernel_panic(const char *s) { (void)s; __builtin_trap(); }
void __chkstk(void) { }
static int line(uint64_t v) { return v>=32 && v<48 ? (int)v-32 : -1; }
static bool mask(unsigned int l,bool m) { (void)l;(void)m; return true; }
static bool masked(unsigned int l) { (void)l; return true; }
static bool begin(unsigned int l) { (void)l; return true; }
static void end(unsigned int l) { (void)l; }
static bool claimed(void *ctx)
{
    unsigned int i=*(unsigned int *)ctx; ++calls[i];
    if (i==0) { mutate_failed=!ioapic_shared_release(19,&owners[0]); }
    if (pending[i]) { pending[i]=false; return true; } return false;
}
static void noop(void *ctx) { (void)ctx; }
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
__declspec(dllexport) int shared_validate(void)
{
    static const struct irq_controller controller={16,line,mask,masked,begin,end}; irq_init(&controller);
    regs[1]=0x11|(23u<<16); CHECK(ioapic_init()); unsigned int vectors[8],ids[8];
    unsigned int rollback,zero=0; corrupt=true;
    CHECK(!ioapic_request_shared(20,true,true,&owners[8],claimed,&zero,&rollback));
    corrupt=false;
    CHECK(ioapic_request_shared(20,true,true,&owners[8],claimed,&zero,&rollback) && rollback==attempted_vector);
    CHECK(ioapic_shared_release(20,&owners[8]));
    for (unsigned int i=0;i<8;++i) {
        ids[i]=i; CHECK(ioapic_request_shared(19,true,true,&owners[i],claimed,&ids[i],&vectors[i]));
        CHECK(vectors[i]==vectors[0]);
    }
    CHECK((regs[0x10+19*2] & (1u<<16)) && regs[0x11+19*2]==3u<<24);
    unsigned int rejected;
    CHECK(!ioapic_request_shared(19,true,true,&owners[8],claimed,&ids[0],&rejected));
    CHECK(!ioapic_request_shared(19,false,true,&owners[8],claimed,&ids[0],&rejected));
    CHECK(!ioapic_request_shared(19,true,false,&owners[8],claimed,&ids[0],&rejected));
    CHECK(!ioapic_request(19,true,true,&owners[8],noop,0,&rejected));
    CHECK(!ioapic_request_shared(24,true,true,&owners[8],claimed,&ids[0],&rejected));
    CHECK(ioapic_shared_mask(19,&owners[0],false) && ioapic_shared_mask(19,&owners[1],false));
    CHECK(!(regs[0x10+19*2] & (1u<<16)));
    struct exception_frame frame={.vector=vectors[0]}; pending[1]=true;
    irq_dispatch(&frame); CHECK(calls[0]==1 && calls[1]==1 && !calls[2] && eois==1 && mutate_failed);
    struct ioapic_shared_stats s; CHECK(ioapic_shared_accounting(19,&s));
    CHECK(s.total==1 && s.claimed==1 && !s.unclaimed && s.eois==1 && s.handlers==8 && s.enabled==2);
    CHECK(ioapic_shared_release(19,&owners[0])); pending[1]=true; irq_dispatch(&frame);
    CHECK(calls[0]==1 && calls[1]==2 && eois==2 && !(regs[0x10+19*2] & (1u<<16)));
    for (unsigned int i=0;i<1024;++i) { irq_dispatch(&frame); }
    CHECK(ioapic_shared_accounting(19,&s) && s.storm_masked && s.unclaimed==1024 && s.total==1026 && s.eois==s.total);
    CHECK(regs[0x10+19*2] & (1u<<16));
    CHECK(ioapic_shared_mask(19,&owners[1],false)); pending[1]=true; irq_dispatch(&frame);
    CHECK(ioapic_shared_accounting(19,&s) && !s.storm_masked && s.claimed==3);
    for (unsigned int i=1;i<8;++i) { CHECK(ioapic_shared_release(19,&owners[i])); }
    CHECK(!ioapic_shared_accounting(19,&s));
    unsigned int before=eois; irq_dispatch(&frame); CHECK(eois==before+1 && calls[1]==1027);
    /* Published vector is quarantined; new route gets a different vector. */
    CHECK(ioapic_request_shared(19,true,true,&owners[8],claimed,&ids[0],&rejected) && rejected!=vectors[0]);
    CHECK(ioapic_shared_release(19,&owners[8]));
    unsigned int recycle; CHECK(ioapic_request_shared(19,true,true,&owners[8],claimed,&ids[0],&recycle) && recycle==rejected);
    CHECK(ioapic_shared_release(19,&owners[8]));
    return 0;
}
