/* Runs production driver; simulated device advances commands only when blocked.
 * MMIO model implements W1C, reset, port engine transitions and IRQ delivery. */
#include <stdint.h>
static uint32_t fake_read(volatile uint8_t *,unsigned int);
static void fake_write(volatile uint8_t *,unsigned int,uint32_t);
#define AHCI_MMIO_READ(base,offset) fake_read(base,offset)
#define AHCI_MMIO_WRITE(base,offset,value) fake_write(base,offset,value)
#include "../kernel/drivers/ahci.c"
#include "../kernel/drivers/storage.c"
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
enum faults { GOOD,BAD_CAP,BAD_VERSION,BAD_PI,BAD_BAR,RESET_STUCK,HANDOFF_STUCK,NO_PORT,ATAPI,
    BAD_IDENTIFY,LBA28,IRQ_ALLOC,IRQ_ENABLE,DMA_ALLOC,TIMEOUT,TASK_ERROR,ERROR_FIS,HOST_ERROR,
    SHORT_DMA,LINK_LOST,LOST_AE,LOST_MMIO,STOP_STUCK,IRQ_DISABLE,IRQ_RELEASE,PRE_BUSY,
    COMMAND_BUSY,TF_BUSY,IDENTIFY_TIMEOUT,PI_CHANGED };
#ifdef SEYRIX_4K_ENGINE_HOST_TEST
/* Test-only virtual media hooks; production sources/build flags are unchanged. */
static void patriot_4k_model_command(struct sata_port *,uint8_t);
static void patriot_4k_model_identity(struct sata_port *,uint8_t *);
#endif
static unsigned int fault,mode,sector,allocated,released,quarantined,sleeps,wakes,reads,issues;
__declspec(dllexport) unsigned int ahci_host_fault(void) { return fault; }
static uint8_t registers[0x1100],arena[80*4096] __attribute__((aligned(4096)));
static unsigned int mmio_reads,mmio_writes;
static uint64_t ticks; static bool interrupts_enabled=true,quiet,unsafe_release,issued,vanished,large_capacity;
static bool identify_fault,reset_link_fault,reset_busy_fault;
static uint32_t drop_ports; static unsigned int reset_count[32]; static uint64_t asserted_at[32];
static char output[16384]; static size_t output_length;
struct pci_irq { unsigned int mode; }; static struct pci_irq handle;
static uint32_t *reg(unsigned int n) { return (uint32_t *)(registers+n); }
static uint32_t fake_read(volatile uint8_t *base,unsigned int at) { (void)base; ++mmio_reads; return vanished ? UINT32_MAX : *reg(at); }
static void fake_write(volatile uint8_t *base,unsigned int at,uint32_t value)
{
    (void)base; ++mmio_writes;
    if (vanished) { return; }
    if (at==8 || (at>=0x100 && ((at-0x100)%0x80==0x10 || (at-0x100)%0x80==0x30))) { *reg(at)&=~value; return; }
    if (at==4 && (value&1)) { *reg(at)=value; return; }
    if (at>=0x100 && (at-0x100)%0x80==0x18) {
        unsigned int running=(value&1 ? 1u<<15 : 0)|(value&0x10 ? 1u<<14 : 0);
        if (fault==STOP_STUCK && issued) { running|=0xc000; }
        *reg(at)=(value&~0xc000u)|running; return;
    }
    if (at>=0x100 && (at-0x100)%0x80==0x2c && (value&15)==1) {
        unsigned int port=(at-0x100)/0x80;
        if (*reg(at-0x14)&1) { unsafe_release=true; }
        ++reset_count[port]; asserted_at[port]=ticks;
        *reg(at-4)=0;
    }
    if (at>=0x100 && (at-0x100)%0x80==0x2c && !(value&15)) {
        if (ticks-asserted_at[(at-0x100)/0x80]<2) { unsafe_release=true; }
        *reg(at-4)=reset_link_fault ? 0 : 0x103; *reg(at-8)=fault==ATAPI ? 0xeb140101 : 0x101; *reg(at-12)=reset_busy_fault ? 0x80 : 0;
    }
    if (at>=0x100 && (at-0x100)%0x80==0x38 && value) {
        if ((*reg(at-0x10)&0xf0f)!=0x103 || *reg(at-0x14)!=0x101 || (*reg(at-0x18)&0x88)) { unsafe_release=true; }
        ++issues; issued=true;
    }
    *reg(at)=value;
}
irq_state arch_irq_save(void) { irq_state f=interrupts_enabled ? 0x200 : 0; interrupts_enabled=false; return f; }
void arch_irq_restore(irq_state f) { interrupts_enabled=(f&0x200)!=0; }
bool arch_irq_enabled(void) { return interrupts_enabled; }
bool irq_in_dispatch(void) { return false; }
uint64_t kernel_ticks(void) { return ticks; }
uint64_t thread_current_id(void) { return 1; }
bool thread_wake(uint64_t id) { (void)id; ++wakes; return true; }
void log_text(const char *s) { (void)s; }
void log_hex(const char *s,uint64_t n) { (void)s; (void)n; }
void tty_write(const char *s,size_t n) { for (size_t i=0;i<n && output_length+1<sizeof(output);++i) { output[output_length++]=s[i]; } output[output_length]=0; }
void nvme_report(void) { }
void virtio_block_report(void) { }
bool usb_storage_online(void *context) { (void)context; return false; }
static bool has(const char *s) { for (size_t i=0;i<output_length;++i) { size_t j=0; while (s[j] && output[i+j] && output[i+j]==s[j]) { ++j; } if (!s[j]) { return true; } } return false; }
void thread_yield(void)
{
    ++ticks;
    if ((*reg(4)&1) && fault!=RESET_STUCK) {
        *reg(4)=AE; *reg(0x118)=0; *reg(0x138)=0; *reg(0x134)=0;
        for (unsigned int port=0;port<32;++port) {
            if (drop_ports&(1u<<port)) { *reg(0x128+0x80*port)=0; *reg(0x124+0x80*port)=UINT32_MAX; *reg(0x120+0x80*port)=0x80; }
        }
        if (fault==PI_CHANGED) { *reg(12)=2; }
    }
    if (fault!=HANDOFF_STUCK) { *reg(0x28)&=~0x11u; }
}
static void putword(uint8_t *p,unsigned int n,uint16_t value) { p[n*2]=(uint8_t)value; p[n*2+1]=(uint8_t)(value>>8); }
static bool writable_test;
#ifdef SEYRIX_ACCEPTANCE_HOST_TEST
static uint8_t acceptance_identify_response[512];
#endif
static void identify_data(uint8_t *p)
{
    memset(p,0,512); putword(p,0,0x40); putword(p,49,0x300); putword(p,83,writable_test ? 0x6400 : 0x4400); putword(p,86,0x400);
    putword(p,100,8192);
    if (large_capacity) { putword(p,102,1); }
    if (sector==4096) { putword(p,106,0x5000); putword(p,117,2048); }
    for (unsigned int i=10;i<20;++i) { putword(p,i,0x534e); }
    for (unsigned int i=27;i<47;++i) { putword(p,i,0x2020); } putword(p,27,0x5341); putword(p,28,0x5441);
    if (fault==LBA28) { putword(p,83,0x4000); }
    if (fault==BAD_IDENTIFY) { putword(p,100,0); putword(p,102,0); }
#ifdef SEYRIX_ACCEPTANCE_HOST_TEST
    memcpy(p,acceptance_identify_response,512);
#endif
}
void thread_block_locked(void)
{
    ++sleeps; ++ticks; struct hba *h=&hbas[0]; struct sata_port *p=0;
    for (unsigned int i=0;i<32;++i) { if (h->port[i].outstanding) { p=&h->port[i]; break; } }
    if (!p || !p->outstanding) { unsafe_release=true; return; }
    struct ahci_table *t=p->table.address; uint8_t opcode=t->fis[2];
    if (opcode!=0xec && opcode!=0x25 && !(writable_test && (opcode==0x35 || opcode==0xea))) { unsafe_release=true; }
#ifdef SEYRIX_4K_ENGINE_HOST_TEST
    patriot_4k_model_command(p,opcode);
#endif
    if (fault==IDENTIFY_TIMEOUT || (fault==TIMEOUT && opcode!=0xec)) { ticks=p->deadline; ahci_tick(); return; }
    if (opcode==0xec) { identify_data(p->bounce.address);
#ifdef SEYRIX_4K_ENGINE_HOST_TEST
        patriot_4k_model_identity(p,p->bounce.address);
#endif
    }
    else {
        ++reads; uint64_t lba=t->fis[4]|((uint64_t)t->fis[5]<<8)|((uint64_t)t->fis[6]<<16)|((uint64_t)t->fis[8]<<24)|((uint64_t)t->fis[9]<<32)|((uint64_t)t->fis[10]<<40);
#ifndef SEYRIX_4K_ENGINE_HOST_TEST
        uint8_t *data=p->bounce.address; for (unsigned int i=0;opcode==0x25 && i<p->expected;++i) { data[i]=(uint8_t)((lba+i/sector)*17+(i%sector)*13+0x53); }
#else
        (void)lba;
#endif
        if (fault==LOST_AE || fault==LOST_MMIO) { vanished=fault==LOST_MMIO; *reg(4)=vanished ? UINT32_MAX : 0; ahci_tick(); return; }
    }
    uint8_t *fis=p->fis.address; fis[0x40]=0x34; fis[0x42]=0x50;
    ((struct ahci_header *)p->list.address)->transferred=p->expected;
    *reg(offset(p,0x38))=0; *reg(offset(p,0x20))=0x50; *reg(offset(p,0x10))=1; *reg(8)=1u<<p->number;
    if (opcode==0x25 || (writable_test && opcode!=0xec) || identify_fault) {
        if (fault==TASK_ERROR) { *reg(0x120)|=1; *reg(0x110)|=1u<<30; }
        if (fault==ERROR_FIS) { fis[0x42]|=1; }
        if (fault==HOST_ERROR) { *reg(0x110)|=1u<<29; }
        if (fault==SHORT_DMA) { ((struct ahci_header *)p->list.address)->transferred-=2; }
        if (fault==LINK_LOST) { *reg(0x128)=0; }
    }
    interrupt(h);
}
bool dma_alloc_pages_below(struct dma_region *r,unsigned int count,uint64_t limit)
{
    if (fault==DMA_ALLOC && allocated>=2) { return false; }
    if (allocated+count>80 || 0x1000000ull+(allocated+count)*4096>limit) { return false; }
    uint64_t physical=0x1000000ull+allocated*4096;
    *r=(struct dma_region){.physical=physical,.device_address=physical,.address=arena+allocated*4096,.pages=count,.ownership=DMA_OWNERSHIP_CPU}; allocated+=count;
    memset(r->address,0,count*4096); return true;
}
bool dma_device_publish(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_CPU) { return false; } r->ownership=DMA_OWNERSHIP_DEVICE; return true; }
bool dma_device_complete(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_DEVICE) { return false; } r->ownership=DMA_OWNERSHIP_CPU; return true; }
bool dma_device_quiesced(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_CPU && r->ownership!=DMA_OWNERSHIP_DEVICE) { return false; } r->ownership=DMA_OWNERSHIP_CPU; return true; }
bool dma_release(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_CPU || *reg(0x118)&0xc000) { unsafe_release=true; return false; } released+=r->pages; *r=(struct dma_region){0}; return true; }
void dma_quarantine(struct dma_region *r) { if (r->physical && !r->quarantined) { quarantined+=r->pages; } r->ownership=DMA_OWNERSHIP_QUARANTINED; r->quarantined=true; }
bool pci_probe_bar_size(struct pci_device d,unsigned int i,struct pci_bar *bar) { (void)d; if (!quiet || i!=5) { return false; } *bar=(struct pci_bar){.base=0xf0000000,.size=fault==BAD_BAR ? 0x100 : 0x1100,.assigned=true,.size_known=true}; return true; }
bool pci_interrupt_quiesce(struct pci_device d) { (void)d; quiet=true; return true; }
uint32_t pci_read(struct pci_device d,uint8_t at) { (void)d; (void)at; return 0; }
void pci_command(struct pci_device d,uint16_t command) { (void)d; (void)command; }
bool pci_map_bar(struct pci_device d,unsigned int i,const struct pci_bar *bar,uint64_t offset_value,uint64_t bytes,uint64_t va,struct pci_mapping *m)
{ (void)d; (void)offset_value; (void)va; if (i!=5 || !bar->size_known) { return false; } *m=(struct pci_mapping){.pointer=registers,.active=true,.length=bytes}; return true; }
bool pci_unmap_bar(struct pci_mapping *m) { m->active=false; return true; }
bool pci_request_interrupt_ex(struct pci_device d,irq_handler fn,void *ctx,unsigned int allowed,const struct pci_mmio_range *ranges,unsigned int count,struct pci_irq **out)
{ (void)d; (void)fn; (void)ctx; (void)allowed; (void)ranges; (void)count; if (fault==IRQ_ALLOC) { return false; } handle.mode=mode; *out=&handle; return true; }
bool pci_interrupt_enable(struct pci_irq *h) { (void)h; return fault!=IRQ_ENABLE; }
bool pci_interrupt_disable(struct pci_irq *h) { (void)h; return fault!=IRQ_DISABLE; }
bool pci_release_interrupt(struct pci_irq *h) { (void)h; return fault!=IRQ_RELEASE; }
enum pci_irq_mode pci_interrupt_mode(const struct pci_irq *h) { return (enum pci_irq_mode)h->mode; }
void pci_enumerate(pci_visit fn,void *ctx) {
#ifdef SEYRIX_ACCEPTANCE_HOST_TEST
    (void)fn(hbas[0].pci,0x010601,ctx);
#else
    (void)fn; (void)ctx;
#endif
}
enum gpt_result gpt_scan(struct block_device *d,struct gpt_table *t) { (void)d; (void)t; return GPT_NONE; }
enum gpt_result gpt_publish(struct block_device *d,const struct gpt_table *t) { (void)d; (void)t; return GPT_NONE; }
__declspec(dllexport) int ahci_host_validate(void)
{
    CHECK(!memcmp(signature_class(0xc33c0101),"enclosure management",20));
    CHECK(!memcmp(signature_class(0x96690101),"port multiplier",15));
    CHECK(!memcmp(signature_class(0x12345678),"unknown (unsupported)",21));
    struct ahci_caps caps;
    CHECK(ahci_validate(0x80301f00,0x10301,1,0x180,&caps) && caps.address64 && caps.slots==32);
    CHECK(ahci_validate(0x100000,0x10000,1u<<31,0x1100,&caps) && caps.length==0x1100);
    CHECK(!ahci_validate(0x100000,0x10301,3,0x1100,&caps));
    CHECK(!ahci_validate(UINT32_MAX,0x10301,1,0x1100,&caps));
    CHECK(!ahci_validate(0,0x20000,1,0x1100,&caps)); CHECK(!ahci_validate(0,0x10301,0,0x1100,&caps));
    CHECK(!ahci_validate(0x100000,0x10301,1u<<31,0x1080,&caps));
    CHECK(!ahci_validate(0x480000,0x10301,1,0x1100,&caps));
    CHECK(!ahci_validate(0x100000,0x10101,1,0x1100,&caps));
    CHECK(!ahci_sata_present(0,0x101) && !ahci_sata_present(0x103,0xeb140101) && ahci_sata_present(0x103,0x101));
    struct ahci_header header; struct ahci_table table;
    CHECK(ahci_build(&header,&table,0x1000,0x2000,131072,false,0x25,0x123456789abc,256));
    CHECK(header.flags==5 && header.prdt_count==1 && table.fis[4]==0xbc && table.fis[10]==0x12 && table.fis[13]==1 && table.prdt[0].count==131071);
    CHECK(!ahci_build(&header,&table,0x1001,0x2000,512,false,0x25,0,1));
    CHECK(!ahci_build(&header,&table,0x1000,UINT64_MAX-1,512,true,0x25,0,1));
    CHECK(!ahci_build(&header,&table,0x1000,0xffffff00,512,false,0x25,0,1));
    CHECK(ahci_build(&header,&table,0x100000000,0x200000000,512,true,0x25,0,1));
    CHECK(header.table_high==1 && table.prdt[0].high==2);
    CHECK(ahci_build(&header,&table,0x1000,0x2000,512,true,0x35,0,1) && header.flags==69);
    CHECK(ahci_build(&header,&table,0x1000,0x2000,0,true,0xea,0,0) && !header.prdt_count);
    CHECK(!ahci_build(&header,&table,0x1000,0x2000,512,true,0x25,UINT64_MAX,1));
    CHECK(!ahci_build(&header,&table,0x1000,0x2000,512,true,0x25,0xffffffffffff,2));
    CHECK(ahci_build(&header,&table,0x1000,0x2000,512,true,0xec,0,0));
    uint8_t identity[512]; struct ata_identity id; sector=512; fault=GOOD; identify_data(identity);
    CHECK(ata_identify_parse(identity,&id) && id.blocks==8192 && id.sector_size==512 && !memcmp(id.model,"SATA",5));
    putword(identity,101,1); CHECK(ata_identify_parse(identity,&id) && id.blocks==73728);
    putword(identity,102,1); CHECK(ata_identify_parse(identity,&id) && id.blocks==UINT64_C(4295041024));
    putword(identity,103,1); CHECK(!ata_identify_parse(identity,&id));
    identify_data(identity); putword(identity,106,0x5000); putword(identity,117,2048);
    CHECK(ata_identify_parse(identity,&id) && id.sector_size==4096);
    putword(identity,117,1024); CHECK(!ata_identify_parse(identity,&id));
    identify_data(identity); identity[510]=0xa5; CHECK(!ata_identify_parse(identity,&id));
    unsigned int sum=0; for (unsigned int i=0;i<511;++i) { sum+=identity[i]; } identity[511]=(uint8_t)(0-sum); CHECK(ata_identify_parse(identity,&id));
    large_capacity=true;
    for (unsigned int size=0;size<2;++size) { sector=size ? 4096 : 512;
    for (mode=1;mode<=4;mode*=2) {
    for (fault=GOOD;fault<=PI_CHANGED;++fault) {
        memset(hbas,0,sizeof(hbas)); memset(registers,0,sizeof(registers)); initialized=false; next_disk=0;
        allocated=released=quarantined=sleeps=wakes=reads=issues=0; ticks=0; interrupts_enabled=true;
        quiet=unsafe_release=issued=vanished=false; output_length=0;
        *reg(0)=fault==BAD_CAP ? UINT32_MAX : ((size ? 0 : 1u<<31)|0x300000);
        *reg(0x10)=fault==BAD_VERSION ? 0x20000 : 0x10301; *reg(12)=fault==BAD_PI ? 0 : 1;
        *reg(0x24)=1; *reg(0x28)=0x11; *reg(0x128)=fault==NO_PORT ? 0 : 0x103; *reg(0x124)=0x101;
        struct hba *h=&hbas[0]; h->used=true; bool ok=initialize(h); struct sata_port *p=&h->port[0];
        if ((fault>=BAD_CAP && fault<=HANDOFF_STUCK) || fault==IRQ_ALLOC || fault==IRQ_ENABLE || fault==PI_CHANGED) { CHECK(!ok); }
        else if (fault==NO_PORT || fault==ATAPI || fault==BAD_IDENTIFY || fault==LBA28 || fault==DMA_ALLOC || fault==IDENTIFY_TIMEOUT) { CHECK(ok && !p->block); }
        else {
            CHECK(ok && p->block && sleeps==1 && wakes==1 && p->identity.sector_size==sector);
            struct block_device *d=p->block; static uint8_t buffer[AHCI_TRANSFER+4097]; memset(buffer,0xcc,sizeof(buffer));
            unsigned int before=issues;
            CHECK(block_read(d,UINT64_MAX,1,buffer,sector)==BLOCK_RANGE);
            CHECK(block_read(d,d->blocks,1,buffer,sector)==BLOCK_RANGE);
            CHECK(block_read(d,0,0,buffer,0)==BLOCK_INVALID);
            CHECK(block_read(d,0,1,buffer,sector-1)==BLOCK_INVALID);
            CHECK(block_read(d,0,AHCI_TRANSFER/sector+1,buffer,AHCI_TRANSFER+sector)==BLOCK_INVALID);
            d->writable=false;
            CHECK(block_write(d,0,1,buffer,sector)==BLOCK_UNSUPPORTED && block_flush(d)==BLOCK_UNSUPPORTED && issues==before); d->writable=true;
            interrupts_enabled=false; CHECK(block_read(d,0,1,buffer,sector)==BLOCK_INVALID && issues==before); interrupts_enabled=true;
            if (fault==PRE_BUSY) { p->busy=true; CHECK(block_read(d,0,1,buffer,sector)==BLOCK_BUSY); p->busy=false; }
            else if (fault==COMMAND_BUSY) { *reg(0x138)=1; CHECK(block_read(d,0,1,buffer,sector)==BLOCK_BUSY); *reg(0x138)=0; }
            else if (fault==TF_BUSY) { *reg(0x120)=0x80; CHECK(block_read(d,0,1,buffer,sector)==BLOCK_IO && p->failed); }
            else {
                enum block_result result=block_read(d,64,AHCI_TRANSFER/sector,buffer+1,AHCI_TRANSFER);
                if (fault>=TIMEOUT && fault<=LOST_MMIO) {
                    CHECK(result==(fault==TIMEOUT ? BLOCK_TIMEOUT : BLOCK_IO) && p->failed);
                    CHECK(buffer[1]==0xcc && !released);
                    CHECK(block_read(d,0,1,buffer,sector)==BLOCK_OFFLINE);
                } else {
                    CHECK(result==BLOCK_OK && buffer[0]==0xcc && buffer[AHCI_TRANSFER+1]==0xcc);
                    for (unsigned int i=0;i<AHCI_TRANSFER;++i) { CHECK(buffer[i+1]==(uint8_t)((64+i/sector)*17+(i%sector)*13+0x53)); }
                    CHECK(block_read(d,0,1,buffer,sector)==BLOCK_OK && block_read(d,d->blocks-1,1,buffer,sector)==BLOCK_OK);
                    CHECK(block_read(d,d->blocks-1,2,buffer,sector*2)==BLOCK_RANGE);
                    if (fault==GOOD) {
                        struct block_device *child=block_partition(d,"sata0p1",100,64); CHECK(child);
                        CHECK(block_read(child,63,1,buffer,sector)==BLOCK_OK && buffer[0]==(uint8_t)(163*17+0x53));
                        CHECK(block_retain(child)); ahci_shutdown(); CHECK(!h->cleaned && !released); block_release(child);
                        CHECK(storage_readtest() && has("Repeated LBA 0 bytes: IDENTICAL") && has("READ TEST PASS: sata0"));
                        unsigned int saved=issues; ahci_report(); CHECK(has("AHCI controllers: 1") && issues==saved);
                        for (unsigned int i=0;i<100;++i) { CHECK(block_read(d,64,1,buffer,sector)==BLOCK_OK); }
                    }
                }
            }
        }
        output_length=0;
        unsigned int diagnostic_reads=mmio_reads,diagnostic_writes=mmio_writes,diagnostic_issues=issues;
        ahci_diagnostic_report();
        CHECK(mmio_reads==diagnostic_reads && mmio_writes==diagnostic_writes && issues==diagnostic_issues);
        CHECK(has("AHCI cached diagnostics complete."));
        if (h->valid) {
            CHECK(has("Port 0") && has("PxSSTS=") && has("PxSIG=") && has("PxTFD=") && has("PxCMD=") && has("Reason:"));
            if (fault==NO_PORT) { CHECK(has("DET=0") && has("COMRESET: NOT ATTEMPTED") && has("IDENTIFY submitted: NO") && has("no device/link detected")); }
            if (fault==ATAPI) { CHECK(has("ATAPI (unsupported)") && has("COMRESET: SUCCEEDED") && has("IDENTIFY submitted: NO")); }
            if (fault==BAD_IDENTIFY) { CHECK(has("IDENTIFY submitted: YES; completion: OK") && has("zero LBA48 capacity")); }
            if (fault==LBA28) { CHECK(has("LBA48 unsupported")); }
            if (fault==IDENTIFY_TIMEOUT) { CHECK(has("completion: TIMEOUT") && has("completion timeout")); }
            if (fault==GOOD) { CHECK(has("Model: SATA") && has("capacity sectors=4294975488") && has("published SATA")); }
        }
        /* Even after teardown reporting cannot touch unmapped controller/DMA. */
        if (fault==LOST_MMIO) { /* Removed HBA: stop cannot establish quiesce. */ }
        cleanup(h);
        if (fault==STOP_STUCK || fault==IRQ_DISABLE || fault==IRQ_RELEASE || fault==LOST_MMIO) { CHECK(quarantined==allocated && !released && h->mapping.active); }
        else { CHECK(released==allocated && !quarantined && !h->mapping.active); }
        diagnostic_reads=mmio_reads; diagnostic_writes=mmio_writes;
        ahci_diagnostic_report(); CHECK(mmio_reads==diagnostic_reads && mmio_writes==diagnostic_writes);
        CHECK(!unsafe_release);
        CHECK(released+quarantined==allocated);
        for (unsigned int i=0;i<BLOCK_LIMIT;++i) { CHECK(!block_at(i)); }
        unsigned int saved=released+quarantined; cleanup(h); CHECK(saved==released+quarantined);
    } } }
    /* Diagnostic-only initialization failures, distinct from later read errors. */
    for (unsigned int test=0;test<9;++test) {
        const unsigned int errors[]={TASK_ERROR,ERROR_FIS,HOST_ERROR,SHORT_DMA,LINK_LOST};
        memset(hbas,0,sizeof(hbas)); memset(registers,0,sizeof(registers)); next_disk=0;
        allocated=released=quarantined=sleeps=wakes=reads=issues=0; ticks=0; interrupts_enabled=true;
        quiet=unsafe_release=issued=vanished=false; output_length=0; mode=1; sector=512;
        identify_fault=test<5; reset_link_fault=test==5; reset_busy_fault=test==6;
        fault=test<5 ? errors[test] : GOOD;
        *reg(0)=0x80300000; *reg(0x10)=0x10301; *reg(12)=1; *reg(0x128)=test==7 ? 4 : test==8 ? 2 : 0x103; *reg(0x124)=0x101;
        struct hba *h=&hbas[0]; h->used=true; CHECK(initialize(h) && !h->port[0].block);
        unsigned int saved_reads=mmio_reads,saved_writes=mmio_writes,saved_issues=issues;
        ahci_diagnostic_report(); CHECK(mmio_reads==saved_reads && mmio_writes==saved_writes && issues==saved_issues);
        if (test<5) { CHECK(has("IDENTIFY submitted: YES; completion: ERROR") && h->port[0].diagnostic.identify_irq); }
        if (test==0) { CHECK(has("interrupt task-file/link/HBA error") && h->port[0].diagnostic.identify_tfd==0x51); }
        if (test==1) { CHECK(has("error FIS or short DMA transfer") && h->port[0].diagnostic.identify_fis_status==0x51); }
        if (test==3) { CHECK(has("bytes=510")); }
        if (test==5) { CHECK(has("COMRESET: FAILED") && has("link did not reach DET=3/IPM=1")); }
        if (test==6) { CHECK(has("COMRESET: SUCCEEDED") && has("BSY/DRQ did not clear")); }
        if (test==7) { CHECK(has("PHY offline (DET=4)") && has("COMRESET: NOT ATTEMPTED")); }
        if (test==8) { CHECK(has("unsupported initial DET state") && has("IDENTIFY submitted: NO")); }
        cleanup(h); CHECK(!unsafe_release && released==allocated);
    }
    identify_fault=reset_busy_fault=false;
    /* Five real-hardware reset/recovery scenarios across all IRQ modes. */
    for (mode=1;mode<=4;mode*=2) { for (unsigned int test=0;test<5;++test) {
        memset(hbas,0,sizeof(hbas)); memset(registers,0,sizeof(registers)); memset(reset_count,0,sizeof(reset_count)); next_disk=0;
        allocated=released=quarantined=sleeps=wakes=reads=issues=0; ticks=0; interrupts_enabled=true;
        quiet=unsafe_release=issued=vanished=false; output_length=0; sector=512;
        reset_link_fault=test==1; fault=test==3 ? ATAPI : GOOD; drop_ports=test==2 ? 0 : 1;
        *reg(0)=0x80300002; *reg(0x10)=0x10301; *reg(12)=test==4 ? 7 : 1;
        *reg(0x128)=test==2 ? 0 : 0x133; *reg(0x124)=test==2 ? 0 : 0x101; *reg(0x120)=0x50;
        if (test==4) { *reg(0x1a8)=0x133; *reg(0x1a4)=0x101; *reg(0x1a0)=0x50; }
        struct hba *h=&hbas[0]; h->used=true; CHECK(initialize(h));
        struct sata_port *p=&h->port[0];
        CHECK(ticks<1100 && !unsafe_release);
        if (test==2) { CHECK(!p->block && !allocated && !issues && !reset_count[0] && ticks<10); }
        else {
            CHECK(p->diagnostic.initial.ssts==0x133 && p->diagnostic.post_reset_ssts==0);
            CHECK(p->diagnostic.link_lost && p->diagnostic.recovery && p->diagnostic.reset_attempted && reset_count[0]==1);
            if (test==1) { CHECK(!p->block && !p->diagnostic.identify_submitted && !p->diagnostic.reset_succeeded && ticks>=500); }
            else if (test==3) { CHECK(!p->block && p->diagnostic.reset_succeeded && !p->diagnostic.identify_submitted); }
            else { CHECK(p->block && p->diagnostic.identify_result==BLOCK_OK && p->diagnostic.parsed && (p->diagnostic.final.ssts&0xf0f)==0x103); }
        }
        if (test==4) {
            CHECK(h->port[1].block && !h->port[1].diagnostic.recovery && reset_count[1]==1);
            CHECK(!h->port[2].block && !reset_count[2] && !h->port[2].diagnostic.reset_attempted);
            CHECK(issues==2 && allocated==70);
        }
        unsigned int saved_reads=mmio_reads,saved_writes=mmio_writes;
        ahci_diagnostic_report(); CHECK(mmio_reads==saved_reads && mmio_writes==saved_writes);
        if (test!=2) { CHECK(has("Post-reset link lost: YES; recovery from pre-reset presence: YES")); }
        if (test==0 || test==4) { CHECK(has("completion: OK (BLOCK_OK)") && has("Published device: sata0")); }
        cleanup(h); CHECK(!unsafe_release && released==allocated && !quarantined);
    } }
    drop_ports=0; identify_fault=reset_link_fault=reset_busy_fault=false;
    return 0;
}

__declspec(dllexport) int ahci_write_validate(void)
{
    uint8_t identify[512]; struct ata_identity parsed;
    sector=512; fault=GOOD; writable_test=true; large_capacity=false;
    identify_data(identify); putword(identify,84,0x4100);
    putword(identify,108,0x5001); putword(identify,109,0x2345); putword(identify,110,0x6789); putword(identify,111,0xabcd);
    CHECK(ata_identify_parse(identify,&parsed) && parsed.wwn_present && parsed.wwn==UINT64_C(0x500123456789abcd));
    putword(identify,84,0x0100); CHECK(ata_identify_parse(identify,&parsed) && !parsed.wwn_present);
    /* Exercise the real full-width hardware serial, ATA word order and NUL.
     * Poison output first so termination cannot depend on prior zeroes. */
    const char exact_serial[]="7FEF070A0C0800285881";
    CHECK(sizeof(exact_serial)==21);
    for (unsigned int i=0;i<20;i+=2) { putword(identify,10+i/2,(uint16_t)(((uint8_t)exact_serial[i]<<8)|(uint8_t)exact_serial[i+1])); }
    memset(&parsed,0xa5,sizeof(parsed)); CHECK(ata_identify_parse(identify,&parsed));
    CHECK(!memcmp(parsed.serial,exact_serial,sizeof(exact_serial)));
    /* Independent literal DMA fixture: high-byte-first ATA string, little-endian words.
     * Physical raw ATA IDENTIFY capture verified on the target PC. */
    const uint8_t observed_raw[20]={0x46,0x37,0x46,0x45,0x37,0x30,0x41,0x30,0x43,0x30,
                                  0x38,0x30,0x30,0x30,0x38,0x32,0x38,0x35,0x31,0x38};
    memcpy(identify+20,observed_raw,sizeof(observed_raw));
    CHECK(ata_identify_parse(identify,&parsed));
    CHECK(!memcmp(parsed.serial,"7FEF070A0C0800285881",21));
    struct ata_serial_comparison hypothesis=ata_serial_compare("7FEE070A0C0800285881",parsed.serial);
    CHECK(ata_serial_compare(exact_serial,parsed.serial).match);
    CHECK(!hypothesis.match && hypothesis.lengths_equal && hypothesis.stop_index==3);
    CHECK((uint8_t)"7FEE070A0C0800285881"[3]==0x45 && (uint8_t)parsed.serial[3]==0x46);
    CHECK(hypothesis.expected_length==20 && hypothesis.observed_length==20);
    /* Restore the verified canonical fixture for the remaining comparison regressions. */
    for (unsigned int i=0;i<20;i+=2) {putword(identify,10+i/2,(uint16_t)(((uint8_t)exact_serial[i]<<8)|(uint8_t)exact_serial[i+1]));}
    CHECK(ata_identify_parse(identify,&parsed));
    struct ata_serial_comparison sc=ata_serial_compare(exact_serial,parsed.serial);
    CHECK(sc.match && sc.stop_index==20 && sc.expected_length==20 && sc.observed_length==20);
    CHECK(sc.within_capacity && sc.expected_nul && sc.observed_nul);
    for (unsigned int i=0;i<20;++i) {
        char changed[21]; memcpy(changed,exact_serial,21); changed[i]^=1;
        sc=ata_serial_compare(exact_serial,changed); CHECK(!sc.match && sc.stop_index==i && sc.lengths_equal);
    }
    parsed.serial[20]='X'; sc=ata_serial_compare(exact_serial,parsed.serial);
    CHECK(!sc.match && sc.expected_nul && !sc.observed_nul && sc.stop_index==20);
    for (unsigned int i=0;i<10;++i) { putword(identify,10+i,0x2020); }
    putword(identify,10,0x4142); memset(&parsed,0xa5,sizeof(parsed)); CHECK(ata_identify_parse(identify,&parsed));
    CHECK(parsed.serial[0]=='A' && parsed.serial[1]=='B' && parsed.serial[2]==0);
    CHECK(ata_serial_compare("AB",parsed.serial).match);
    CHECK(!ata_serial_compare("A",parsed.serial).match && !ata_serial_compare("ABC",parsed.serial).match);
    putword(identify,10,0x4100); CHECK(ata_identify_parse(identify,&parsed));
    CHECK(parsed.serial[0]=='A' && parsed.serial[1]=='?' && !ata_serial_compare("A",parsed.serial).match);
    struct ata_identity id={.blocks=UINT64_C(468862128),.sector_size=512,.flush_ext=true};
    memcpy(id.model,"Patriot Burst",14); memcpy(id.serial,"TEST-EXACT-SERIAL",18); CHECK(ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",false,0));
    CHECK(!ata_physical_write_target_valid(&id,"",false,0));
    CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIA",false,0));
    CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL2",false,0));
    id.wwn_present=true; id.wwn=UINT64_C(0x500123456789abcd);
    CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",false,0));
    CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",true,id.wwn+1));
    CHECK(ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",true,id.wwn));
    id.wwn_present=false;
    CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",true,id.wwn));
    id.blocks++; CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",false,0)); id.blocks--;
    id.sector_size=4096; CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",false,0)); id.sector_size=512;
    id.flush_ext=false; CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",false,0)); id.flush_ext=true;
    memcpy(id.model,"TOSHIBA HDWD120",15); CHECK(!ata_physical_write_target_valid(&id,"TEST-EXACT-SERIAL",false,0));
    writable_test=true; sector=512; mode=4; large_capacity=false;
    unsigned int faults[]={GOOD,TIMEOUT,TASK_ERROR,ERROR_FIS,HOST_ERROR,SHORT_DMA,LINK_LOST,LOST_AE,LOST_MMIO,STOP_STUCK,IRQ_DISABLE,IRQ_RELEASE};
    for (unsigned int flush=0;flush<2;++flush) { for (unsigned int i=0;i<sizeof(faults)/sizeof(faults[0]);++i) {
        fault=GOOD; memset(hbas,0,sizeof(hbas)); memset(registers,0,sizeof(registers)); initialized=false; next_disk=0;
        allocated=released=quarantined=sleeps=wakes=reads=issues=0; ticks=0; interrupts_enabled=true;
        quiet=unsafe_release=issued=vanished=false; output_length=0;
        *reg(0)=(1u<<31)|0x300000; *reg(0x10)=0x10301; *reg(12)=1; *reg(0x24)=1; *reg(0x28)=0x11; *reg(0x128)=0x103; *reg(0x124)=0x101;
        struct hba *h=&hbas[0]; h->used=true; CHECK(initialize(h)); struct sata_port *p=&h->port[0];
        CHECK(p->block && p->block->flushable); uint8_t buffer[512]; memset(buffer,0x5a,512);
        unsigned int before=issues;
        p->busy=true; CHECK(block_write(p->block,64,1,buffer,512)==BLOCK_BUSY && issues==before); p->busy=false;
        fault=faults[i]>=STOP_STUCK ? GOOD : faults[i]; enum block_result r=flush ? block_flush(p->block) : block_write(p->block,64,1,buffer,512);
        CHECK(r==(fault==GOOD ? BLOCK_OK : BLOCK_WRITE_UNKNOWN) && issues==before+1);
        if (!flush) { CHECK(!memcmp(p->bounce.address,buffer,512)); }
        if (p->failed) { CHECK(block_write(p->block,64,1,buffer,512)==BLOCK_OFFLINE && issues==before+1); }
        fault=faults[i]>=STOP_STUCK ? faults[i] : GOOD; cleanup(h); CHECK(!unsafe_release && allocated==released+quarantined);
        if (fault!=GOOD) { CHECK(quarantined==allocated && !released); }
    } }
    writable_test=false; return 0;
}
