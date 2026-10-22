#include <seyrix/ahci.h>
#include <seyrix/framebuffer.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/dma.h>
#include <seyrix/sync.h>
#include <seyrix/scheduler.h>
#include <seyrix/time.h>
#include <seyrix/log.h>
#include <seyrix/memory.h>
#include <seyrix/gpt.h>
#include <seyrix/tty.h>
#define AHCI_MMIO UINT64_C(0xffffffffae400000)
#define AE (1u<<31)
#define PORT_ERRORS ((1u<<30)|(1u<<29)|(1u<<28)|(1u<<27)|(1u<<26)|(1u<<24)|(1u<<4))
#define PORT_IRQS (PORT_ERRORS|0x0bu|(1u<<6)|(1u<<22))
#ifndef SEYRIX_AHCI_IRQ
#define SEYRIX_AHCI_IRQ PCI_IRQ_DEFAULT
#endif
struct hba;
/* Frozen initialization evidence. Reporting must never access MMIO or DMA. */
struct port_snapshot { uint32_t ssts,sig,tfd,cmd; };
struct port_diagnostic {
    struct port_snapshot initial,final;
    uint32_t post_reset_ssts;
    char published_name[BLOCK_NAME];
    bool post_reset_sampled,link_lost,recovery;
    bool sampled,presence,reset_attempted,reset_succeeded,identify_submitted,identifying,parsed;
    enum block_result identify_result;
    uint32_t identify_irq,identify_tfd,identify_bytes;
    uint8_t identify_fis_status,identify_fis_error;
    const char *reason;
#ifdef SEYRIX_AUTH_DIAGNOSTIC
    uint8_t raw_identify[512];
    bool raw_identify_valid;
#endif
};
struct sata_port {
    struct hba *hba; unsigned int number;
    struct dma_region list,fis,table,bounce;
    struct ata_identity identity; struct block_device *block;
    struct port_diagnostic diagnostic;
    bool owned,running,failed,busy,outstanding,done;
    uint64_t waiter,deadline,commands,interrupts;
    uint32_t expected; enum block_result result;
};
struct hba {
    struct pci_device pci; struct pci_bar bar; struct pci_mapping mapping; struct pci_irq *irq;
    struct ahci_caps caps; struct sata_port port[AHCI_PORTS];
    unsigned int index; uint32_t version; const char *init_stage;
    bool used,valid,owned,enabled,failed,cleaned,stopping,quiesced;
};
static struct hba hbas[AHCI_CONTROLLERS];
static bool initialized;
static unsigned int next_disk;
#ifndef AHCI_MMIO_READ
#define AHCI_MMIO_READ(base,offset) (*(volatile uint32_t *)((base)+(offset)))
#define AHCI_MMIO_WRITE(base,offset,value) (*(volatile uint32_t *)((base)+(offset))=(value))
#endif
static uint32_t rd(struct hba *h,unsigned int offset) { return AHCI_MMIO_READ(h->mapping.pointer,offset); }
static void wr(struct hba *h,unsigned int offset,uint32_t value) { AHCI_MMIO_WRITE(h->mapping.pointer,offset,value); }
static unsigned int offset(struct sata_port *p,unsigned int reg) { return 0x100+0x80*p->number+reg; }
static uint32_t prd(struct sata_port *p,unsigned int reg) { return rd(p->hba,offset(p,reg)); }
static void pwr(struct sata_port *p,unsigned int reg,uint32_t value) { wr(p->hba,offset(p,reg),value); }
static struct port_snapshot snapshot(struct sata_port *p)
{
    return (struct port_snapshot){prd(p,0x28),prd(p,0x24),prd(p,0x20),prd(p,0x18)};
}
static bool reject(struct sata_port *p,const char *reason)
{
    p->diagnostic.reason=reason; return false;
}
/* Transition polling only. Submitted commands are completed exclusively by IRQ.
 * Both delivered-time and iteration bounds protect firmware/controller waits. */
static bool wait_reg(struct hba *h,unsigned int reg,uint32_t mask,uint32_t value,unsigned int ticks)
{
    uint64_t deadline=kernel_ticks()+ticks;
    for (unsigned int n=0;n<1000000;++n) {
        uint32_t current=rd(h,reg);
        if (current==UINT32_MAX) { return false; }
        if ((current&mask)==value) { return true; }
        if (kernel_ticks()>=deadline) { return false; } thread_yield();
    }
    return false;
}
static bool stop(struct sata_port *p)
{
    uint32_t cmd=prd(p,0x18); if (cmd==UINT32_MAX) { return false; }
    pwr(p,0x14,0); pwr(p,0x18,cmd&~1u);
    if (!wait_reg(p->hba,offset(p,0x18),1u<<15,0,100)) { return false; }
    pwr(p,0x18,prd(p,0x18)&~(1u<<4));
    if (!wait_reg(p->hba,offset(p,0x18),1u<<14,0,100)) { return false; }
    p->running=false; return true;
}
static void port_fail(struct sata_port *p,enum block_result result,const char *reason)
{
    if (!p->failed) { log_text("AHCI port failed: "); log_text(reason); log_text("\n"); }
    if (p->diagnostic.identifying) { p->diagnostic.reason=reason; p->diagnostic.identify_tfd=prd(p,0x20); }
    p->failed=true; p->result=result; if (p->block) { block_offline(p->block); }
    /* Never free or rewrite in-flight DMA here. Cleanup later proves CR/FR=0. */
    pwr(p,0x14,0);
    if (p->waiter) { (void)thread_wake(p->waiter); }
}
static void hba_fail(struct hba *h,const char *reason)
{
    h->failed=true; wr(h,4,AE);
    for (unsigned int i=0;i<32;++i) { if (h->port[i].owned) { port_fail(&h->port[i],BLOCK_IO,reason); } }
}
static void interrupt(void *context)
{
    struct hba *h=context;
    uint32_t pending=rd(h,8);
    if (pending==UINT32_MAX || rd(h,4)==UINT32_MAX) { hba_fail(h,"controller MMIO unavailable"); return; }
    pending&=h->caps.ports;
    for (unsigned int i=0;i<32;++i) {
        if (!(pending&(1u<<i))) { continue; }
        struct sata_port *p=&h->port[i]; uint32_t status=prd(p,0x10);
        if (p->owned && !p->failed) {
            ++p->interrupts;
            if (p->diagnostic.identifying) {
                volatile uint8_t *fis=p->fis.address;
                p->diagnostic.identify_irq=status; p->diagnostic.identify_tfd=prd(p,0x20);
                p->diagnostic.identify_bytes=((volatile struct ahci_header *)p->list.address)->transferred;
                p->diagnostic.identify_fis_status=fis[0x42]; p->diagnostic.identify_fis_error=fis[0x43];
            }
            uint32_t task=prd(p,0x20),link=prd(p,0x28);
            if (status==UINT32_MAX || (status&PORT_ERRORS) || (task&0x21) || (link&0xf)!=3 || ((link>>8)&0xf)!=1) {
                port_fail(p,BLOCK_IO,"interrupt task-file/link/HBA error");
            } else if (p->outstanding && (status&3) && !(prd(p,0x38)&1) && !(task&0x88)) {
                __asm__ volatile("lfence" : : : "memory");
                volatile uint8_t *fis=p->fis.address;
                volatile struct ahci_header *header=p->list.address;
                if ((fis[0x40]==0x34 && (fis[0x42]&0x21)) ||
                    (fis[0x20]==0x5f && (fis[0x22]&0x21)) || header->transferred!=p->expected) {
                    port_fail(p,BLOCK_IO,"error FIS or short DMA transfer");
                } else {
                    p->result=BLOCK_OK; p->outstanding=false; p->done=true;
                    if (p->waiter) { (void)thread_wake(p->waiter); }
                }
            }
        }
        pwr(p,0x10,status); /* W1C port before global status; INTx deasserts. */
        wr(h,8,1u<<i);
    }
}
void ahci_tick(void)
{
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        struct hba *h=&hbas[i]; if (!h->enabled || h->failed || h->cleaned) { continue; }
        if (rd(h,4)==UINT32_MAX || !(rd(h,4)&AE)) { hba_fail(h,"controller lost AHCI enable"); continue; }
        for (unsigned int j=0;j<32;++j) {
            struct sata_port *p=&h->port[j];
            if (p->outstanding && !p->failed && kernel_ticks()>=p->deadline) { port_fail(p,BLOCK_TIMEOUT,"completion timeout; DMA retained"); }
        }
    }
}
#ifdef SEYRIX_4K_RUNBOUND
#include <seyrix/physical_run.h>
#endif
#ifdef SEYRIX_PARTITION_PREFLIGHT
static bool physical_matches(const struct sata_port *);
static unsigned int physical_match_count(struct sata_port **);
#endif
static enum block_result submit(struct sata_port *p,uint8_t opcode,uint64_t lba,uint32_t count,size_t bytes)
{
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
    struct sata_port *selected=0;
    if (opcode!=0xec && (!physical_matches(p) || physical_match_count(&selected)!=1 || selected!=p ||
        (opcode!=0x25 && opcode!=0x35 && opcode!=0xea))) { return BLOCK_UNSUPPORTED; }
    if ((opcode==0x35 || opcode==0xea) && !block_acceptance_permitted(p->block,lba,count,opcode==0xea)) { return BLOCK_UNSUPPORTED; }
#endif
#if defined(SEYRIX_STORAGE_IDENTITY) && !defined(SEYRIX_PHYSICAL_ACCEPTANCE)
#ifdef SEYRIX_PARTITION_PREFLIGHT
    struct sata_port *selected=0;
    if (opcode!=0xec && (opcode!=0x25 || !physical_matches(p) ||
        physical_match_count(&selected)!=1 || selected!=p)) { return BLOCK_UNSUPPORTED; }
#else
    if (opcode!=0xec) { return BLOCK_UNSUPPORTED; } /* Identity image submits IDENTIFY only. */
#endif
#endif
    if (!arch_irq_enabled() || irq_in_dispatch()) {
        if (opcode==0xec) { p->diagnostic.reason="IDENTIFY not submitted: interrupts disabled or inside IRQ dispatch"; }
        return BLOCK_INVALID;
    }
    irq_state f=arch_irq_save();
    if (p->failed || p->hba->failed || p->hba->stopping || !p->running) {
        if (opcode==0xec) { p->diagnostic.reason=p->failed ? "IDENTIFY not submitted: port failed" : p->hba->failed ? "IDENTIFY not submitted: controller failed" : p->hba->stopping ? "IDENTIFY not submitted: controller stopping" : "IDENTIFY not submitted: port not running"; }
        arch_irq_restore(f); return BLOCK_IO;
    }
    if (p->outstanding || prd(p,0x38) || prd(p,0x34)) {
        if (opcode==0xec) { p->diagnostic.reason="IDENTIFY not submitted: outstanding command, PxCI or PxSACT busy"; }
        arch_irq_restore(f); return BLOCK_BUSY;
    }
    /* IDENTIFY follows COMRESET's diagnostic FIS, whose DF/error fields do not
     * describe a submitted command. Reads require a clean previous status. */
    if (prd(p,0x20)&(opcode==0xec ? 0x88u : 0xa9u)) { log_hex("AHCI task-file before submission: ",prd(p,0x20)); port_fail(p,BLOCK_IO,"task-file not ready before submission"); arch_irq_restore(f); return BLOCK_IO; }
    if (!ahci_build(p->list.address,p->table.address,p->table.device_address,p->bounce.device_address,bytes,p->hba->caps.address64,opcode,lba,count)) {
        if (opcode==0xec) { p->diagnostic.reason="IDENTIFY not submitted: command table/PRDT validation failed"; }
        arch_irq_restore(f); return BLOCK_INVALID;
    }
#ifdef SEYRIX_4K_RUNBOUND
    if (!run_submit_gate(p->block,opcode)) { arch_irq_restore(f);return BLOCK_UNSUPPORTED; }
#endif
    memset(p->fis.address,0,256);
    pwr(p,0x10,UINT32_MAX); wr(p->hba,8,1u<<p->number);
    p->done=false; p->outstanding=true; p->expected=(uint32_t)bytes; p->result=BLOCK_IO;
    p->waiter=thread_current_id(); p->deadline=kernel_ticks()+500; ++p->commands;
    if (opcode==0xec) { p->diagnostic.identify_submitted=true; }
    __asm__ volatile("sfence" : : : "memory"); pwr(p,0x38,1);
    while (!p->done && !p->failed && !p->hba->failed) { thread_block_locked(); }
    p->waiter=0; enum block_result result=p->result;
    arch_irq_restore(f); return result;
}
static enum block_result transfer_blocks(void *context,uint64_t lba,uint32_t count,void *buffer,size_t bytes,bool writing)
{
    struct sata_port *p=context;
    if (!buffer || !count || count>AHCI_TRANSFER/p->identity.sector_size || bytes!=(size_t)count*p->identity.sector_size ||
        !arch_irq_enabled() || irq_in_dispatch()) { return BLOCK_INVALID; }
    if (lba>=p->identity.blocks || count>p->identity.blocks-lba) { return BLOCK_RANGE; }
    irq_state f=arch_irq_save();
    if (p->busy || p->outstanding || prd(p,0x38) || prd(p,0x34) || p->failed || p->hba->failed || p->hba->stopping) { arch_irq_restore(f); return p->failed || p->hba->failed || p->hba->stopping ? BLOCK_IO : BLOCK_BUSY; }
    p->busy=true; arch_irq_restore(f);
#if !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
    if (writing) { memcpy(p->bounce.address,buffer,bytes); }
    uint64_t issued=p->commands;
    enum block_result result=submit(p,writing ? 0x35 : 0x25,lba,count,bytes);
    if (writing && result!=BLOCK_OK && p->commands!=issued) { result=BLOCK_WRITE_UNKNOWN; }
#else
    if (writing) { f=arch_irq_save(); p->busy=false; arch_irq_restore(f); return BLOCK_UNSUPPORTED; }
    enum block_result result=submit(p,0x25,lba,count,bytes);
#endif
    if (result==BLOCK_OK && !writing) { memcpy(buffer,p->bounce.address,bytes); }
    f=arch_irq_save(); p->busy=false; arch_irq_restore(f); return result;
}
static enum block_result read_blocks(void *c,uint64_t l,uint32_t n,void *b,size_t z)
{ return transfer_blocks(c,l,n,b,z,false); }
#if !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
static enum block_result write_blocks(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{ return transfer_blocks(c,l,n,(void *)b,z,true); }
static enum block_result flush_blocks(void *context)
{
    struct sata_port *p=context;
    if (!arch_irq_enabled() || irq_in_dispatch()) { return BLOCK_INVALID; }
    irq_state f=arch_irq_save();
    if (p->busy || p->outstanding || prd(p,0x38) || prd(p,0x34) || p->failed || p->hba->failed || p->hba->stopping) { arch_irq_restore(f); return p->failed || p->hba->failed || p->hba->stopping ? BLOCK_OFFLINE : BLOCK_BUSY; }
    p->busy=true; arch_irq_restore(f);
    uint64_t issued=p->commands;
    enum block_result r=submit(p,0xea,0,0,0);
    if (r!=BLOCK_OK && p->commands!=issued) { r=BLOCK_WRITE_UNKNOWN; }
    if(r!=BLOCK_OK)block_error_set(p->block,BLOCK_OP_ATA_FLUSH_EXT,r,prd(p,0x20),0,r==BLOCK_WRITE_UNKNOWN&&p->result==BLOCK_TIMEOUT?500:0,
        p->result==BLOCK_TIMEOUT?"ATA FLUSH CACHE EXT completion timed out":r==BLOCK_WRITE_UNKNOWN?"ATA FLUSH CACHE EXT completion was ambiguous":"ATA FLUSH CACHE EXT failed before submission");
    f=arch_irq_save(); p->busy=false; arch_irq_restore(f); return r;
}
#endif
static bool allocate(struct sata_port *p,struct dma_region *r,unsigned int pages)
{
    return dma_alloc_pages_below(r,pages,p->hba->caps.address64 ? UINT64_MAX : UINT64_C(0x100000000));
}
static void unpublish(struct sata_port *p)
{
    if (!p->block) { return; }
    irq_state f=arch_irq_save();
    for (unsigned int i=BLOCK_LIMIT;i>0;--i) { struct block_device *d=block_at(i-1); if (d && d->parent==p->block) { (void)block_unregister(d); } }
    (void)block_unregister(p->block); p->block=0; arch_irq_restore(f);
}
static void cleanup(struct hba *h)
{
    if (h->cleaned) { return; }
    /* Must run in the control thread with no live readers or mount references. */
    h->stopping=true; h->enabled=false; bool quiet=true;
    if (h->owned) {
        wr(h,4,AE);
        for (unsigned int i=0;i<32;++i) { if (h->caps.ports&(1u<<i)) { quiet=stop(&h->port[i]) && quiet; } }
    }
    if (h->irq && (!pci_interrupt_disable(h->irq) || !pci_release_interrupt(h->irq))) { quiet=false; }
    else { h->irq=0; }
    pci_command(h->pci,(uint16_t)((pci_read(h->pci,4)|0x400u)&~4u));
    if (pci_read(h->pci,4)&4u) { quiet=false; }
    for (unsigned int i=0;i<32;++i) {
        struct sata_port *p=&h->port[i]; unpublish(p);
        struct dma_region *regions[]={&p->list,&p->fis,&p->table,&p->bounce};
        bool dma_quiet=quiet;
        if (dma_quiet) {
            for (unsigned int j=0;j<4;++j) {
                if (regions[j]->physical && regions[j]->ownership==DMA_OWNERSHIP_DEVICE &&
                    !dma_device_quiesced(regions[j])) { dma_quiet=false; }
            }
        }
        if (dma_quiet) {
            for (unsigned int j=0;j<4;++j) {
                if (regions[j]->physical && !dma_release(regions[j])) { dma_quiet=false; }
            }
        }
        if (!dma_quiet) {
            quiet=false;
            for (unsigned int j=0;j<4;++j) { dma_quarantine(regions[j]); }
        }
    }
    if (quiet && h->mapping.active) { (void)pci_unmap_bar(&h->mapping); }
    h->failed=true; h->cleaned=true;h->quiesced=quiet;
    log_text(quiet ? "AHCI resources: quiesced and released.\n" : "AHCI resources: uncertain DMA quarantined.\n");
}
static uint16_t identity_word(const uint8_t *id,unsigned int n)
{
    return (uint16_t)(id[n*2]|((uint16_t)id[n*2+1]<<8));
}
static const char *identity_rejection(const uint8_t *id)
{
    uint16_t config=identity_word(id,0);
    if (!config || config==0xffff || (config&0x8004)) { return "IDENTIFY rejected: invalid, incomplete or non-ATA configuration word"; }
    if ((identity_word(id,49)&0x300)!=0x300) { return "IDENTIFY rejected: DMA or LBA addressing unsupported"; }
    if ((identity_word(id,83)&0xc400)!=0x4400 || !(identity_word(id,86)&0x400)) { return "IDENTIFY rejected: LBA48 unsupported, disabled or invalid support word"; }
    if (id[510]==0xa5) {
        unsigned int sum=0; for (unsigned int i=0;i<512;++i) { sum+=id[i]; }
        if (sum&255) { return "IDENTIFY rejected: invalid integrity checksum"; }
    }
    uint64_t blocks=0; for (unsigned int i=0;i<4;++i) { blocks|=(uint64_t)identity_word(id,100+i)<<(i*16); }
    if (!blocks) { return "IDENTIFY rejected: zero LBA48 capacity"; }
    if (blocks>UINT64_C(0x1000000000000)) { return "IDENTIFY rejected: capacity exceeds 48-bit address space"; }
    return "IDENTIFY rejected: unsupported logical sector geometry (requires 512 or 4096 bytes)";
}
static bool setup_port(struct sata_port *p)
{
    struct hba *h=p->hba;
    if (!stop(p)) { return reject(p,"port engine stop timeout or MMIO unavailable"); }
    if (!allocate(p,&p->list,1)) { return reject(p,"command-list DMA allocation failed"); }
    if (!allocate(p,&p->fis,1)) { return reject(p,"received-FIS DMA allocation failed"); }
    if (!allocate(p,&p->table,1)) { return reject(p,"command-table DMA allocation failed"); }
    p->owned=true;
    if (!dma_device_publish(&p->list) || !dma_device_publish(&p->fis) ||
        !dma_device_publish(&p->table)) { return reject(p,"DMA ownership publication failed"); }
    pwr(p,0,p->list.device_address); pwr(p,4,(uint32_t)(p->list.device_address>>32));
    pwr(p,8,p->fis.device_address); pwr(p,12,(uint32_t)(p->fis.device_address>>32));
    pwr(p,0x30,UINT32_MAX); pwr(p,0x10,UINT32_MAX);
    /* Disable ALPM; request active link, spin-up and power-on. FRE before ST. */
    pwr(p,0x18,(prd(p,0x18)&~((15u<<28)|(1u<<26)|(1u<<27)))|(1u<<28)|0x16);
    /* COMRESET refreshes the initial signature/task-file; no ATA write command. */
    p->diagnostic.reset_attempted=true;
    uint32_t control=prd(p,0x2c)&~0xfu; pwr(p,0x2c,(control&~0xf00u)|0x300u|1u);
    /* Flush the posted assertion before measuring its hold time. At the
     * fixed ~100 Hz timer rate, two boundaries guarantee a full period
     * (>1 ms) even when assertion occurs immediately before a tick. */
    if ((prd(p,0x2c)&15)!=1) { return reject(p,"COMRESET assertion not accepted or MMIO unavailable"); }
    uint64_t until=kernel_ticks()+2;
    unsigned int n=0; while (kernel_ticks()<until && n++<1000000) { thread_yield(); }
    if (kernel_ticks()<until) { return reject(p,"COMRESET assertion timer did not advance"); }
    pwr(p,0x2c,(control&~0xf00u)|0x300u);
    if (!wait_reg(h,offset(p,0x28),0xf0f,0x103,500)) { return reject(p,"COMRESET failed: link did not reach DET=3/IPM=1"); }
    p->diagnostic.reset_succeeded=true;
    if (!wait_reg(h,offset(p,0x20),0x88,0,500)) { return reject(p,"task file BSY/DRQ did not clear after COMRESET"); }
    if (!ahci_sata_present(prd(p,0x28),prd(p,0x24))) { log_text("AHCI skipped unsupported SATA signature.\n"); return reject(p,"unsupported device signature (requires ATA SATA)"); }
    if (!allocate(p,&p->bounce,AHCI_TRANSFER/4096)) { return reject(p,"bounce-buffer DMA allocation failed"); }
    if (!dma_device_publish(&p->bounce)) { return reject(p,"bounce-buffer DMA ownership publication failed"); }
    pwr(p,0x30,UINT32_MAX); pwr(p,0x10,UINT32_MAX); wr(h,8,1u<<p->number);
    pwr(p,0x14,PORT_IRQS); pwr(p,0x18,prd(p,0x18)|1u); p->running=true;
    p->diagnostic.identifying=true;
    p->diagnostic.identify_result=submit(p,0xec,0,0,512);
    p->diagnostic.identifying=false;
    if (p->diagnostic.identify_result!=BLOCK_OK) {
        if (!p->diagnostic.reason) { p->diagnostic.reason="IDENTIFY not submitted: command slot/context/controller unavailable"; }
        return false;
    }
    const uint8_t *id=p->bounce.address;
#ifdef SEYRIX_AUTH_DIAGNOSTIC
    /* Freeze original DMA bytes before production parsing or later reuse. */
    memcpy(p->diagnostic.raw_identify,id,sizeof(p->diagnostic.raw_identify));
    p->diagnostic.raw_identify_valid=true;
#endif
    if (!ata_identify_parse(id,&p->identity)) {
        return reject(p,identity_rejection(id));
    }
    p->diagnostic.parsed=true; p->diagnostic.reason="identified; block publication pending";
    return true;
}
static bool initialize(struct hba *h)
{
    h->init_stage="PCI interrupt quiesce or ABAR layout validation failed";
    /* Quiesce inherited messages and DMA before generic BAR size probing. */
    pci_command(h->pci,(uint16_t)((pci_read(h->pci,4)|0x400u)&~4u));
    if (!pci_interrupt_quiesce(h->pci) || (h->pci.header_type&127)!=0 ||
        !pci_probe_bar_size(h->pci,5,&h->bar) || h->bar.io || h->bar.wide || h->bar.prefetchable ||
        !h->bar.base || (h->bar.base&0x3ff) || h->bar.size<0x180) { return false; }
    pci_command(h->pci,(uint16_t)((pci_read(h->pci,4)|0x402u)&~4u));
    h->init_stage="ABAR MMIO mapping failed";
    if (!pci_map_bar(h->pci,5,&h->bar,0,h->bar.size<0x1100 ? h->bar.size : 0x1100,AHCI_MMIO+h->index*0x10000,&h->mapping)) { return false; }
    /* GHC is accessible while AE is clear. Select AHCI before reading the
     * remaining register interface, without resetting before BIOS handoff. */
    h->init_stage="AHCI enable failed or inherited HBA reset active";
    uint32_t ghc=rd(h,4);
    if (ghc==UINT32_MAX || (ghc&1)) { return false; }
    wr(h,4,AE);
    if (!(rd(h,4)&AE)) { return false; }
    h->init_stage="AHCI capability/version/implemented-port register validation failed";
    h->version=rd(h,0x10);
    if (!ahci_validate(rd(h,0),h->version,rd(h,0x0c),h->bar.size,&h->caps)) { return false; } h->valid=true;
    for (unsigned int i=0;i<32;++i) {
        struct sata_port *p=&h->port[i]; p->hba=h; p->number=i;
        if (h->caps.ports&(1u<<i)) {
            p->diagnostic.initial=snapshot(p); p->diagnostic.final=p->diagnostic.initial;
            p->diagnostic.sampled=true;
            unsigned int det=p->diagnostic.initial.ssts&15;
            p->diagnostic.presence=det==1 || det==3;
            p->diagnostic.reason="not probed: controller initialization stopped before port discovery";
        }
    }
    h->init_stage="BIOS/OS handoff failed or timed out";
    if (h->version>=0x10200 && (rd(h,0x24)&1)) {
        uint32_t bohc=rd(h,0x28); if (bohc==UINT32_MAX) { return false; }
        wr(h,0x28,(bohc&~(1u<<3))|2u);
        if (!wait_reg(h,0x28,0x11,0,2500)) { log_text("AHCI BIOS handoff timeout.\n"); return false; }
    }
    h->init_stage="AHCI enable failed after BIOS handoff";
    h->owned=true; wr(h,4,AE);
    if (!(rd(h,4)&AE)) { return false; }
    /* Reset inherited command ownership once, before allocating our DMA. */
    h->init_stage="HBA reset timed out or MMIO unavailable";
    wr(h,4,AE|1u);
    if (!wait_reg(h,4,1,0,100)) { log_text("AHCI HBA reset timeout.\n"); return false; }
    wr(h,4,AE);
    h->init_stage="capability/port layout changed after HBA reset";
    struct ahci_caps after;
    if (!ahci_validate(rd(h,0),rd(h,0x10),rd(h,0x0c),h->bar.size,&after) ||
        after.ports!=h->caps.ports || after.address64!=h->caps.address64 || !(rd(h,4)&AE)) { return false; }
    if (rd(h,0)&(1u<<7)) { wr(h,0x14,0); } /* Disable command completion coalescing. */
    h->init_stage="implemented port engine failed to stop before IRQ setup";
    for (unsigned int i=0;i<32;++i) { if (h->caps.ports&(1u<<i)) { if (!stop(&h->port[i])) { return false; } pwr(&h->port[i],0x10,UINT32_MAX); } }
    wr(h,8,UINT32_MAX);
    struct pci_mmio_range excluded={h->bar.base,h->bar.size};
    h->init_stage="interrupt allocation or enable failed";
    if (!pci_request_interrupt_ex(h->pci,interrupt,h,SEYRIX_AHCI_IRQ,&excluded,1,&h->irq) || !pci_interrupt_enable(h->irq)) { return false; }
    h->init_stage="controller failed during port initialization";
    pci_command(h->pci,(uint16_t)(pci_read(h->pci,4)|6u));
    wr(h,4,AE|2u); h->enabled=true;
    log_text("AHCI IRQ: "); enum pci_irq_mode mode=pci_interrupt_mode(h->irq);
    log_text(mode==PCI_IRQ_MSIX ? "MSI-X\n" : mode==PCI_IRQ_MSI ? "MSI\n" : "INTx\n");
    for (unsigned int i=0;i<32;++i) {
        if (!(h->caps.ports&(1u<<i))) { continue; }
        struct sata_port *p=&h->port[i]; uint32_t link=prd(p,0x28);
        p->diagnostic.post_reset_ssts=link; p->diagnostic.post_reset_sampled=true;
        /* HBA reset can drop a firmware-established PHY. DET=3 before reset
         * is credible device evidence, even though DET=0 now. Recover only
         * these lost links; genuinely empty ports retain the cheap skip. */
        p->diagnostic.link_lost=(p->diagnostic.initial.ssts&15)==3 && link!=UINT32_MAX && (link&15)==0;
        p->diagnostic.recovery=p->diagnostic.link_lost;
        if ((link&15)!=3 && (link&15)!=1 && !p->diagnostic.recovery) {
            p->diagnostic.final=snapshot(p);
            p->diagnostic.reason=link==UINT32_MAX ? "port MMIO unavailable" :
                (link&15)==0 ? "skipped: no device/link detected (DET=0); COMRESET not attempted" :
                (link&15)==4 ? "skipped: PHY offline (DET=4); COMRESET not attempted" :
                "skipped: unsupported initial DET state; COMRESET not attempted";
            log_text("AHCI absent port.\n"); continue;
        }
        if (!setup_port(p)) {
            /* A failed port stays isolated. Retain its regions for HBA cleanup;
             * other attached SATA disks can still be registered and read. */
            p->diagnostic.final=snapshot(p);
            port_fail(p,BLOCK_IO,"port initialization rejected"); (void)stop(p); continue;
        }
        char name[BLOCK_NAME]={'s','a','t','a',0}; unsigned int n=next_disk++,at=4,k=0; char digits[10];
        do { digits[k++]=(char)('0'+n%10); n/=10; } while (n); while (k) { name[at++]=digits[--k]; } name[at]=0;
        irq_state f=arch_irq_save(); p->block=block_register(name,p->identity.sector_size,p->identity.blocks,read_blocks,p);
#if defined(SEYRIX_AUTH_DIAGNOSTIC) && !defined(SEYRIX_PHYSICAL_ACCEPTANCE)
        if (p->block) { (void)block_diagnostic_capabilities(p->block,true,p->identity.flush_ext); }
#elif !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
        if (p->block) { (void)block_set_writable(p->block,write_blocks,p->identity.flush_ext ? flush_blocks : 0);
            (void)block_set_durability(p->block,BLOCK_DRIVER_AHCI,p->identity.flush_ext?BLOCK_DURABILITY_FLUSH:BLOCK_DURABILITY_UNKNOWN,p->identity.flush_ext?BLOCK_OP_ATA_FLUSH_EXT:BLOCK_OP_NONE); }
#endif
        arch_irq_restore(f);
        if (!p->block) { p->diagnostic.reason="identified but generic block registration failed"; p->diagnostic.final=snapshot(p); return false; }
        memcpy(p->diagnostic.published_name,name,sizeof(name));
        p->diagnostic.reason="published SATA block device"; p->diagnostic.final=snapshot(p);
        log_text("AHCI SATA device: "); log_text(name); log_text("\n  model: "); log_text(p->identity.model);
        log_text("\n  serial: "); log_text(p->identity.serial); log_text("\n");
        log_hex("  blocks: ",p->identity.blocks); log_hex("  block size: ",p->identity.sector_size);
    }
    return !h->failed;
}
static bool visit(struct pci_device d,uint32_t code,void *context)
{
    (void)context; if (code!=0x010601) { return true; }
    unsigned int i; for (i=0;i<AHCI_CONTROLLERS && hbas[i].used;++i) { }
    if (i==AHCI_CONTROLLERS) { log_text("AHCI controller limit reached.\n"); return true; }
    struct hba *h=&hbas[i]; h->pci=d; h->used=true; h->index=i;
    log_text("AHCI controller detected.\n");
    if (!initialize(h)) { log_text("AHCI controller initialization rejected.\n"); cleanup(h); }
    return true;
}
void ahci_init(void)
{
    if (initialized) { return; } initialized=true; pci_enumerate(visit,0);
#if !defined(SEYRIX_PHYSICAL_WRITE) && !defined(SEYRIX_STORAGE_IDENTITY)
    static struct gpt_table table;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        struct hba *h=&hbas[i]; if (!h->enabled || h->failed) { continue; }
        for (unsigned int j=0;j<32;++j) {
            struct sata_port *p=&h->port[j]; if (!p->block) { continue; }
            enum gpt_result r=gpt_scan(p->block,&table);
            if (r==GPT_OK) { r=gpt_publish(p->block,&table); }
            log_text("AHCI GPT "); log_text(p->block->name);
            log_text(r==GPT_OK ? ": OK\n" : r==GPT_NONE ? ": no GPT\n" : ": rejected\n");
        }
    }
#endif
}
struct shutdown_result ahci_shutdown(void)
{
    struct shutdown_result result={"AHCI",0,"none",SHUTDOWN_SUCCESS,0,false};
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        struct hba *h=&hbas[i]; if (!h->used || h->cleaned) { continue; }
        bool busy=false,referenced=false;
        irq_state f=arch_irq_save();
        for (unsigned int j=0;j<32;++j) {
            struct sata_port *p=&h->port[j]; busy|=p->busy || p->waiter!=0;
            for (unsigned int k=0;k<BLOCK_LIMIT;++k) { struct block_device *d=block_at(k); if (p->block && d && (d==p->block || d->parent==p->block) && d->references) { referenced=true; } }
        }
        if (!busy&&!referenced) { h->stopping=true; }
        arch_irq_restore(f);
        if(referenced){result.identity=i;result.stage="mounted reference";result.state=SHUTDOWN_DEFERRED;return result;}
        if (busy) {
            h->stopping=true;if(h->irq)(void)pci_interrupt_disable(h->irq);pci_command(h->pci,(uint16_t)((pci_read(h->pci,4)|0x400u)&~4u));
            for(unsigned int j=0;j<32;++j){struct sata_port*p=&h->port[j];struct dma_region*r[]={&p->list,&p->fis,&p->table,&p->bounce};for(unsigned int k=0;k<4;++k)if(r[k]->physical)dma_quarantine(r[k]);}
            result.identity=i;result.stage="outstanding I/O";result.state=SHUTDOWN_DEFERRED;result.dma_quarantined=true;return result;
        }
        cleanup(h);
        if (!h->cleaned||!h->quiesced) { result.identity=i;result.stage="controller cleanup";result.state=SHUTDOWN_FAILED;result.dma_quarantined=true;return result; }
    }
    return result;
}
static void report_text(const char *s) { size_t n=0; while (s[n]) { ++n; } tty_write(s,n); }
static void report_number(uint64_t n) { char d[20]; unsigned int k=0; do { d[k++]=(char)('0'+n%10); n/=10; } while (n); while (k) { tty_write(&d[--k],1); } }
void ahci_report(void)
{
    irq_state f=arch_irq_save(); unsigned int count=0;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) { count+=hbas[i].used; }
    report_text("AHCI controllers: "); report_number(count); report_text("\n");
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        struct hba *h=&hbas[i]; if (!h->used) { continue; }
        report_text("AHCI controller "); report_number(i); report_text(h->failed ? " FAILED\n" : " READY\n");
        for (unsigned int j=0;j<32;++j) {
            struct sata_port *p=&h->port[j]; if (!p->block) { continue; }
            report_text("  SATA "); report_text(p->block->name); report_text(" port "); report_number(j);
            report_text(" model "); report_text(p->identity.model); report_text(p->failed ? " FAILED\n" : " online\n");
        }
    }
    arch_irq_restore(f);
}

static void report_hex(uint32_t value)
{
    char text[10]={'0','x'}; const char digits[]="0123456789abcdef";
    for (unsigned int i=0;i<8;++i) { text[9-i]=digits[value&15]; value>>=4; } tty_write(text,sizeof(text));
}
static const char *signature_class(uint32_t sig)
{
    switch (sig) {
    case 0x00000101: return "ATA SATA";
    case 0xeb140101: return "ATAPI (unsupported)";
    case 0xc33c0101: return "enclosure management (unsupported)";
    case 0x96690101: return "port multiplier (unsupported)";
    case 0: return "none/unknown";
    case UINT32_MAX: return "unavailable/unknown";
    default: return "unknown (unsupported)";
    }
}
static void report_snapshot(const char *label,const struct port_snapshot *s)
{
    report_text(label); report_text(" PxSSTS="); report_hex(s->ssts);
    report_text(" DET="); report_number(s->ssts&15); report_text(" IPM="); report_number((s->ssts>>8)&15);
    report_text(" PxSIG="); report_hex(s->sig); report_text(" PxTFD="); report_hex(s->tfd);
    report_text(" PxCMD="); report_hex(s->cmd); report_text("\n");
}
void ahci_diagnostic_report(void)
{
    report_text("AHCI physical diagnostics: cached initialization state only\n");
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        const struct hba *h=&hbas[i]; if (!h->used) { continue; }
        report_text("AHCI controller "); report_number(i); report_text(" implemented ports="); report_hex(h->caps.ports); report_text("\n");
        if (!h->valid) { report_text("  Port register layout not validated; no safe port snapshots available.\n"); }
        for (unsigned int j=0;j<AHCI_PORTS;++j) {
            if (!(h->caps.ports&(1u<<j))) { continue; }
            const struct sata_port *p=&h->port[j]; const struct port_diagnostic *d=&p->diagnostic;
            report_text("  Port "); report_number(j); report_text("\n");
            report_snapshot("    Initial",&d->initial);
            if (d->post_reset_sampled) {
                report_text("    Post-reset PxSSTS="); report_hex(d->post_reset_ssts);
                report_text(" DET="); report_number(d->post_reset_ssts&15); report_text(" IPM="); report_number((d->post_reset_ssts>>8)&15); report_text("\n");
                report_text("    Post-reset link lost: "); report_text(d->link_lost ? "YES" : "NO");
                report_text("; recovery from pre-reset presence: "); report_text(d->recovery ? "YES\n" : "NO\n");
            }
            report_snapshot("    Final",&d->final);
            report_text("    Initial device presence: "); report_text(d->presence ? "YES" : "NO");
            report_text("; final active link: "); report_text((d->final.ssts&0xf0f)==0x103 ? "YES\n" : "NO\n");
            report_text("    COMRESET: "); report_text(!d->reset_attempted ? "NOT ATTEMPTED\n" : d->reset_succeeded ? "SUCCEEDED (active link)\n" : "FAILED\n");
            report_text("    Signature: "); report_text(signature_class(d->final.sig)); report_text("\n");
            report_text("    IDENTIFY submitted: "); report_text(d->identify_submitted ? "YES" : "NO");
            report_text("; completion: "); report_text(!d->identify_submitted ? "NOT SUBMITTED" : d->identify_result==BLOCK_OK ? "OK (BLOCK_OK)" : d->identify_result==BLOCK_TIMEOUT ? "TIMEOUT" : "ERROR");
            report_text("; PxIS="); report_hex(d->identify_irq); report_text(" PxTFD="); report_hex(d->identify_tfd);
            report_text(" FIS status="); report_hex(d->identify_fis_status); report_text(" FIS error="); report_hex(d->identify_fis_error);
            report_text(" bytes="); report_number(d->identify_bytes); report_text("\n");
            if (d->parsed) {
                report_text("    Model: "); report_text(p->identity.model); report_text("; capacity sectors="); report_number(p->identity.blocks);
                report_text("; logical sector bytes="); report_number(p->identity.sector_size); report_text("\n");
            }
            if (d->published_name[0]) { report_text("    Published device: "); report_text(d->published_name); report_text("\n"); }
            report_text("    Reason: ");
            if (d->reason && !memcmp(d->reason,"not probed:",11)) { report_text(h->init_stage ? h->init_stage : "controller initialization incomplete"); report_text("; "); }
            report_text(d->reason ? d->reason : "initialization evidence unavailable"); report_text("\n");
        }
    }
    report_text("AHCI cached diagnostics complete.\n");
}

#ifdef SEYRIX_STORAGE_IDENTITY
void ahci_identity_report(void)
{
    static const char digits[]="0123456789abcdef";
    tty_clear(); report_text("READ-ONLY PHYSICAL STORAGE IDENTITY\nAHCI IDENTIFY only; no block writes, flushes or GPT scans.\n");
    report_text("Windows NVMe: NOT INITIALIZED / NOT TOUCHED\nAll SATA devices: PROTECTED / READ-ONLY\n\n");
    unsigned int found=0;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) { for (unsigned int j=0;j<AHCI_PORTS;++j) {
        const struct sata_port *p=&hbas[i].port[j]; if (!p->diagnostic.parsed) { continue; } ++found;
        report_text("Device: "); report_text(p->block ? p->block->name : "<not published>");
        report_text("\n  Model: ["); report_text(p->identity.model); report_text("]\n  Serial: ["); report_text(p->identity.serial); report_text("]\n  WWN: ");
        if (p->identity.wwn_present) {
            char wwn[19]="0x"; for (unsigned int k=0;k<16;++k) { wwn[2+k]=digits[(p->identity.wwn>>(60-4*k))&15]; } wwn[18]=0; report_text(wwn);
        } else { report_text("NOT ADVERTISED"); }
        report_text("\n  Sector count: "); report_number(p->identity.blocks);
        report_text("\n  Logical sector size: "); report_number(p->identity.sector_size);
        const struct pci_device *d=&p->hba->pci;
        char address[13]; for (unsigned int k=0;k<4;++k) { address[k]=digits[(d->segment>>(12-4*k))&15]; }
        address[4]=':'; address[5]=digits[d->bus>>4]; address[6]=digits[d->bus&15]; address[7]=':';
        address[8]=digits[d->device>>4]; address[9]=digits[d->device&15]; address[10]='.'; address[11]=digits[d->function&7]; address[12]=0;
        report_text("\n  AHCI controller: "); report_text(address); report_text("\n  AHCI port: "); report_number(p->number);
        report_text(p->identity.flush_ext ? "\n  Advertised FLUSH CACHE EXT: YES (NOT ISSUED)" : "\n  Advertised FLUSH CACHE EXT: NO");
        report_text(p->failed || !p->block || p->block->offline ? "\n  State: OFFLINE / PROTECTED\n\n" : "\n  State: ONLINE / PROTECTED\n\n");
    } }
    if (!found) { report_text("No successfully identified AHCI/SATA devices.\n"); }
    report_text("IDENTITY REPORT COMPLETE -- NO WRITE OR FLUSH COMMANDS\n");
}
#endif

#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_AUTH_DIAGNOSTIC)
#include <seyrix/storage.h>
#include <seyrix/panic.h>
static void physical_text(const char *s) { report_text(s); }
static void physical_hex(uint64_t n)
{
    char out[19]="0x"; static const char digits[]="0123456789abcdef";
    for (unsigned int i=0;i<16;++i) { out[2+i]=digits[(n>>(60-4*i))&15]; } out[18]=0; physical_text(out);
}
struct physical_predicates {
    struct ata_physical_predicates identity;
    bool pinned,registered,port_ok,controller_ok,online,writable,flushable;
    bool segment,bus,device,function,port,topology;
};
static struct physical_predicates physical_predicates(const struct sata_port *p)
{
    struct physical_predicates r={
        .identity=ata_physical_write_predicates(&p->identity,SEYRIX_PHYSICAL_SERIAL,SEYRIX_PHYSICAL_WWN_PRESENT,SEYRIX_PHYSICAL_WWN),
        .pinned=SEYRIX_PHYSICAL_PINNED,.registered=p->block!=0,
        .port_ok=!p->failed,.controller_ok=!p->hba->failed,
        .online=p->block && !p->block->offline,.writable=p->block && p->block->writable,.flushable=p->block && p->block->flushable,
        .segment=p->hba->pci.segment==SEYRIX_PHYSICAL_SEGMENT,.bus=p->hba->pci.bus==SEYRIX_PHYSICAL_BUS,
        .device=p->hba->pci.device==SEYRIX_PHYSICAL_DEVICE,.function=p->hba->pci.function==SEYRIX_PHYSICAL_FUNCTION,
        .port=p->number==SEYRIX_PHYSICAL_PORT
    };
    r.topology=!SEYRIX_PHYSICAL_PORT_STABLE || (r.segment && r.bus && r.device && r.function && r.port);
    return r;
}
static bool physical_matches(const struct sata_port *p)
{
    struct physical_predicates r=physical_predicates(p);
    return r.pinned && r.registered && r.port_ok && r.controller_ok && r.online &&
        r.writable && r.flushable && r.topology && ata_physical_predicates_match(r.identity);
}
static void physical_row(const char *field,const char *expected,const char *observed,bool pass)
{
    physical_text(field); physical_text(": expected ["); physical_text(expected);
    physical_text("] observed ["); physical_text(observed); physical_text(pass ? "] PASS\n" : "] FAIL\n");
}
static void physical_number_row(const char *field,uint64_t expected,uint64_t observed,bool pass)
{
    physical_text(field); physical_text(": expected ["); report_number(expected);
    physical_text("] observed ["); report_number(observed); physical_text(pass ? "] PASS\n" : "] FAIL\n");
}
static void physical_bool_row(const char *field,bool expected,bool observed,bool pass)
{
    physical_row(field,expected ? "yes" : "no",observed ? "yes" : "no",pass);
}
static size_t physical_length(const char *s,size_t bound)
{ size_t n=0; while (n<bound && s[n]) { ++n; } return n; }
static void physical_pci(uint16_t segment,uint8_t bus,uint8_t device,uint8_t function)
{
    static const char digits[]="0123456789abcdef"; char address[13];
    for (unsigned int k=0;k<4;++k) { address[k]=digits[(segment>>(12-4*k))&15]; }
    address[4]=':'; address[5]=digits[bus>>4]; address[6]=digits[bus&15]; address[7]=':';
    address[8]=digits[device>>4]; address[9]=digits[device&15]; address[10]='.'; address[11]=digits[function&7]; address[12]=0;
    physical_text(address);
}
/* Preserve the destructive build's identity/capability count (not topology or
 * online state). Both report and destructive selection use this exact helper. */
static unsigned int physical_match_count(struct sata_port **target)
{
    unsigned int matches=0; *target=0;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) { for (unsigned int j=0;j<AHCI_PORTS;++j) {
        struct sata_port *p=&hbas[i].port[j];
        if (p->block && ata_physical_write_target_valid(&p->identity,SEYRIX_PHYSICAL_SERIAL,SEYRIX_PHYSICAL_WWN_PRESENT,SEYRIX_PHYSICAL_WWN)) {
            ++matches; if (physical_matches(p)) { *target=p; }
        }
    } }
    return matches;
}
#ifdef SEYRIX_AUTH_DIAGNOSTIC
static void serial_bytes(const char *label,const char *bytes,size_t capacity)
{
    static const char hex[]="0123456789abcdef";
    physical_text(label); physical_text(" (index:hex):\n");
    for (size_t i=0;i<capacity;++i) {
        report_number(i); physical_text(":"); unsigned char b=(unsigned char)bytes[i];
        char out[3]={hex[b>>4],hex[b&15],0}; physical_text(out);
        physical_text(i%7==6 || i+1==capacity ? "\n" : " ");
    }
}
static void raw_serial_audit(const struct sata_port *p)
{
    physical_text("RAW ATA IDENTIFY SERIAL AUDIT -- OPCODE 0xEC\n");
    if (!p->diagnostic.raw_identify_valid) {
        physical_text("Raw response unavailable: IDENTIFY did not complete successfully.\n"); return;
    }
    const uint8_t *raw=p->diagnostic.raw_identify;
    physical_text("Raw serial field: exactly 20 bytes; no added terminator.\n");
    serial_bytes("Raw DMA bytes at offsets 20-39 (local index 0 = offset 20)",(const char *)raw+20,20);
    char swapped[20];
    for (unsigned int i=0;i<20;i+=2) { swapped[i]=(char)raw[20+i+1]; swapped[i+1]=(char)raw[20+i]; }
    physical_text("ATA words 10-19: canonical pair = raw[odd], raw[even].\n");
    physical_text("For canonical index i: raw offset = 20 + (i XOR 1).\n");
    serial_bytes("Word-swapped bytes before normalization",swapped,sizeof(swapped));
    physical_text("Production rules: nonprintable -> '?'; trim trailing spaces; append NUL.\n");
    struct ata_identity replay;
    bool parsed=ata_identify_parse(raw,&replay);
    bool consistent=parsed && !memcmp(replay.serial,p->identity.serial,sizeof(replay.serial));
    physical_bool_row("Frozen raw response production reparse",true,parsed,parsed);
    physical_bool_row("Raw/canonical consistency",true,consistent,consistent);
    physical_text("Canonical serial from original parse: ["); physical_text(p->identity.serial); physical_text("]\n");
    if (parsed) {physical_text("Canonical serial from frozen raw reparse: ["); physical_text(replay.serial); physical_text("]\n");}
}
static void serial_audit(const struct ata_identity *id)
{
    const char expected[]=SEYRIX_PHYSICAL_SERIAL;
    struct ata_serial_comparison s=ata_serial_compare(expected,id->serial);
    physical_text("SERIAL BYTE AUDIT -- SAME PRODUCTION COMPARISON\n");
    physical_number_row("Expected serial length",sizeof(expected)-1,s.expected_length,s.expected_length==sizeof(expected)-1);
    physical_text("Observed serial length: "); report_number(s.observed_length);
    physical_text("\nBuffer capacities expected/observed: "); report_number(sizeof(expected)); physical_text("/"); report_number(sizeof(id->serial));
    physical_text("\nTerminating-NUL index expected/observed: ");
    if (s.expected_length<21) { report_number(s.expected_length); } else { physical_text("NONE WITHIN CAPACITY"); }
    physical_text("/"); if (s.observed_length<21) { report_number(s.observed_length); } else { physical_text("NONE WITHIN CAPACITY"); }
    physical_text("\n"); serial_bytes("Expected serial bytes",expected,sizeof(expected));
    serial_bytes("Observed canonical serial bytes",id->serial,sizeof(id->serial));
    physical_text("Comparison stop index: "); report_number(s.stop_index); physical_text("\nFirst mismatching index/value: ");
    if (s.match) { physical_text("NONE (including terminating NUL)\n"); }
    else if (s.stop_index<sizeof(expected) && s.stop_index<sizeof(id->serial)) {
        report_number(s.stop_index); physical_text("\n");
        serial_bytes("Expected mismatch byte",expected+s.stop_index,1);
        serial_bytes("Observed mismatch byte",id->serial+s.stop_index,1);
    } else { physical_text("CAPACITY/TERMINATION FAILURE\n"); }
    physical_bool_row("serial && observed",true,s.input_present,s.input_present);
    physical_bool_row("*serial != 0",true,s.nonempty,s.nonempty);
    physical_bool_row("n < 21",true,s.within_capacity,s.within_capacity);
    physical_bool_row("!serial[n]",true,s.expected_nul,s.expected_nul);
    physical_bool_row("!observed[n]",true,s.observed_nul,s.observed_nul);
    if (s.within_capacity) {
        physical_bool_row("Loop stop serial[n]!=0",false,s.stop_expected_nonzero,!s.stop_expected_nonzero);
        physical_bool_row("Loop stop serial[n]==observed[n]",true,s.stop_bytes_equal,s.stop_bytes_equal);
    } else { physical_text("Loop stop byte expressions: NOT EVALUATED (n >= capacity)\n"); }
    physical_bool_row("Serial predicate conjunction",true,s.match,s.match);
    physical_text("Loop: n<21 && serial[n]!=0 && serial[n]==observed[n]\n");
}
#endif
static void physical_preflight(const struct sata_port *p,unsigned int matches)
{
    const struct ata_identity *id=&p->identity;
    struct physical_predicates r=physical_predicates(p);
    physical_text("AUTHORIZATION PREFLIGHT -- WRITES AND FLUSHES DISARMED\nDevice (display only): ");
    physical_text(p->block ? p->block->name : "UNREGISTERED"); physical_text("\n");
    if (!p->diagnostic.parsed) { physical_text("IDENTIFY NOT PARSED -- identity fields below are unavailable/defaults; registration cannot pass.\n"); }
    physical_row("Backend","AHCI/SATA","AHCI/SATA",true);
    physical_row("Model","Patriot Burst",id->model,r.identity.model);
    physical_number_row("Model length",sizeof("Patriot Burst")-1,physical_length(id->model,sizeof(id->model)),r.identity.model);
    physical_row("Serial",SEYRIX_PHYSICAL_SERIAL,id->serial,r.identity.serial);
    struct ata_serial_comparison serial_comparison=ata_serial_compare(SEYRIX_PHYSICAL_SERIAL,id->serial);
    physical_number_row("Serial length",serial_comparison.expected_length,serial_comparison.observed_length,serial_comparison.lengths_equal);
    physical_number_row("Sector count",UINT64_C(468862128),id->blocks,r.identity.blocks);
    physical_number_row("Logical sector size",512,id->sector_size,r.identity.sector_size);
    physical_bool_row("WWN advertised",SEYRIX_PHYSICAL_WWN_PRESENT,id->wwn_present,r.identity.wwn);
    if (SEYRIX_PHYSICAL_WWN_PRESENT) {
        physical_text("WWN: expected ["); physical_hex(SEYRIX_PHYSICAL_WWN);
        physical_text("] observed ["); physical_hex(id->wwn);
        physical_text(r.identity.wwn ? "] PASS\n" : "] FAIL\n");
    }
    physical_bool_row("Pinned policy",true,SEYRIX_PHYSICAL_PINNED,r.pinned);
    physical_bool_row("Stable topology policy",true,SEYRIX_PHYSICAL_PORT_STABLE,SEYRIX_PHYSICAL_PORT_STABLE);
    physical_text("PCI: expected ["); physical_pci(SEYRIX_PHYSICAL_SEGMENT,SEYRIX_PHYSICAL_BUS,SEYRIX_PHYSICAL_DEVICE,SEYRIX_PHYSICAL_FUNCTION);
    physical_text("] observed ["); physical_pci(p->hba->pci.segment,p->hba->pci.bus,p->hba->pci.device,p->hba->pci.function);
    physical_text(r.segment && r.bus && r.device && r.function ? "] PASS\n" : "] FAIL\n");
    physical_number_row("AHCI port",SEYRIX_PHYSICAL_PORT,p->number,r.port);
    physical_bool_row("Topology policy match",true,r.topology,r.topology);
    physical_bool_row("FLUSH CACHE EXT",true,id->flush_ext,r.identity.flush_ext);
    physical_number_row("Uniqueness (identity/capability matches)",1,matches,matches==1);
    physical_bool_row("Port failed",false,p->failed,r.port_ok);
    physical_bool_row("Controller failed",false,p->hba->failed,r.controller_ok);
    physical_bool_row("Block registered",true,p->block!=0,r.registered);
    physical_row("Block offline","no",p->block ? (p->block->offline ? "yes" : "no") : "UNREGISTERED",r.online);
    physical_bool_row("Block writable",true,p->block && p->block->writable,r.writable);
    physical_bool_row("Block flushable",true,p->block && p->block->flushable,r.flushable);
    physical_text(physical_matches(p) ? "complete_match = true\n" : "complete_match = false\n");
    physical_text("complete_match_count = "); report_number(matches); physical_text("\n");
    physical_bool_row("Combined authorization",true,physical_matches(p) && matches==1,physical_matches(p) && matches==1);
#ifdef SEYRIX_AUTH_DIAGNOSTIC
    /* Keep the serial forensic evidence at the end for the physical photo. */
    raw_serial_audit(p);
    serial_audit(id);
    physical_row("Serial",SEYRIX_PHYSICAL_SERIAL,id->serial,r.identity.serial);
    physical_number_row("Serial length",serial_comparison.expected_length,serial_comparison.observed_length,serial_comparison.lengths_equal);
    physical_text(physical_matches(p) ? "complete_match = true\n" : "complete_match = false\n");
    physical_text("complete_match_count = "); report_number(matches); physical_text("\n");
    physical_bool_row("Combined authorization",true,physical_matches(p) && matches==1,physical_matches(p) && matches==1);
#endif
}
#if defined(SEYRIX_4K_RUNBOUND) || defined(SEYRIX_4K_RUNBOUND_VERIFY)
#include "physical_run_console.inc"
#endif
#ifdef SEYRIX_AUTH_DIAGNOSTIC
#if defined(SEYRIX_PATRIOT_4K_VERIFY) && !defined(SEYRIX_4K_RUNBOUND_VERIFY)
#include <seyrix/physical_acceptance.h>
static void patriot_verify_report(const char *stage,uint64_t value)
{ physical_text(stage); physical_text(": "); report_number(value); physical_text("\n"); }
#endif
void ahci_authorization_report(void)
{
#if SEYRIX_BOOT_TRACE
    framebuffer_boot_trace(32);
#endif
    struct sata_port *unused;
    unsigned int matches=physical_match_count(&unused);
#if SEYRIX_BOOT_TRACE
    framebuffer_boot_trace(33);
#endif
#ifdef SEYRIX_PARTITION_PREFLIGHT
    physical_text("PHASE 7D READ-ONLY PREFLIGHT -- IDENTIFY AND EXACT-TARGET GPT READS\nCapability flags describe production availability; no write/flush callbacks exist.\n");
#else
    physical_text("PHASE 7D AUTHORIZATION DIAGNOSTIC -- IDENTIFY ONLY\nCapability flags describe production availability; no write/flush callbacks exist.\n");
#endif
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) { for (unsigned int j=0;j<AHCI_PORTS;++j) {
        const struct sata_port *p=&hbas[i].port[j];
        if (p->hba && (p->identity.blocks || p->diagnostic.presence || p->diagnostic.identify_submitted)) { physical_preflight(p,matches); }
    } }
#if SEYRIX_BOOT_TRACE
    framebuffer_boot_trace(35);
#endif
#ifdef SEYRIX_PARTITION_PREFLIGHT
#ifdef SEYRIX_4K_RUNBOUND_VERIFY
    const unsigned int diagnostic_count=8;
    physical_text("READ-ONLY RUNBOUND PREFLIGHT -- ZERO WRITE/FLUSH\nScratch: 468861000..468861007; 8 sectors; 4096 bytes.\n");
#else
    const unsigned int diagnostic_count=32;
    physical_text("READ-ONLY PARTITION PREFLIGHT -- WRITES AND FLUSHES NOT ARMED\nProposed scratch: 468861000..468861031; 32 sectors; 16384 bytes.\n");
#endif
    struct sata_port *target=0;
    if (physical_match_count(&target)!=1 || !target || !physical_matches(target)) {
        physical_text("SCRATCH AUDIT FAIL: exact unique target unavailable; no sector reads.\n");
    } else {
        static struct gpt_table layout;
        struct gpt_scratch_evidence evidence;
        enum gpt_result result=gpt_scratch_inspect(target->block,UINT64_C(468861000),diagnostic_count,&layout,&evidence);
        physical_text("GPT audit result code: "); report_number(result); physical_text("\n");
        for (unsigned int i=0;i<layout.count;++i) {
            physical_text("Partition "); report_number(layout.partitions[i].index);
            physical_text(" first="); report_number(layout.partitions[i].first);
            physical_text(" last="); report_number(layout.partitions[i].last); physical_text("\n");
        }
        physical_text(result==GPT_OK ? "GPT structural clearance PASS: both CRCs, arrays, usable bounds and partition exclusion.\n" : "GPT structural clearance FAIL: absent, unreadable, invalid, overlapping or unsupported metadata.\n");
        if (result!=GPT_OK) {
            physical_text("SCRATCH APPROVAL REJECTED: structural or evidence read failure.\n");
        } else {
            physical_text("Bounded signature flags (FS=1 RAID=2 LVM=4): "); report_number(evidence.signatures); physical_text("\n");
            physical_text(evidence.scratch_nonzero ? "Scratch content: NONZERO; unknown ownership.\n" : "Scratch content: ZERO; ownership still unknown.\n");
            physical_text("Samples: scratch, first 16, last 256, first 8 partition sectors; not exhaustive.\n");
            physical_text("SCRATCH APPROVAL PENDING: unpartitioned space is not a reservation; filesystem/orphan metadata ownership unproven.\n");
        }
    }
#if defined(SEYRIX_PATRIOT_4K_VERIFY) && !defined(SEYRIX_4K_RUNBOUND_VERIFY)
    /* Re-select exact unique target, audit both GPT copies for the exact extent,
     * reject signatures; matching deterministic bytes alone proves no new run. */
    struct sata_port *verify_target=0;
    static struct gpt_table verify_layout;
    static uint8_t verify_scratch[ACCEPTANCE_BYTES];
    struct gpt_scratch_evidence verify_evidence;
    if (physical_match_count(&verify_target)==1 && verify_target && physical_matches(verify_target) &&
        gpt_scratch_inspect(verify_target->block,ACCEPTANCE_FIRST,ACCEPTANCE_COUNT,&verify_layout,&verify_evidence)==GPT_OK &&
        !(verify_evidence.signatures & (GPT_SIGNATURE_RAID|GPT_SIGNATURE_LVM)) &&
        block_read(verify_target->block,ACCEPTANCE_FIRST,ACCEPTANCE_COUNT,verify_scratch,sizeof(verify_scratch))==BLOCK_OK &&
        !gpt_storage_signatures(verify_scratch,sizeof(verify_scratch)) &&
        !acceptance_gpt_marker(verify_scratch,sizeof(verify_scratch))) {
        bool match=acceptance_verify(verify_target->block,patriot_verify_report);
        physical_text(match ? "4K READ-ONLY BYTE MATCH; PERSISTENCE INCONCLUSIVE WITHOUT MATCHING SUCCESSFUL RUN COMMITMENT\n" : "4K READ-ONLY BYTE MISMATCH; PERSISTENCE NOT ESTABLISHED\n");
    } else { physical_text("4K VERIFIER REJECTED: fresh identity/GPT/signature clearance failed\n"); }
    physical_text("4K VERIFIER COMPLETE -- ZERO WRITE/FLUSH; NO ARMING\n");
#endif
#ifdef SEYRIX_4K_RUNBOUND_VERIFY
    run_persistence_verifier();
#endif
    physical_text("PREFLIGHT COMPLETE -- ZERO WRITE/FLUSH; NO CONFIRMATION OR ACCEPTANCE MODE\n");
#endif
    physical_text("AUTHORIZATION REPORT COMPLETE -- NO WRITE OR FLUSH; REVIEW READY\nPage Up / Page Down: history; End: newest. Character input ignored.\n");
}
#endif
#ifdef SEYRIX_PHYSICAL_WRITE
static void physical_inventory(void)
{
    tty_clear();
    physical_text("PHYSICAL WRITE TEST: DISARMED; no automatic start.\nDiscovered storage devices:\n");
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        irq_state f=arch_irq_save(); struct block_device *d=block_at(i);
        if (!d || d->parent) { arch_irq_restore(f); continue; }
        physical_text(d->name); physical_text(" sectors="); report_number(d->blocks);
        physical_text(" sector-bytes="); report_number(d->sector_size);
        physical_text(d->offline ? " OFFLINE" : " ONLINE"); physical_text(d->writable ? " write-capable" : " read-only");
        struct sata_port *port=0;
        for (unsigned int a=0;a<AHCI_CONTROLLERS;++a) { for (unsigned int b=0;b<AHCI_PORTS;++b) {
            if (hbas[a].port[b].block==d) { port=&hbas[a].port[b]; }
        } }
        if (port) {
            physical_text("\n  Backend: AHCI; model: "); physical_text(port->identity.model);
            physical_text("\n  Serial: "); physical_text(port->identity.serial);
            physical_text("; WWN: "); if (port->identity.wwn_present) { physical_hex(port->identity.wwn); } else { physical_text("NOT ADVERTISED"); }
            physical_text("\n  Controller segment/bus/device/function: "); physical_hex(port->hba->pci.segment); physical_text("/"); physical_hex(port->hba->pci.bus);
            physical_text("/"); physical_hex(port->hba->pci.device); physical_text("/"); physical_hex(port->hba->pci.function);
            physical_text("; AHCI port: "); report_number(port->number);
            physical_text(port->identity.flush_ext ? "; FLUSH CACHE EXT: supported" : "; FLUSH CACHE EXT: unavailable");
            physical_text(physical_matches(port) ? "\n  EXACT PINNED CANDIDATE; CONFIRMATION REQUIRED" : "\n  PROTECTED / FORBIDDEN: identity or capability does not match");
        } else { physical_text("\n  PROTECTED / FORBIDDEN: NON-AHCI DEVICE (includes Windows NVMe)"); }
        physical_text("\n"); arch_irq_restore(f);
    }
    physical_text("Protected devices: Windows NVMe FORBIDDEN; Toshiba SATA FORBIDDEN; all non-target devices FORBIDDEN.\n");
}
void ahci_physical_writetest(void)
{
    physical_inventory();
    if (!SEYRIX_PHYSICAL_PINNED) {
        physical_text("PHYSICAL WRITE TEST REFUSED -- EXPECTED SERIAL/WWN/PORT POLICY NOT PINNED; DISCOVERY ONLY; NO WRITE OR FLUSH.\n"); return;
    }
    struct sata_port *target=0; unsigned int matches=physical_match_count(&target);
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) { for (unsigned int j=0;j<AHCI_PORTS;++j) {
        const struct sata_port *p=&hbas[i].port[j];
        if (p->block) { physical_preflight(p,matches); }
    } }
    if (matches!=1 || !target) { physical_text("PHYSICAL WRITE TEST REFUSED -- IDENTITY/CAPABILITY/PORT MISMATCH OR AMBIGUOUS IDENTITY; NO WRITE OR FLUSH.\n"); return; }
    irq_state f=arch_irq_save(); bool retained=block_retain(target->block); arch_irq_restore(f);
    if (!retained) { physical_text("PHYSICAL WRITE TEST REFUSED -- RETAIN FAILED; NO WRITE OR FLUSH.\n"); return; }
    physical_text("DESTRUCTIVE WRITE TEST\nTarget: Patriot Burst\nBackend: AHCI\nDevice (display only): "); physical_text(target->block->name);
    physical_text("\nMatched serial: "); physical_text(target->identity.serial);
    physical_text("\nWWN: "); if (target->identity.wwn_present) { physical_hex(target->identity.wwn); } else { physical_text("NOT ADVERTISED"); }
    static const char digits[]="0123456789abcdef";
    const struct pci_device *pci=&target->hba->pci;
    char address[13];
    for (unsigned int k=0;k<4;++k) { address[k]=digits[(pci->segment>>(12-4*k))&15]; }
    address[4]=':'; address[5]=digits[pci->bus>>4]; address[6]=digits[pci->bus&15]; address[7]=':';
    address[8]=digits[pci->device>>4]; address[9]=digits[pci->device&15]; address[10]='.'; address[11]=digits[pci->function&7]; address[12]=0;
    physical_text("\nAHCI controller: "); physical_text(address);
    physical_text("\nAHCI port: "); report_number(target->number);
    physical_text("\nAdvertised FLUSH CACHE EXT: YES\nCapacity: 468862128 sectors\nSector size: 512\nScratch LBA: 468861000..468861031\n");
    physical_text("Awaiting interactive confirmation; writes and flushes remain blocked.\n");
    if (!tty_physical_confirmation()) { physical_text("PHYSICAL WRITE TEST REFUSED -- CONFIRMATION MISMATCH; NO WRITE OR FLUSH.\n"); goto release; }
    /* Re-identify after human input: a cached pre-prompt identity is insufficient. */
    if (!physical_matches(target) || !ahci_sata_present(prd(target,0x28),prd(target,0x24))) {
        physical_text("PHYSICAL WRITE TEST REFUSED -- TARGET STATE CHANGED; NO WRITE OR FLUSH.\n"); goto release;
    }
    f=arch_irq_save();
    if (target->busy || target->outstanding) { arch_irq_restore(f); physical_text("PHYSICAL WRITE TEST REFUSED -- TARGET BUSY; NO WRITE OR FLUSH.\n"); goto release; }
    target->busy=true; arch_irq_restore(f);
    enum block_result r=submit(target,0xec,0,0,512);
    struct ata_identity fresh;
    bool same=r==BLOCK_OK && ata_identify_parse(target->bounce.address,&fresh) &&
        ata_physical_write_target_valid(&fresh,SEYRIX_PHYSICAL_SERIAL,SEYRIX_PHYSICAL_WWN_PRESENT,SEYRIX_PHYSICAL_WWN);
    f=arch_irq_save(); target->busy=false; arch_irq_restore(f);
    if (!same || !physical_matches(target)) {
        physical_text("PHYSICAL WRITE TEST REFUSED -- POST-CONFIRMATION IDENTIFY FAILED/MISMATCH; NO WRITE OR FLUSH.\n"); goto release;
    }
    f=arch_irq_save(); bool armed=block_physical_authorize(target->block); arch_irq_restore(f);
    if (!armed) { physical_text("PHYSICAL WRITE TEST REFUSED -- AUTHORIZATION FAILED; NO WRITE OR FLUSH.\n"); goto release; }
    bool restored=storage_write_scratch(target->block,UINT64_C(468861000),32);
    block_physical_disarm();
    if (restored) { physical_text("PHYSICAL WRITE TEST PASS -- ORIGINAL DATA RESTORED\n"); }
release:
    f=arch_irq_save(); block_release(target->block); arch_irq_restore(f);
}
#endif
#endif

#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
#include "physical_acceptance_ahci.inc"
#endif
