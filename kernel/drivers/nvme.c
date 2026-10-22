#include <seyrix/nvme.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/dma.h>
#include <seyrix/sync.h>
#include <seyrix/scheduler.h>
#include <seyrix/time.h>
#include <seyrix/log.h>
#include <seyrix/memory.h>
#include <seyrix/gpt.h>
#include <seyrix/framebuffer.h>
#include <seyrix/tty.h>
#define MMIO UINT64_C(0xffffffffae000000)
#ifndef SEYRIX_NVME_IRQ
#define SEYRIX_NVME_IRQ PCI_IRQ_DEFAULT
#endif
struct command { uint32_t word[16]; };
struct completion { uint32_t result,reserved; uint16_t sqhead,sqid,cid,status; };
_Static_assert(sizeof(struct command)==64,"NVMe SQ entry");
_Static_assert(sizeof(struct completion)==16,"NVMe CQ entry");
struct queue {
    struct dma_region sq,cq;
    unsigned int id,depth,tail,head,phase;
    uint16_t next_cid,cid,status;
    uint32_t result;
    bool outstanding,done;
    uint64_t waiter,deadline;
};
struct controller;
struct namespace { struct controller *controller; uint32_t id; struct block_device *block; };
struct controller {
    struct pci_device pci; struct pci_bar bar; struct pci_mapping mapping; struct pci_irq *irq;
    struct nvme_caps caps; struct queue admin,io;
    struct dma_region identify,list,bounce;
    struct namespace ns[NVME_NAMESPACES]; unsigned int ns_count,index,max_transfer;
    uint32_t version,nn; uint16_t oncs; uint8_t mdts;
    bool used,failed,busy,stopping,enabled,io_cq,io_sq,volatile_cache;
    const char *stage;
    enum block_result failure;
    uint64_t interrupts,commands;
};
static struct controller controllers[NVME_CONTROLLERS];
static bool initialized;
/* Opt-in physical boot trace; queue/IRQ ownership and completion stay unchanged. */
static void diagnostic(const char *text)
{
#if SEYRIX_NVME_DIAGNOSTIC
    log_text(text);
    irq_state flags=arch_irq_save();
    while (*text) { framebuffer_console_put(*text++); }
    arch_irq_restore(flags);
#else
    (void)text;
#endif
}
static void checkpoint(struct controller *c,const char *stage,const char *status)
{
    if (c) { c->stage=stage; }
    diagnostic("NVMe: ");
    if (c) { char id[3]={(char)('0'+c->index),' ',0}; diagnostic(id); }
    diagnostic(stage); diagnostic(" - "); diagnostic(status); diagnostic("\n");
}
static uint32_t rd(struct controller *c,unsigned int offset) { return *(volatile uint32_t *)(c->mapping.pointer+offset); }
static void wr(struct controller *c,unsigned int offset,uint32_t value) { *(volatile uint32_t *)(c->mapping.pointer+offset)=value; }
static void wr64(struct controller *c,unsigned int offset,uint64_t value) { *(volatile uint64_t *)(c->mapping.pointer+offset)=value; }
static uint64_t get64(const uint8_t *p) { uint64_t n=0; for (unsigned int i=0;i<8;++i) { n|=(uint64_t)p[i]<<(8*i); } return n; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)get64((const uint8_t[8]){p[0],p[1],p[2],p[3],0,0,0,0}); }
static void doorbell(struct controller *c,struct queue *q,bool cq,unsigned int value)
{
    __asm__ volatile("sfence" : : : "memory"); wr(c,0x1000+(2*q->id+(cq?1:0))*c->caps.stride,value);
}
static void fail(struct controller *c,const char *reason)
{
    if (!c->failed) { log_text("NVMe failed: "); log_text(reason); log_text("\n"); }
    checkpoint(c,c->stage ? c->stage : "controller","FAIL");
    diagnostic("NVMe failure: "); diagnostic(reason); diagnostic("\n");
    c->failed=true;
    for (unsigned int i=0;i<c->ns_count;++i) { if (c->ns[i].block) { block_offline(c->ns[i].block); } }
    if (!c->failure) { c->failure=BLOCK_IO; }
    if (c->mapping.active) { wr(c,0x0c,1); wr(c,0x14,rd(c,0x14)&~1u); }
    struct queue *queues[2]={&c->admin,&c->io};
    for (unsigned int i=0;i<2;++i) { if (queues[i]->waiter) { (void)thread_wake(queues[i]->waiter); } }
}
static void consume(struct controller *c,struct queue *q)
{
    if (!q->cq.physical || !q->depth || c->failed) { return; }
    volatile struct completion *entries=q->cq.address;
    for (unsigned int i=0;i<q->depth;++i) {
        volatile struct completion *e=&entries[q->head]; uint16_t status=e->status;
        if ((status&1)!=q->phase) { break; }
        __asm__ volatile("lfence" : : : "memory");
        if (!q->outstanding || e->cid!=q->cid || e->sqid!=q->id || e->sqhead>=q->depth) {
            if (++q->head==q->depth) { q->head=0; q->phase^=1; }
            doorbell(c,q,true,q->head); fail(c,"invalid completion ownership/CID"); return;
        }
        q->result=e->result; q->status=(uint16_t)(status>>1); q->outstanding=false; q->done=true;
        if (++q->head==q->depth) { q->head=0; q->phase^=1; }
        doorbell(c,q,true,q->head);
        if (q->waiter) { (void)thread_wake(q->waiter); }
    }
}
static void interrupt(void *context)
{
    struct controller *c=context; ++c->interrupts;
    if (rd(c,0x1c)&2) { fail(c,"fatal CSTS"); }
    consume(c,&c->admin); consume(c,&c->io);
}
void nvme_tick(void)
{
    for (unsigned int i=0;i<NVME_CONTROLLERS;++i) {
        struct controller *c=&controllers[i]; if (!c->used || !c->mapping.active || c->failed) { continue; }
        struct queue *queues[2]={&c->admin,&c->io};
        for (unsigned int j=0;j<2;++j) {
            struct queue *q=queues[j];
            if (q->outstanding && kernel_ticks()>=q->deadline) {
                if (rd(c,0x1c)&2) { fail(c,"fatal CSTS without completion interrupt"); }
                else { c->failure=BLOCK_TIMEOUT; fail(c,"completion timeout; DMA retained until quiesce"); }
            }
        }
    }
}
static bool ready(struct controller *c,bool set)
{
    uint64_t deadline=kernel_ticks()+c->caps.timeout_ticks;
    /* Controller transitions only: bounded polling with scheduler yield. */
    for (unsigned int attempts=0;attempts<1000000;++attempts) {
        uint32_t status=rd(c,0x1c);
        if ((status&1)==(set?1u:0u)) {
            if (set && (status&2)) { checkpoint(c,c->stage ? c->stage : "RDY", "FAIL fatal CSTS"); return false; }
            return true;
        }
        if ((set && (status&2)) || kernel_ticks()>=deadline) {
            checkpoint(c,c->stage ? c->stage : "RDY",(status&2) && set ? "FAIL fatal CSTS" : "TIMEOUT RDY"); return false;
        }
        thread_yield();
    }
    checkpoint(c,c->stage ? c->stage : "RDY","TIMEOUT RDY poll bound");
    return false;
}
static bool allocate_queue(struct queue *q,unsigned int id,unsigned int depth)
{
    q->id=id; q->depth=depth; q->phase=1;
    return dma_alloc_pages(&q->sq,1) && dma_alloc_pages(&q->cq,1);
}
static enum block_result submit(struct controller *c,struct queue *q,struct command cmd,uint32_t *result)
{
    if (!arch_irq_enabled() || irq_in_dispatch()) { return BLOCK_INVALID; }
    irq_state flags=arch_irq_save();
    if (c->failed || c->stopping) { arch_irq_restore(flags); return BLOCK_IO; }
    if (q->outstanding) { arch_irq_restore(flags); return BLOCK_BUSY; }
    q->cid=q->next_cid++; cmd.word[0]|=(uint32_t)q->cid<<16;
    q->done=false; q->outstanding=true; q->waiter=thread_current_id();
    q->deadline=kernel_ticks()+c->caps.timeout_ticks; ++c->commands;
    ((struct command *)q->sq.address)[q->tail]=cmd;
    q->tail=(q->tail+1)%q->depth; doorbell(c,q,false,q->tail);
    while (!q->done && !c->failed) { thread_block_locked(); }
    q->waiter=0;
    enum block_result r=c->failed ? c->failure : (q->status ? BLOCK_IO : BLOCK_OK);
    if (r!=BLOCK_OK) { checkpoint(c,c->stage ? c->stage : "command",r==BLOCK_TIMEOUT ? "TIMEOUT command completion" : "FAIL command completion"); }
    if (q->status && q->done) { log_hex("NVMe command error status: ",q->status); }
    if (result && r==BLOCK_OK) { *result=q->result; }
    arch_irq_restore(flags); return r;
}
static struct command command(uint8_t opcode,uint32_t nsid,uint64_t prp)
{
    struct command cmd={0}; cmd.word[0]=opcode; cmd.word[1]=nsid; cmd.word[6]=(uint32_t)prp; cmd.word[7]=(uint32_t)(prp>>32); return cmd;
}
static bool identify(struct controller *c,uint32_t nsid,uint32_t cns)
{
    memset(c->identify.address,0,4096); struct command cmd=command(6,nsid,c->identify.device_address); cmd.word[10]=cns;
    return submit(c,&c->admin,cmd,0)==BLOCK_OK;
}
static void text_field(const char *label,const uint8_t *p,unsigned int count)
{
    char text[41]; if (count>40) { count=40; }
    while (count && (p[count-1]==' ' || !p[count-1])) { --count; }
    for (unsigned int i=0;i<count;++i) { text[i]=p[i]>=32 && p[i]<=126 ? (char)p[i] : '?'; } text[count]=0;
    log_text(label); log_text(text); log_text("\n");
}
static enum block_result transfer_blocks(void *context,uint64_t lba,uint32_t count,void *buffer,size_t length,bool writing)
{
    struct namespace *n=context; struct controller *c=n->controller;
    if (!arch_irq_enabled() || irq_in_dispatch() || !count || length>c->max_transfer || count>65536) { return BLOCK_INVALID; }
    irq_state flags=arch_irq_save();
    if (c->busy || c->io.outstanding || c->failed) { arch_irq_restore(flags); return c->failed ? BLOCK_IO : BLOCK_BUSY; }
    c->busy=true; arch_irq_restore(flags);
    uint64_t prp1,prp2;
    enum block_result r=BLOCK_INVALID;
    if (nvme_prp(c->bounce.device_address,length,c->list.device_address,c->list.address,512,&prp1,&prp2)) {
        if (writing) { memcpy(c->bounce.address,buffer,length); }
        struct command cmd=command(writing ? 1 : 2,n->id,prp1); cmd.word[8]=(uint32_t)prp2; cmd.word[9]=(uint32_t)(prp2>>32);
        cmd.word[10]=(uint32_t)lba; cmd.word[11]=(uint32_t)(lba>>32); cmd.word[12]=count-1;
        uint64_t issued=c->commands;
        r=submit(c,&c->io,cmd,0);
        if (writing && r!=BLOCK_OK && c->commands!=issued) { r=BLOCK_WRITE_UNKNOWN; }
        if (r==BLOCK_OK && !writing) { memcpy(buffer,c->bounce.address,length); }
    }
    flags=arch_irq_save(); c->busy=false; arch_irq_restore(flags); return r;
}
static enum block_result read_blocks(void *c,uint64_t l,uint32_t n,void *b,size_t z)
{ return transfer_blocks(c,l,n,b,z,false); }
static enum block_result write_blocks(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{ return transfer_blocks(c,l,n,(void *)b,z,true); }
static enum block_result flush_blocks(void *context)
{
    struct namespace *n=context; struct controller *c=n->controller;
    irq_state f=arch_irq_save();
    if (c->busy || c->io.outstanding || c->failed) { arch_irq_restore(f); return c->failed ? BLOCK_OFFLINE : BLOCK_BUSY; }
    c->busy=true; arch_irq_restore(f);
    uint64_t issued=c->commands;
    enum block_result r=submit(c,&c->io,command(0,n->id,0),0);
    if (r!=BLOCK_OK && c->commands!=issued) { r=BLOCK_WRITE_UNKNOWN; }
    if(r!=BLOCK_OK)block_error_set(n->block,BLOCK_OP_NVME_FLUSH,r,c->io.status,0,c->failure==BLOCK_TIMEOUT?c->caps.timeout_ticks:0,
        c->failure==BLOCK_TIMEOUT?"NVMe Flush completion timed out":r==BLOCK_WRITE_UNKNOWN?"NVMe Flush completion was ambiguous":"NVMe Flush failed before submission");
    f=arch_irq_save(); c->busy=false; arch_irq_restore(f); return r;
}
static void unpublish(struct controller *c)
{
    irq_state f=arch_irq_save();
    for (unsigned int i=BLOCK_LIMIT;i>0;--i) {
        struct block_device *d=block_at(i-1);
        if (!d) { continue; }
        for (unsigned int j=0;j<c->ns_count;++j) { if (d->parent==c->ns[j].block) { (void)block_unregister(d); } }
    }
    for (unsigned int i=0;i<c->ns_count;++i) { if (c->ns[i].block) { (void)block_unregister(c->ns[i].block); c->ns[i].block=0; } }
    arch_irq_restore(f);
}
static void cleanup(struct controller *c)
{
    unpublish(c);
    if (c->mapping.active && c->enabled && !c->failed) {
        struct command cmd=command(0,0,0); cmd.word[10]=1;
        if (c->io_sq) { (void)submit(c,&c->admin,cmd,0); }
        cmd.word[0]=4;
        if (c->io_cq && !c->failed) { (void)submit(c,&c->admin,cmd,0); }
    }
    bool quiet=true;
    if (c->mapping.active) {
        checkpoint(c,"cleanup EN clear/RDY clear","BEGIN");
        wr(c,0x14,rd(c,0x14)&~1u); quiet=ready(c,false);
        checkpoint(c,"cleanup EN clear/RDY clear",quiet ? "OK" : "FAIL/TIMEOUT");
    }
    if (c->irq) {
        if (pci_interrupt_disable(c->irq) && pci_release_interrupt(c->irq)) { c->irq=0; }
        else { quiet=false; }
    }
    /* Disable bus mastering even on a failed reset, but don't infer DMA quiesce. */
    pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));
    if (pci_read(c->pci,4)&4u) { quiet=false; }
    struct dma_region *regions[]={&c->admin.sq,&c->admin.cq,&c->io.sq,&c->io.cq,&c->identify,&c->list,&c->bounce};
    bool dma_quiet=quiet;
    if (dma_quiet) {
        for (unsigned int i=0;i<7;++i) {
            if (regions[i]->physical && regions[i]->ownership==DMA_OWNERSHIP_DEVICE &&
                !dma_device_quiesced(regions[i])) { dma_quiet=false; }
        }
    }
    if (dma_quiet) {
        for (unsigned int i=0;i<7;++i) {
            if (regions[i]->physical && !dma_release(regions[i])) { dma_quiet=false; }
        }
    }
    if (!dma_quiet) {
        quiet=false;
        for (unsigned int i=0;i<7;++i) { dma_quarantine(regions[i]); }
    }
    if (quiet && c->mapping.active) { (void)pci_unmap_bar(&c->mapping); }
    c->enabled=false; c->failed=true;
    checkpoint(c,"cleanup",quiet ? "OK resources released" : "FAIL uncertain DMA quarantined");
    log_text(quiet ? "NVMe resources: quiesced and released.\n" : "NVMe resources: uncertain DMA quarantined.\n");
}
static bool initialize(struct controller *c)
{
    checkpoint(c,"inherited controller quiesce","BEGIN");
    /* Mask inherited firmware IRQs and stop bus mastering before BAR probing;
     * the generic BAR helper must not restore an active firmware DMA command. */
    pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));
    if (!pci_interrupt_quiesce(c->pci)) { return false; }
    checkpoint(c,"inherited controller quiesce","OK");
    checkpoint(c,"BAR mapping","BEGIN");
    if (!pci_probe_bar_size(c->pci,0,&c->bar) ||
        c->bar.io || !c->bar.base || (c->bar.base&4095) || c->bar.size<0x1008) { return false; }
    pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x402u)&~4u));
    if (!pci_map_bar(c->pci,0,&c->bar,0,4096,MMIO+c->index*0x100000,&c->mapping)) { return false; }
    checkpoint(c,"BAR mapping","OK initial window");
    checkpoint(c,"CAP/VS validation","BEGIN");
    uint64_t cap=*(volatile uint64_t *)c->mapping.pointer; c->version=rd(c,8);
    if (!nvme_validate_cap(cap,c->version,&c->caps)) { log_text("NVMe rejected CAP/page size/version.\n"); return false; }
    checkpoint(c,"CAP/VS validation","OK");
    checkpoint(c,"BAR mapping doorbells","BEGIN");
    uint64_t length=0x1000+4ull*c->caps.stride;
    if (length>c->bar.size || length>0x80000) { return false; }
    if (!pci_unmap_bar(&c->mapping) || !pci_map_bar(c->pci,0,&c->bar,0,length,MMIO+c->index*0x100000,&c->mapping)) { return false; }
    checkpoint(c,"BAR mapping doorbells","OK");
    log_hex("NVMe PCI segment: ",c->pci.segment); log_hex("NVMe PCI BDF: ",((uint64_t)c->pci.bus<<8)|((uint64_t)c->pci.device<<3)|c->pci.function);
    log_hex("NVMe version: ",c->version); log_hex("NVMe CAP: ",cap);
    checkpoint(c,"EN clear/RDY clear","BEGIN");
    wr(c,0x14,rd(c,0x14)&~1u);
    if (!ready(c,false)) { return false; }
    checkpoint(c,"EN clear/RDY clear","OK");
    checkpoint(c,"admin queue allocation","BEGIN");
    if (!allocate_queue(&c->admin,0,c->caps.depth) || !allocate_queue(&c->io,1,c->caps.depth) ||
        !dma_alloc_pages(&c->identify,1) || !dma_alloc_pages(&c->list,1) || !dma_alloc_pages(&c->bounce,NVME_TRANSFER/4096)) { return false; }
    struct dma_region *dma_regions[]={&c->admin.sq,&c->admin.cq,&c->io.sq,&c->io.cq,&c->identify,&c->list,&c->bounce};
    for (unsigned int i=0;i<7;++i) {
        if (!dma_device_publish(dma_regions[i])) { return false; }
    }
    checkpoint(c,"admin queue allocation","OK");
    checkpoint(c,"IRQ allocation","BEGIN");
    struct pci_mmio_range excluded={c->bar.base,length};
    if (!pci_request_interrupt_ex(c->pci,interrupt,c,SEYRIX_NVME_IRQ,&excluded,1,&c->irq)) { return false; }
    checkpoint(c,"IRQ allocation","OK");
    checkpoint(c,"admin queue programming","BEGIN");
    wr(c,0x24,(c->caps.depth-1)|((c->caps.depth-1)<<16)); wr64(c,0x28,c->admin.sq.device_address); wr64(c,0x30,c->admin.cq.device_address);
    pci_command(c->pci,(uint16_t)(pci_read(c->pci,4)|6));
    checkpoint(c,"admin queue programming","OK");
    checkpoint(c,"IRQ enable","BEGIN");
    if (!pci_interrupt_enable(c->irq)) { return false; }
    wr(c,0x10,1); /* INTMC unmask vector zero (ignored for MSI-X). */
    checkpoint(c,"IRQ enable","OK");
    checkpoint(c,"EN set/RDY set","BEGIN");
    c->enabled=true; wr(c,0x14,1u|(6u<<16)|(4u<<20));
    if (!ready(c,true)) { return false; }
    checkpoint(c,"EN set/RDY set","OK");
    log_text("NVMe IRQ: "); enum pci_irq_mode mode=pci_interrupt_mode(c->irq);
    log_text(mode==PCI_IRQ_MSIX ? "MSI-X\n" : mode==PCI_IRQ_MSI ? "MSI\n" : "INTx\n");
    log_hex("NVMe IRQ vector: ",pci_interrupt_vector(c->irq));
    checkpoint(c,"Identify Controller","BEGIN");
    if (!identify(c,0,1)) { return false; }
    uint8_t *p=c->identify.address;
    text_field("  serial: ",p+4,20); text_field("  model: ",p+24,40); text_field("  firmware: ",p+64,8);
    c->volatile_cache=(p[525]&1)!=0; c->mdts=p[77]; c->nn=get32(p+516); c->oncs=(uint16_t)(p[520]|((uint16_t)p[521]<<8));
    if (!c->nn || (p[512]&15)>6 || (p[512]>>4)<6 || (p[513]&15)>4 || (p[513]>>4)<4) { return false; }
    checkpoint(c,"Identify Controller","OK");
    c->max_transfer=NVME_TRANSFER;
    if (c->mdts && c->mdts<6) { unsigned int maximum=4096u<<c->mdts; if (maximum<c->max_transfer) { c->max_transfer=maximum; } }
    checkpoint(c,"I/O queue setup","BEGIN");
    struct command cmd=command(9,0,0); cmd.word[10]=7; uint32_t result;
    if (submit(c,&c->admin,cmd,&result)!=BLOCK_OK) { return false; }
    cmd=command(5,0,c->io.cq.device_address); cmd.word[10]=1|((c->caps.depth-1)<<16); cmd.word[11]=3; /* PC + IEN, IV=0 */
    if (submit(c,&c->admin,cmd,0)!=BLOCK_OK) { return false; } c->io_cq=true;
    cmd=command(1,0,c->io.sq.device_address); cmd.word[10]=1|((c->caps.depth-1)<<16); cmd.word[11]=1|(1u<<16);
    if (submit(c,&c->admin,cmd,0)!=BLOCK_OK) { return false; } c->io_sq=true;
    checkpoint(c,"I/O queue setup","OK");
    checkpoint(c,"namespace discovery","BEGIN");
    uint32_t ids[NVME_NAMESPACES]; unsigned int count=0;
    if (c->version>=0x10100) {
        if (!identify(c,0,2)) { return false; }
        p=c->identify.address; uint32_t previous=0;
        for (unsigned int i=0;i<1024;++i) {
            uint32_t id=get32(p+4*i); if (!id) { break; }
            if (id<=previous || id==UINT32_MAX || count==NVME_NAMESPACES) { return false; }
            ids[count++]=id; previous=id;
        }
        if (count>c->nn) { return false; }
    } else {
        if (c->nn>NVME_NAMESPACES) { return false; }
        for (unsigned int i=0;i<c->nn;++i) { ids[count++]=i+1; }
    }
    for (unsigned int i=0;i<count;++i) {
        checkpoint(c,"namespace Identify","BEGIN");
        if (!identify(c,ids[i],0)) { return false; }
        struct nvme_namespace_info info;
        if (!nvme_namespace_parse(c->identify.address,&info)) { log_hex("NVMe unsupported namespace: ",ids[i]); checkpoint(c,"namespace Identify","SKIP unsupported format"); continue; }
        checkpoint(c,"namespace Identify","OK");
        checkpoint(c,"block registration","BEGIN");
        struct namespace *n=&c->ns[c->ns_count]; n->controller=c; n->id=ids[i];
        char name[BLOCK_NAME]={'n','v','m','e',(char)('0'+c->index),'n',0}; unsigned int at=6,k=0; char digits[10]; uint32_t id=ids[i];
        do { digits[k++]=(char)('0'+id%10); id/=10; } while (id); while (k) { name[at++]=digits[--k]; } name[at]=0;
        irq_state flags=arch_irq_save(); n->block=block_register(name,info.block_size,info.blocks,read_blocks,n); if (n->block && !(((uint8_t *)c->identify.address)[99]&1)) {
            (void)block_set_writable(n->block,write_blocks,c->volatile_cache ? flush_blocks : 0);
            (void)block_set_durability(n->block,BLOCK_DRIVER_NVME,c->volatile_cache?BLOCK_DURABILITY_FLUSH:BLOCK_DURABILITY_WRITE_THROUGH,c->volatile_cache?BLOCK_OP_NVME_FLUSH:BLOCK_OP_NONE); } arch_irq_restore(flags);
        if (!n->block) { return false; } ++c->ns_count;
        checkpoint(c,"block registration","OK");
        log_text("NVMe namespace: "); log_text(name); log_text("\n"); log_hex("  blocks: ",info.blocks); log_hex("  block size: ",info.block_size); log_hex("  capacity bytes: ",n->block->bytes);
    }
    if (!c->ns_count) { checkpoint(c,"namespace discovery","FAIL no supported namespaces"); return false; }
    checkpoint(c,"namespace discovery","OK");
    log_hex("NVMe queue depth: ",c->caps.depth); return true;
}
static bool visit(struct pci_device d,uint32_t class_code,void *context)
{
    (void)context; if (class_code!=0x010802) { return true; }
    unsigned int i; for (i=0;i<NVME_CONTROLLERS && controllers[i].used;++i) { }
    checkpoint(0,"PCI NVMe discovery","OK controller found");
    if (i==NVME_CONTROLLERS) { checkpoint(0,"PCI NVMe discovery","SKIP controller limit"); log_text("NVMe controller limit reached.\n"); return true; }
    struct controller *c=&controllers[i]; c->used=true; c->index=i; c->pci=d;
    if (!initialize(c)) { fail(c,"initialization rejected"); cleanup(c); } return true;
}
void nvme_init(void)
{
    if (initialized) { return; } initialized=true;
#if SEYRIX_NVME_DISABLE
    checkpoint(0,"storage completion","SKIP NVMe disabled at build time");
    return;
#endif
    checkpoint(0,"storage initialization","BEGIN");
    checkpoint(0,"PCI NVMe discovery","BEGIN");
    pci_enumerate(visit,0);
    checkpoint(0,"PCI NVMe discovery","OK enumeration complete");
    bool found=false,failed=false;
    for (unsigned int i=0;i<NVME_CONTROLLERS;++i) { found |= controllers[i].used; failed |= controllers[i].used && controllers[i].failed; }
    if (!found) { checkpoint(0,"PCI NVMe discovery","SKIP no NVMe controller"); }
#ifndef SEYRIX_PHYSICAL_WRITE
    static struct gpt_table table;
    for (unsigned int i=0;i<NVME_CONTROLLERS;++i) {
        struct controller *c=&controllers[i]; if (!c->used || c->failed) { continue; }
        for (unsigned int j=0;j<c->ns_count;++j) {
            checkpoint(c,"GPT scan","BEGIN");
            enum gpt_result r=gpt_scan(c->ns[j].block,&table);
            if (c->failed) { checkpoint(c,"GPT scan","FAIL controller"); failed=true; cleanup(c); break; }
            if (r==GPT_OK) { r=gpt_publish(c->ns[j].block,&table); }
            checkpoint(c,"GPT scan",r==GPT_OK ? "OK" : r==GPT_NONE ? "SKIP no GPT" : "FAIL rejected GPT");
            if (r!=GPT_OK && r!=GPT_NONE) { failed=true; }
            if (r!=GPT_OK && r!=GPT_NONE) { log_text("GPT rejected: "); log_text(c->ns[j].block->name); log_text("\n"); }
        }
    }
#endif
    checkpoint(0,"storage completion","BEGIN");
    checkpoint(0,"storage completion",failed ? "FAIL completed with errors" : "OK");
}
static bool shutdown_poll(struct controller *c,uint32_t mask,uint32_t value)
{
    for (unsigned int i=0;i<10000000u;++i) {
        uint32_t status=rd(c,0x1c);
        if (status==UINT32_MAX) { return false; }
        if ((status&mask)==value) { return true; }
        __asm__ volatile("pause":::"memory");
    }
    return false;
}
static void shutdown_quarantine(struct controller *c)
{
    pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));
    struct dma_region *regions[]={&c->admin.sq,&c->admin.cq,&c->io.sq,&c->io.cq,&c->identify,&c->list,&c->bounce};
    for (unsigned int i=0;i<7;++i) { if (regions[i]->physical) { dma_quarantine(regions[i]); } }
}
struct shutdown_result nvme_shutdown(void)
{
    struct shutdown_result result={"NVMe",0,"none",SHUTDOWN_SUCCESS,0,false};
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *d=block_at(i);
        if (d && d->references) { result.stage="mounted reference";result.state=SHUTDOWN_DEFERRED;return result; }
    }
    for (unsigned int i=0;i<NVME_CONTROLLERS;++i) {
        struct controller *c=&controllers[i];
        if (!c->used || !c->mapping.active) { continue; }
        result.identity=i; c->stopping=true;
        if (c->busy || c->admin.outstanding || c->io.outstanding) {
            result.stage="outstanding I/O";result.state=SHUTDOWN_DEFERRED;result.native_error=rd(c,0x1c);
            shutdown_quarantine(c);result.dma_quarantined=true;return result;
        }
        if (c->irq) { (void)pci_interrupt_disable(c->irq); }
        result.stage="CC.SHN/CSTS.SHST";
        uint32_t cc=rd(c,0x14);wr(c,0x14,(cc&~(3u<<14))|(1u<<14));
#if defined(SEYRIX_PHASE7E_NVME_SHUTDOWN_TIMEOUT)
        bool shst=false;
#else
        bool shst=shutdown_poll(c,3u<<2,2u<<2);
#endif
        if (!shst) { result.state=SHUTDOWN_TIMEOUT;result.native_error=rd(c,0x1c);shutdown_quarantine(c);result.dma_quarantined=true;return result; }
        result.stage="CC.EN/CSTS.RDY";wr(c,0x14,rd(c,0x14)&~1u);
        if (!shutdown_poll(c,1,0)) { result.state=SHUTDOWN_TIMEOUT;result.native_error=rd(c,0x1c);shutdown_quarantine(c);result.dma_quarantined=true;return result; }
        pci_command(c->pci,(uint16_t)((pci_read(c->pci,4)|0x400u)&~4u));
        if (pci_read(c->pci,4)&4u) {
            result.stage="PCI bus-master disable"; result.state=SHUTDOWN_FAILED;
            shutdown_quarantine(c); result.dma_quarantined=true; return result;
        }
        struct dma_region *regions[]={&c->admin.sq,&c->admin.cq,&c->io.sq,&c->io.cq,&c->identify,&c->list,&c->bounce};
        for (unsigned int j=0;j<7;++j) {
            if (regions[j]->physical && !dma_device_quiesced(regions[j])) {
                result.stage="DMA quiesce accounting"; result.state=SHUTDOWN_FAILED;
                shutdown_quarantine(c); result.dma_quarantined=true; return result;
            }
        }
        c->enabled=false;
    }
    return result;
}
#if SEYRIX_PHASE7A || SEYRIX_PHASE7C1
/* Historical read-only ownership tests retire resources after terminal quiesce.
 * Production power shutdown deliberately retains them until reset. */
bool nvme_regression_retire(void)
{
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *d=block_at(i);
        if (d && (d->references || block_is_dirty(d) || d->uncertain_write || d->outstanding_writes)) { return false; }
    }
    for (unsigned int i=0;i<NVME_CONTROLLERS;++i) {
        struct controller *c=&controllers[i];
        if (!c->used || !c->mapping.active) { continue; }
        if (!c->stopping || c->enabled || c->busy || c->admin.outstanding || c->io.outstanding ||
            rd(c,0x1c)==UINT32_MAX || (rd(c,0x1c)&1) || (pci_read(c->pci,4)&4)) { return false; }
        struct dma_region *regions[]={&c->admin.sq,&c->admin.cq,&c->io.sq,&c->io.cq,&c->identify,&c->list,&c->bounce};
        for (unsigned int j=0;j<7;++j) { if (regions[j]->quarantined) { return false; } }
    }
    for (unsigned int i=0;i<NVME_CONTROLLERS;++i) {
        struct controller *c=&controllers[i];
        if (!c->used || !c->mapping.active) { continue; }
        cleanup(c); /* enabled is already false: no administrative commands. */
        if (c->irq || c->mapping.active) { return false; }
    }
    return true;
}
#endif
/* On-demand cached discovery inventory. No MMIO, queue submission, disk read,
 * GPT rescan, reset or registry mutation; initialization remains unchanged. */
static void report_text(const char *text)
{
    size_t size=0; while (text[size]) { ++size; } tty_write(text,size);
}
static void report_number(uint64_t value)
{
    char digits[20]; unsigned int n=0;
    do { digits[n++]=(char)('0'+value%10); value/=10; } while (value);
    while (n) { tty_write(&digits[--n],1); }
}
void nvme_report(void)
{
    irq_state flags=arch_irq_save();
    report_text("Storage: cached discovery inventory\nNVMe enabled: ");
#if SEYRIX_NVME_DISABLE
    report_text("no\n");
#else
    report_text("yes\n");
#endif
    unsigned int discovered=0,ready_count=0,namespaces=0,blocks=0,partitions=0;
    for (unsigned int i=0;i<NVME_CONTROLLERS;++i) {
        struct controller *c=&controllers[i]; if (!c->used) { continue; }
        ++discovered; ready_count+=c->enabled && !c->failed;
        report_text("Controller "); report_number(i);
        report_text(" PCI "); report_number(c->pci.segment); report_text(":"); report_number(c->pci.bus);
        report_text(":"); report_number(c->pci.device); report_text("."); report_number(c->pci.function);
        report_text(c->failed ? " FAILED\n" : c->enabled ? " READY\n" : " INACTIVE\n");
        for (unsigned int j=0;j<c->ns_count;++j) {
            struct namespace *n=&c->ns[j]; if (!n->block) { continue; }
            ++namespaces; report_text("  Namespace "); report_number(n->id); report_text(": "); report_text(n->block->name); report_text("\n");
        }
    }
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *d=block_at(i); if (!d) { continue; }
        if (d->parent) { ++partitions; report_text("GPT partition "); } else { ++blocks; report_text("Block device "); }
        report_text(d->name); report_text(": "); report_number(d->blocks); report_text(" sectors x "); report_number(d->sector_size); report_text(" bytes");
        if (d->parent) { report_text("; parent "); report_text(d->parent->name); report_text("; first LBA "); report_number(d->first); }
        report_text("\n");
    }
    report_text("NVMe controllers: "); report_number(discovered); report_text("\n");
    report_text("Controllers discovered: "); report_number(discovered); report_text(" / limit "); report_number(NVME_CONTROLLERS);
    report_text("; ready: "); report_number(ready_count); report_text("\nNamespaces: "); report_number(namespaces);
    report_text("; block devices: "); report_number(blocks); report_text("; GPT partitions: "); report_number(partitions); report_text("\n");
    arch_irq_restore(flags);
}
static uint64_t readtest_hash(const uint8_t *data,size_t length)
{
    uint64_t hash=UINT64_C(14695981039346656037);
    for (size_t i=0;i<length;++i) { hash=(hash^data[i])*UINT64_C(1099511628211); }
    return hash;
}
static void report_hash(uint64_t hash)
{
    char text[18]={'0','x'}; const char *digits="0123456789abcdef";
    for (unsigned int i=0;i<16;++i) { text[17-i]=digits[hash&15]; hash>>=4; }
    tty_write(text,sizeof(text));
}
static const char *readtest_status(enum block_result status)
{
    switch (status) {
    case BLOCK_OK: return "BLOCK_OK";
    case BLOCK_INVALID: return "BLOCK_INVALID";
    case BLOCK_RANGE: return "BLOCK_RANGE";
    case BLOCK_UNSUPPORTED: return "BLOCK_UNSUPPORTED";
    case BLOCK_BUSY: return "BLOCK_BUSY";
    case BLOCK_IO: return "BLOCK_IO";
    case BLOCK_TIMEOUT: return "BLOCK_TIMEOUT";
    case BLOCK_WRITE_UNKNOWN: return "WRITE OUTCOME UNKNOWN";
    case BLOCK_OFFLINE: return "BLOCK_OFFLINE";
    }
    return "UNKNOWN_BLOCK_STATUS";
}
static bool readtest_read(struct block_device *d,uint32_t count,uint8_t *buffer,unsigned int attempt)
{
    size_t bytes=(size_t)count*d->sector_size;
    enum block_result status=block_read(d,0,count,buffer,bytes);
    report_text("Read "); report_number(attempt); report_text(": device="); report_text(d->name);
    report_text(" LBA=0 blocks="); report_number(count); report_text(" bytes="); report_number(bytes);
    report_text(" completion="); report_text(readtest_status(status));
    if (status==BLOCK_OK) { report_text(" FNV1a64="); report_hash(readtest_hash(buffer,bytes)); }
    else { report_text(" checksum=unavailable"); }
    report_text("\n");
    if (status!=BLOCK_OK) { report_text("READ TEST FAIL: read "); report_number(attempt); report_text(" returned "); report_text(readtest_status(status)); report_text("\n"); }
    return status==BLOCK_OK;
}
bool nvme_readtest(void)
{
    /* Kernel worker, ordinary production IRQ/sleeping read path. Buffers are
     * serialized by the syscall's single-request gate, never DMA bypasses. */
    static uint8_t first[4096],second[8192];
    struct block_device *device=0;
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *candidate=block_at(i);
        if (candidate && !candidate->parent && candidate->read==read_blocks && (!device || candidate->id<device->id)) { device=candidate; }
    }
    if (!device) { report_text("READ TEST FAIL: no registered root NVMe namespace\n"); return false; }
    struct namespace *n=device->context; struct controller *c=n->controller;
    if (!arch_irq_enabled() || irq_in_dispatch()) { report_text("READ TEST FAIL: requires interrupt-enabled worker context\n"); return false; }
    if (!device->readable || c->failed || !c->enabled) { report_text("READ TEST FAIL: selected namespace/controller is not readable and ready\n"); return false; }
    uint32_t size=device->sector_size;
    if (!device->blocks || size<512 || size>sizeof(first) || size>c->max_transfer || size>NVME_TRANSFER) {
        report_text("READ TEST FAIL: invalid block geometry or single-block transfer limit\n"); return false;
    }
    report_text("READ TEST: read-only production block/NVMe path\n");
    if (!readtest_read(device,1,first,1) || !readtest_read(device,1,second,2)) { return false; }
    if (memcmp(first,second,size)) { report_text("READ TEST FAIL: repeated LBA 0 bytes differ\n"); return false; }
    report_text("Repeated LBA 0 bytes: IDENTICAL\n");
    if (device->blocks>=2 && (uint64_t)size*2<=c->max_transfer && (uint64_t)size*2<=NVME_TRANSFER) {
        if (!readtest_read(device,2,second,3)) { return false; }
        if (memcmp(first,second,size)) { report_text("READ TEST FAIL: multi-block LBA 0 prefix differs\n"); return false; }
    } else {
        report_text(device->blocks<2 ? "Multi-block SKIP: namespace contains fewer than 2 blocks\n" : "Multi-block SKIP: controller transfer limit permits only one block\n");
    }
    report_text("READ TEST PASS\n"); return true;
}
