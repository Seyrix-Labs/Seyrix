/* Native fault harness executes the production controller driver. Hardware
 * steps only while the calling thread is blocked, so polling cannot pass it. */
#define SEYRIX_PHASE7A 1
#include "../kernel/drivers/nvme.c"
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
static char report_output[4096]; static size_t report_length;
void tty_write(const char *data,size_t size) {
    for (size_t i=0;i<size && report_length<sizeof(report_output)-1;++i) { report_output[report_length++]=data[i]; }
    report_output[report_length]=0;
}
static bool report_has(const char *text) {
    for (size_t at=0;at<report_length;++at) {
        size_t i=0; while (text[i] && at+i<report_length && report_output[at+i]==text[i]) { ++i; }
        if (!text[i]) { return true; }
    }
    return false;
}
static unsigned int test_io_reads; static bool test_repeat_mismatch,test_multi_mismatch,unexpected_io_opcode;
static uint8_t registers[16384];
static uint8_t arena[64*4096] __attribute__((aligned(4096)));
static unsigned int allocated_pages,released_pages,quarantined_pages,blocks,sleeps,wakes,selected_mode;
static unsigned int fault;
static uint64_t ticks;
static bool if_enabled=true;
static bool hardware_enabled;
static bool firmware_quiet;
struct pci_irq { unsigned int mode; };
static struct pci_irq handle;
irq_state arch_irq_save(void) { irq_state f=if_enabled ? 0x200 : 0; if_enabled=false; return f; }
void arch_irq_restore(irq_state f) { if_enabled=(f&0x200)!=0; }
bool arch_irq_enabled(void) { return if_enabled; }
bool irq_in_dispatch(void) { return false; }
uint64_t kernel_ticks(void) { return ticks; }
uint64_t thread_current_id(void) { return 1; }
bool thread_wake(uint64_t id) { (void)id; ++wakes; return true; }
void log_text(const char *s) { (void)s; }
void log_hex(const char *s,uint64_t n) { (void)s; (void)n; }
void thread_yield(void)
{
    ++ticks; uint32_t cc=*(uint32_t *)(registers+0x14);
    if (cc&1) {
        hardware_enabled=true;
        *(uint32_t *)(registers+0x1c)=fault==3 ? 0 : fault==4 ? 2 : 1;
    } else if (fault!=11 || !hardware_enabled) { *(uint32_t *)(registers+0x1c)=0; }
}
static void put64(uint8_t *p,uint64_t n) { for (unsigned int i=0;i<8;++i) { p[i]=(uint8_t)(n>>(8*i)); } }
static bool writable_test;
static void simulate(struct controller *c,struct queue *q)
{
    struct command *cmd=&((struct command *)q->sq.address)[(q->tail+q->depth-1)%q->depth];
    uint8_t opcode=(uint8_t)cmd->word[0];
    if (q->id && opcode!=2 && !(writable_test && (opcode==1 || opcode==0))) { unexpected_io_opcode=true; }
    if (opcode==6) {
        uint8_t *p=c->identify.address; memset(p,0,4096);
        if (cmd->word[10]==1) { p[512]=fault==5 ? 0 : 0x66; p[513]=0x44; p[516]=1; p[525]=1; p[77]=fault==18 ? 1 : 0; }
        else if (cmd->word[10]==2) { p[0]=1; }
        else { put64(p,8192); put64(p+8,8192); p[130]=fault==6 ? 8 : 9; }
    }
    if (q->id && opcode==2) {
        uint64_t lba=cmd->word[10]|((uint64_t)cmd->word[11]<<32); uint32_t count=(cmd->word[12]&65535)+1;
        uint8_t *p=c->bounce.address;
        for (unsigned int i=0;i<count*512;++i) { p[i]=(uint8_t)((lba+i/512)*17+(i%512)*13+0x53); }
        ++test_io_reads;
        if ((test_repeat_mismatch && test_io_reads==2) || (test_multi_mismatch && count>1)) { p[0]^=1; }
    }
    struct completion *e=&((struct completion *)q->cq.address)[q->head];
    *e=(struct completion){.sqhead=(uint16_t)q->tail,.sqid=(uint16_t)q->id,.cid=(uint16_t)(q->cid+(fault==7 && q->id ? 1 : 0)),
        .status=(uint16_t)(q->phase | (fault==8 && q->id ? 2 : 0))};
}
void thread_block_locked(void)
{
    ++sleeps; ++ticks;
    struct controller *c=&controllers[0];
    if ((fault==9 || fault==11) && c->io.outstanding) { ticks=c->io.deadline; nvme_tick(); return; }
    if (fault==17 && c->io.outstanding) { *(uint32_t *)(registers+0x1c)=2; ticks=c->io.deadline; nvme_tick(); return; }
    if (fault==12 && c->io.outstanding) { *(uint32_t *)(registers+0x1c)=2; interrupt(c); return; }
    if (c->admin.outstanding) { simulate(c,&c->admin); }
    if (c->io.outstanding) { simulate(c,&c->io); }
    interrupt(c);
}
bool dma_alloc_pages(struct dma_region *r,unsigned int count)
{
    if (allocated_pages+count>64) { return false; }
    void *p=arena+allocated_pages*4096; allocated_pages+=count;
    *r=(struct dma_region){.physical=(uint64_t)p,.device_address=(uint64_t)p,.address=p,.pages=count,.ownership=DMA_OWNERSHIP_CPU}; memset(p,0,count*4096); return true;
}
bool dma_device_publish(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_CPU) { return false; } r->ownership=DMA_OWNERSHIP_DEVICE; return true; }
bool dma_device_complete(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_DEVICE) { return false; } r->ownership=DMA_OWNERSHIP_CPU; return true; }
bool dma_device_quiesced(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_CPU && r->ownership!=DMA_OWNERSHIP_DEVICE) { return false; } r->ownership=DMA_OWNERSHIP_CPU; return true; }
bool dma_release(struct dma_region *r) { if (!r->physical || r->ownership!=DMA_OWNERSHIP_CPU || r->quarantined) { return false; } released_pages+=r->pages; *r=(struct dma_region){0}; return true; }
void dma_quarantine(struct dma_region *r) { if (r->physical && !r->quarantined) { quarantined_pages+=r->pages; } r->ownership=DMA_OWNERSHIP_QUARANTINED; r->quarantined=true; }
bool pci_probe_bar_size(struct pci_device d,unsigned int i,struct pci_bar *bar) { (void)d; (void)i; if (!firmware_quiet) { return false; } *bar=(struct pci_bar){.base=0xf0000000,.size=sizeof(registers),.assigned=true,.size_known=true,.wide=true}; return true; }
bool pci_interrupt_quiesce(struct pci_device d) { (void)d; firmware_quiet=true; return true; }
uint32_t pci_read(struct pci_device d,uint8_t at) { (void)d; (void)at; return 0; }
void pci_command(struct pci_device d,uint16_t command_value) { (void)d; (void)command_value; }
bool pci_map_bar(struct pci_device d,unsigned int i,const struct pci_bar *bar,uint64_t offset,uint64_t bytes,uint64_t va,struct pci_mapping *m)
{
    (void)d; (void)offset; (void)va; if (i || !bar->size_known) { return false; } *m=(struct pci_mapping){.pointer=registers,.active=true,.length=bytes}; return true;
}
bool pci_unmap_bar(struct pci_mapping *m) { m->active=false; return true; }
bool pci_request_interrupt_ex(struct pci_device d,irq_handler handler_fn,void *context,unsigned int allowed,const struct pci_mmio_range *ranges,unsigned int count,struct pci_irq **out)
{
    (void)d; (void)handler_fn; (void)context; (void)allowed; (void)ranges; (void)count;
    if (fault==14) { return false; }
    handle.mode=selected_mode; *out=&handle; return true;
}
bool pci_interrupt_enable(struct pci_irq *h) { (void)h; return fault!=13; }
bool pci_interrupt_disable(struct pci_irq *h) { (void)h; return fault!=15; }
bool pci_release_interrupt(struct pci_irq *h) { (void)h; return fault!=16; }
unsigned int pci_interrupt_vector(const struct pci_irq *h) { (void)h; return 0x50; }
enum pci_irq_mode pci_interrupt_mode(const struct pci_irq *h) { return (enum pci_irq_mode)h->mode; }
void pci_enumerate(pci_visit v,void *ctx) { (void)v; (void)ctx; }
enum gpt_result gpt_scan(struct block_device *d,struct gpt_table *t) { (void)d; (void)t; if (fault==20) { fail(&controllers[0],"GPT read transport failed"); return GPT_IO; } return GPT_NONE; }
enum gpt_result gpt_publish(struct block_device *d,const struct gpt_table *t) { (void)d; (void)t; return GPT_NONE; }
__declspec(dllexport) int nvme_host_validate(void)
{
    for (unsigned int mode_index=0;mode_index<3;++mode_index) {
    for (fault=0;fault<=20;++fault) {
        memset(controllers,0,sizeof(controllers)); memset(registers,0,sizeof(registers));
        initialized=false;
        allocated_pages=released_pages=quarantined_pages=blocks=sleeps=wakes=0; ticks=0; if_enabled=true; hardware_enabled=false; firmware_quiet=false; selected_mode=1u<<mode_index;
        uint64_t cap=31|(UINT64_C(1)<<24)|(UINT64_C(1)<<37);
        if (fault==1) { cap=UINT64_MAX; } if (fault==2) { cap|=UINT64_C(1)<<48; }
        put64(registers,cap); *(uint32_t *)(registers+8)=0x10400;
        if (fault==19) { *(uint32_t *)(registers+0x14)=1; *(uint32_t *)(registers+0x1c)=1; hardware_enabled=true; }
        struct controller *c=&controllers[0]; c->used=true;
        bool ok=initialize(c);
        if ((fault>=1 && fault<=6) || fault==13 || fault==14) { CHECK(!ok); }
        else {
            CHECK(ok && c->ns_count==1 && sleeps>=6 && wakes>=6);
            uint8_t buffer[16384]; struct block_device *d=c->ns[0].block;
            if (fault==20) { nvme_init(); CHECK(c->failed && !c->mapping.active && !c->ns[0].block && released_pages==allocated_pages); }
            else if (fault==10) { c->io.outstanding=true; CHECK(block_read(d,64,1,buffer,512)==BLOCK_BUSY); c->io.outstanding=false; }
            else {
                enum block_result r=block_read(d,64,16,buffer,8192);
                if (fault==7 || fault==9 || fault==11 || fault==12 || fault==17) { CHECK(r!=BLOCK_OK && c->failed); }
                else if (fault==8) { CHECK(r==BLOCK_IO && !c->failed); }
                else {
                    CHECK(r==BLOCK_OK);
                    for (unsigned int i=0;i<8192;++i) { CHECK(buffer[i]==(uint8_t)((64+i/512)*17+(i%512)*13+0x53)); }
                    for (unsigned int i=0;i<96;++i) { CHECK(block_read(d,64,1,buffer,512)==BLOCK_OK); }
                    CHECK(c->io.phase==0 && c->io.next_cid==97);
                    if (fault==18) { CHECK(c->max_transfer==8192 && block_read(d,64,17,buffer,8704)==BLOCK_INVALID && c->io.next_cid==97); }
                    if (!fault) {
                        uint64_t commands=c->commands;
                        report_length=0; test_io_reads=0;
                        CHECK(nvme_readtest() && report_has("READ TEST PASS") && test_io_reads==3 && c->commands==commands+3);
                        CHECK(!unexpected_io_opcode && block_at(0)==d && c->ns[0].block==d);
                        report_length=0; test_io_reads=0; test_repeat_mismatch=true;
                        CHECK(!nvme_readtest() && report_has("repeated LBA 0 bytes differ") && test_io_reads==2);
                        test_repeat_mismatch=false; report_length=0; test_io_reads=0; test_multi_mismatch=true;
                        CHECK(!nvme_readtest() && report_has("multi-block LBA 0 prefix differs"));
                        test_multi_mismatch=false; report_length=0; c->max_transfer=512; test_io_reads=0;
                        CHECK(nvme_readtest() && test_io_reads==2 && report_has("transfer limit permits only one block"));
                        c->max_transfer=NVME_TRANSFER; report_length=0; c->busy=true;
                        CHECK(!nvme_readtest() && report_has("returned BLOCK_BUSY")); c->busy=false;
                        report_length=0; if_enabled=false;
                        CHECK(!nvme_readtest() && report_has("interrupt-enabled worker context")); if_enabled=true;
                    }
                }
            }
        }
        cleanup(c);
        if (fault==11 || fault==15 || fault==16) { CHECK(quarantined_pages==allocated_pages && !released_pages && c->mapping.active); }
        else { CHECK(released_pages==allocated_pages && !quarantined_pages && !c->mapping.active); }
        for (unsigned int i=0;i<BLOCK_LIMIT;++i) { CHECK(!block_at(i)); }
    }
    }
    return 0;
}

__declspec(dllexport) int nvme_write_validate(void)
{
    writable_test=true;
    unsigned int faults[]={0,7,8,9,11,12,17};
    for (unsigned int flushing=0;flushing<2;++flushing) {
    for (unsigned int i=0;i<sizeof(faults)/sizeof(faults[0]);++i) {
        fault=0; memset(controllers,0,sizeof(controllers)); memset(registers,0,sizeof(registers));
        initialized=false; allocated_pages=released_pages=quarantined_pages=blocks=sleeps=wakes=0;
        ticks=0; if_enabled=true; hardware_enabled=false; firmware_quiet=false; selected_mode=4;
        put64(registers,31|(UINT64_C(1)<<24)|(UINT64_C(1)<<37)); *(uint32_t *)(registers+8)=0x10400;
        struct controller *c=&controllers[0]; c->used=true; CHECK(initialize(c));
        struct block_device *d=c->ns[0].block; uint8_t data[512]; memset(data,0xa7,sizeof(data));
        uint64_t issued=c->commands;
        c->busy=true; CHECK(block_write(d,0,1,data,512)==BLOCK_BUSY && c->commands==issued); c->busy=false;
        fault=faults[i];
        CHECK((flushing ? block_flush(d) : block_write(d,64,1,data,512))==(fault ? BLOCK_WRITE_UNKNOWN : BLOCK_OK));
        CHECK(c->commands==issued+1);
        if (!flushing) { CHECK(!memcmp(c->bounce.address,data,512)); }
        if (!fault && !flushing) { CHECK(block_flush(d)==BLOCK_OK); }
        if (c->failed) { CHECK(block_write(d,64,1,data,512)==BLOCK_OFFLINE && c->commands==issued+1); }
        cleanup(c);
        CHECK(released_pages+quarantined_pages==allocated_pages);
        if (fault==11) { CHECK(quarantined_pages==allocated_pages); }
    }
    }
    writable_test=false; return 0;
}

__declspec(dllexport) int nvme_retire_validate(void)
{
    fault=0; memset(controllers,0,sizeof(controllers)); memset(registers,0,sizeof(registers));
    allocated_pages=released_pages=quarantined_pages=blocks=sleeps=wakes=0;
    ticks=0; if_enabled=true; hardware_enabled=false; firmware_quiet=false; selected_mode=4;
    put64(registers,31|(UINT64_C(1)<<24)|(UINT64_C(1)<<37)); *(uint32_t *)(registers+8)=0x10400;
    struct controller *c=&controllers[0]; c->used=true; CHECK(initialize(c));
    struct block_device *d=c->ns[0].block; uint64_t issued=c->commands;
    CHECK(!nvme_regression_retire() && !released_pages && block_at(0)==d);
    /* Model the proven terminal boundary; polling shutdown itself requires MMIO hardware. */
    c->stopping=true; c->enabled=false; *(uint32_t *)(registers+0x1c)=0;
    d->references=1; CHECK(!nvme_regression_retire()); d->references=0;
    d->write_generation=1; CHECK(!nvme_regression_retire()); d->write_generation=0;
    d->uncertain_write=true; CHECK(!nvme_regression_retire()); d->uncertain_write=false;
    c->busy=true; CHECK(!nvme_regression_retire()); c->busy=false;
    c->io.outstanding=true; CHECK(!nvme_regression_retire()); c->io.outstanding=false;
    c->bounce.quarantined=true; CHECK(!nvme_regression_retire()); c->bounce.quarantined=false;
    CHECK(!released_pages && c->commands==issued && block_at(0)==d);
    CHECK(nvme_regression_retire() && released_pages==allocated_pages && !quarantined_pages);
    CHECK(c->commands==issued && !c->irq && !c->mapping.active && !block_at(0));
    return 0;
}
