#define SEYRIX_LATENCY_CLOCK_TEST 1
#include "../kernel/arch/x86_64/pit.c"
#include <seyrix/latency.h>
static bool host_if;
static unsigned int missing, unstable, samples;
static uint64_t stamp, crystal_hz;
irq_state arch_irq_save(void) { irq_state f=host_if ? 512 : 0;host_if=false;return f; }
void arch_irq_restore(irq_state f) {host_if=(f&512)!=0;}
bool arch_irq_enabled(void) {return host_if;}
void log_text(const char *text) {(void)text;}
void log_hex(const char *text,uint64_t value) {(void)text;(void)value;}
_Noreturn void kernel_panic(const char *message) {(void)message;__builtin_trap();}
bool irq_register(unsigned int l,const void *o,irq_handler h,void *c) {(void)l;(void)o;(void)h;(void)c;__builtin_trap();}
bool irq_remove(unsigned int l,const void *o) {(void)l;(void)o;__builtin_trap();}
bool irq_set_mask(unsigned int l,const void *o,bool m) {(void)l;(void)o;(void)m;__builtin_trap();}
bool irq_is_masked(unsigned int l) {(void)l;__builtin_trap();}
void framebuffer_boot_trace_tick(uint64_t t) {(void)t;__builtin_trap();}
void scheduler_tick(void) {__builtin_trap();}
void usb_topology_tick(void) {__builtin_trap();}
void nvme_tick(void) {__builtin_trap();}
void ahci_tick(void) {__builtin_trap();}
void virtio_block_tick(void) {__builtin_trap();}
void latency_test_cpuid(uint32_t leaf,uint32_t *a,uint32_t *b,uint32_t *c,uint32_t *d)
{
    *a=*b=*c=*d=0;
    if(leaf==0) {*a=0x15;}
    if(leaf==1) {*d=(1u<<4)|(1u<<26);if(missing==1) {*d=0;}}
    if(leaf==0x80000000) {*a=missing==2 ? 0x80000001 : 0x80000007;}
    if(leaf==0x80000001 && missing!=3) {*d=1u<<27;}
    if(leaf==0x80000007 && missing!=4) {*d=1u<<8;}
    if(leaf==0x15 && crystal_hz) {*a=1;*b=1;*c=(uint32_t)crystal_hz;}
}
uint64_t latency_test_tsc(void) {return stamp;}
uint64_t latency_test_calibrate(void)
{ ++samples;return unstable && samples>1 ? UINT64_C(3000000000) : UINT64_C(2000000000); }
#define CHECK(x) do {if(!(x)) {return __LINE__;} } while(0)
static void setup(void)
{active=true;host_if=false;missing=unstable=samples=0;stamp=100000;crystal_hz=0;ticks=0;latency_hz=latency_origin=latency_base=latency_last=0;}
__declspec(dllexport) int latency_clock_host_test(void)
{
    for(unsigned int i=1;i<=4;++i) {setup();missing=i;latency_clock_init();CHECK(!latency_hz && !samples);}
    setup();unstable=1;latency_clock_init();CHECK(!latency_hz);
    setup();crystal_hz=3000000000;latency_clock_init();CHECK(!latency_hz);
    setup();crystal_hz=2000000000;latency_clock_init();CHECK(latency_hz==2000000000 && samples==3);
    CHECK(latency_clock_resolution_ns()==1000 && latency_time_ns()==0);
    /* IF remains clear and PIT remains frozen, but TSC measures masked work. */
    stamp+=25000000;CHECK(latency_time_ns()==12500000 && !host_if && ticks==0);
    stamp-=10000000;CHECK(latency_time_ns()==12500000);
    stamp=0;CHECK(latency_time_ns()==12500000);
    stamp=latency_origin+30000000;host_if=true;CHECK(latency_time_ns()==15000000 && host_if);
    setup();missing=4;latency_clock_init();ticks=3;CHECK(latency_time_ns()==3*timer_period_ns());
    ticks=2;CHECK(latency_time_ns()==3*timer_period_ns());
    setup();latency_clock_init();latency_base=UINT64_MAX-100;stamp+=100000;CHECK(latency_time_ns()==UINT64_MAX);
    struct latency_histogram h={0};
    for(unsigned int i=0;i<100;++i) {latency_sample(&h,i<50 ? 1000 : i<95 ? 3000 : 9000);}
    CHECK(h.count==100 && h.maximum==9000 && latency_quantile(&h,50)==1000 && latency_quantile(&h,95)==4000);
    latency_sample(&h,UINT64_MAX);CHECK(h.maximum==UINT64_MAX && latency_quantile(&h,100)==UINT64_MAX);
    h.count=UINT64_MAX;latency_sample(&h,1);CHECK(h.count==UINT64_MAX);
    return 0;
}
