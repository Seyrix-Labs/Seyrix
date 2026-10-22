#include <seyrix/virtio_block.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/dma.h>
#include <seyrix/sync.h>
#include <seyrix/scheduler.h>
#include <seyrix/time.h>
#include <seyrix/memory.h>
#include <seyrix/gpt.h>
#include <seyrix/log.h>
#include <seyrix/tty.h>
#define DEVICES 8u
#define QUEUE 8u
#define MMIO UINT64_C(0xffffffffaf000000)
struct vblk {
    struct pci_device pci; struct vblk_cap cap[4]; struct pci_bar bars[6];
    struct pci_mapping map[4]; struct pci_irq *irq;
    struct dma_region ring,request,bounce; struct block_device *block;
    uint64_t blocks,features,notify,waiter,deadline; uint32_t sector,expected;
    uint16_t available,used; enum block_result result;
    bool bar_valid[6],present,ready,failed,stopping,cleaned,quiesced,busy,outstanding,done;
};
static struct vblk devices[DEVICES];
static bool initialized;
#ifndef R8
#define R8(d,i,o) (*(volatile uint8_t *)((d)->map[i].pointer+(o)))
#define R16(d,i,o) (*(volatile uint16_t *)((d)->map[i].pointer+(o)))
#define R32(d,i,o) (*(volatile uint32_t *)((d)->map[i].pointer+(o)))
#endif
static void address(struct vblk *d,unsigned int offset,uint64_t value)
{ R32(d,0,offset)=(uint32_t)value; R32(d,0,offset+4)=(uint32_t)(value>>32); }
static void fail(struct vblk *d,enum block_result result)
{
    d->failed=true; d->result=result; if (d->block) { block_offline(d->block); }
    if (d->map[0].active) { R8(d,0,20)|=128; }
    if (d->waiter) { (void)thread_wake(d->waiter); }
}
static bool reset(struct vblk *d)
{
    if (!d->map[0].active) { return true; }
    R8(d,0,20)=0;
    uint64_t deadline=kernel_ticks()+100;
    for (unsigned int i=0;i<1000000;++i) {
        if (!R8(d,0,20)) { __asm__ volatile("mfence":::"memory"); return true; }
        if (kernel_ticks()>=deadline) { break; } thread_yield();
    } return false;
}
static void interrupt(void *context)
{
    struct vblk *d=context;
    uint8_t isr=R8(d,2,0); /* Read-to-clear also acknowledges INTx. */
    if (d->failed || d->stopping) { return; }
    if (isr&~3u || (isr&2) || (R8(d,0,20)&0xc0)) { fail(d,BLOCK_IO); return; }
    if (!(isr&1) && pci_interrupt_mode(d->irq)!=PCI_IRQ_MSIX) { return; }
    volatile uint8_t *ring=d->ring.address;
    uint16_t next=*(volatile uint16_t *)(ring+2050);
    __asm__ volatile("lfence":::"memory");
    if (next==d->used) { return; }
    if (!d->outstanding || (uint16_t)(next-d->used)!=1) { fail(d,BLOCK_IO); return; }
    volatile uint32_t *entry=(volatile uint32_t *)(ring+2052+(d->used%QUEUE)*8);
    uint8_t status=*((volatile uint8_t *)d->request.address+16);
    if (entry[0]!=0 || status>2 || (status==0 && entry[1]!=d->expected+1) || entry[1]>d->expected+1 || !entry[1]) { fail(d,BLOCK_IO); return; }
    d->used=next; d->outstanding=false; d->done=true;
    d->result=status==0 ? BLOCK_OK : status==2 ? BLOCK_UNSUPPORTED : BLOCK_IO;
    if (d->waiter) { (void)thread_wake(d->waiter); }
}
void virtio_block_tick(void)
{
    for (unsigned int i=0;i<DEVICES;++i) {
        struct vblk *d=&devices[i];
        if (d->ready && !d->failed && d->outstanding && kernel_ticks()>=d->deadline) { fail(d,BLOCK_TIMEOUT); }
    }
}
static enum block_result transfer_blocks(void *context,uint64_t lba,uint32_t count,void *buffer,size_t bytes,bool writing,bool flushing,bool identity)
{
    struct vblk *d=context;
    if (!arch_irq_enabled() || irq_in_dispatch()) { return BLOCK_INVALID; }
    if (!flushing && (!buffer || !count || bytes!=(uint64_t)count*d->sector || !arch_irq_enabled() || irq_in_dispatch())) { return BLOCK_INVALID; }
    if (!flushing && (lba>=d->blocks || count>d->blocks-lba)) { return BLOCK_RANGE; }
    irq_state f=arch_irq_save();
    if (!d->ready || d->failed || d->stopping || d->busy || d->outstanding) { arch_irq_restore(f); return d->busy || d->outstanding ? BLOCK_BUSY : BLOCK_IO; }
    d->busy=true;
    enum block_result result=BLOCK_OK; bool submitted=false;
    while ((count || flushing) && !d->failed) {
        uint32_t n=count>VBLK_TRANSFER/d->sector ? VBLK_TRANSFER/d->sector : count;
        uint32_t length=identity ? 20 : n*d->sector;
        if (identity) { memset(d->bounce.address,0,20); }
        if (writing && length) { memcpy(d->bounce.address,buffer,length); }
        if (R8(d,0,20)!=15 || !vblk_build(d->ring.address,d->request.device_address,d->bounce.device_address,flushing ? 512 : length)) { fail(d,BLOCK_IO); break; }
        uint64_t *header=d->request.address; header[0]=identity ? 8 : flushing ? 4 : writing ? 1 : 0;
        struct vblk_desc *desc=d->ring.address;
        if (writing) { desc[1].flags=1; }
        if (flushing) { desc[0].next=2; } header[1]=lba*(d->sector/512);
        *((volatile uint8_t *)d->request.address+16)=0xff;
        volatile uint16_t *avail=(volatile uint16_t *)((uint8_t *)d->ring.address+1024);
        avail[2+d->available%QUEUE]=0;
        submitted=true; d->outstanding=true; d->done=false; d->expected=writing || flushing ? 0 : length; d->result=BLOCK_IO;
        d->waiter=thread_current_id(); d->deadline=kernel_ticks()+500;
        __asm__ volatile("sfence":::"memory"); avail[1]=++d->available;
        __asm__ volatile("mfence":::"memory"); R16(d,1,d->notify)=0;
        while (!d->done && !d->failed) { thread_block_locked(); }
        d->waiter=0; result=d->result;
        if (result!=BLOCK_OK) { if (writing || flushing) { result=BLOCK_WRITE_UNKNOWN; } break; }
        if (!writing && !flushing) { memcpy(buffer,d->bounce.address,length); }
        if (flushing || identity) { break; }
        buffer=(uint8_t *)buffer+length; lba+=n; count-=n;
    }
    if (d->failed) { result=(writing || flushing) && submitted ? BLOCK_WRITE_UNKNOWN : d->result; }
    d->busy=false; arch_irq_restore(f); return result;
}
static enum block_result read_blocks(void *c,uint64_t l,uint32_t n,void *b,size_t z)
{ return transfer_blocks(c,l,n,b,z,false,false,false); }
static enum block_result write_blocks(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{ return transfer_blocks(c,l,n,(void *)b,z,true,false,false); }
static enum block_result flush_blocks(void *c)
{ struct vblk*d=c;enum block_result r=transfer_blocks(c,0,0,0,0,false,true,false);if(r!=BLOCK_OK)block_error_set(d->block,BLOCK_OP_VIRTIO_FLUSH,r,*((volatile uint8_t *)d->request.address+16),0,r==BLOCK_WRITE_UNKNOWN?500:0,r==BLOCK_WRITE_UNKNOWN?"VirtIO flush completion failed or timed out":"VirtIO flush failed before submission");return r; }
#ifdef SEYRIX_PHASE8A
bool virtio_block_sxfs_identity(struct block_device *block)
{
#ifdef SEYRIX_PHASE8C
    static const char expected[20]="SEYRIX-SXFS-8C";
    const uint64_t sectors=524288;
#elif defined(SEYRIX_PHASE8B)
    static const char expected[20]="SEYRIX-SXFS-8B";
    const uint64_t sectors=32768;
#else
    static const char expected[20]="SEYRIX-SXFS-8A";
    const uint64_t sectors=38;
#endif
    for (unsigned int i=0;i<DEVICES;++i) {
        struct vblk *d=&devices[i];
        if (d->block!=block || !d->ready || d->failed || d->stopping ||
            d->pci.segment!=0 || d->pci.bus!=0 || d->pci.device!=6 || d->pci.function!=0 ||
            block->parent || block->sector_size!=512 || block->blocks!=sectors ||
            !block->writable || !block->flushable || block->driver!=BLOCK_DRIVER_VIRTIO) { continue; }
        unsigned char id[512]={0};
        if (transfer_blocks(d,0,1,id,512,false,false,true)!=BLOCK_OK) { return false; }
        for (unsigned int j=0;j<20;++j) { if (id[j]!=(unsigned char)expected[j]) { return false; } }
        return true;
    }
    return false;
}
#endif
static void cleanup(struct vblk *d)
{
    if (d->cleaned) { return; } d->stopping=true; d->ready=false;
    if (d->block) { block_offline(d->block); }
    bool quiet=true;
    if (d->irq) {
        bool disabled=pci_interrupt_disable(d->irq);
        bool released=disabled && pci_release_interrupt(d->irq);
        quiet=disabled && released; if (released) { d->irq=0; }
    }
    quiet=reset(d) && quiet;
    pci_command(d->pci,(uint16_t)((pci_read(d->pci,4)|0x400u)&~4u));
    if (pci_read(d->pci,4)&4u) { quiet=false; }
    irq_state f=arch_irq_save();
    if (d->block) {
        for (unsigned int i=BLOCK_LIMIT;i>0;--i) { struct block_device *p=block_at(i-1); if (p && p->parent==d->block) { quiet=block_unregister(p) && quiet; } }
        if (block_unregister(d->block)) { d->block=0; } else { quiet=false; }
    }
    arch_irq_restore(f);
    struct dma_region *regions[]={&d->ring,&d->request,&d->bounce};
    bool dma_quiet=quiet;
    if (dma_quiet) {
        for (unsigned int i=0;i<3;++i) {
            if (regions[i]->physical && regions[i]->ownership==DMA_OWNERSHIP_DEVICE &&
                !dma_device_quiesced(regions[i])) { dma_quiet=false; }
        }
    }
    if (dma_quiet) {
        for (unsigned int i=0;i<3;++i) {
            if (regions[i]->physical && !dma_release(regions[i])) { dma_quiet=false; }
        }
    }
    if (!dma_quiet) {
        quiet=false;
        for (unsigned int i=0;i<3;++i) { dma_quarantine(regions[i]); }
    }
    if (quiet) {
        /* Several VirtIO capabilities may share a BAR page. Drop borrowed
         * views before the mapping that owns those PTEs. */
        for (unsigned int borrowed=1;borrowed<=2;++borrowed) {
            for (unsigned int i=0;i<4;++i) {
                if (d->map[i].active && d->map[i].borrowed==(borrowed==1) &&
                    !pci_unmap_bar(&d->map[i])) { quiet=false; }
            }
        }
    }
    d->failed=true; d->cleaned=true;d->quiesced=quiet;
    log_text(quiet ? "VirtIO resources: quiesced and released.\n" : "VirtIO resources: quarantined.\n");
}
static bool capabilities(struct vblk *d)
{
    uint8_t at; uint16_t status; bool seen[256]={0},occupied[256]={0},found[4]={0};
    if (!pci_config_read16(d->pci,6,&status) || !(status&16) || !pci_config_read8(d->pci,0x34,&at)) { return false; }
    while (at) {
        uint8_t id,next,len,type,bar; unsigned int body=4;
        if (at<0x40 || (at&3) || at>252 || seen[at]) { return false; } seen[at]=true;
        if (!pci_config_read8(d->pci,at,&id) || !pci_config_read8(d->pci,at+1,&next)) { return false; }
        if (id==9) {
            if (at>240 || !pci_config_read8(d->pci,at+2,&len) || len<16 || len>256u-at ||
                !pci_config_read8(d->pci,at+3,&type) || !pci_config_read8(d->pci,at+4,&bar)) { return false; }
            body=len;
            if (type>=1 && type<=4) {
                struct vblk_cap c={.bar=bar};
                if (found[type-1] || !pci_config_read32(d->pci,at+8,&c.offset) || !pci_config_read32(d->pci,at+12,&c.length) ||
                    bar>=6) { return false; }
                if (!d->bar_valid[bar]) {
                    if (!pci_probe_bar_size(d->pci,bar,&d->bars[bar])) { return false; }
                    d->bar_valid[bar]=true;
                }
                if (!vblk_cap_valid(&d->bars[bar],&c,type)) { return false; }
                if (type==2 && (len<20 || !pci_config_read32(d->pci,at+16,&c.multiplier))) { return false; }
                d->cap[type-1]=c; found[type-1]=true;
            }
        } else if (id==17) { body=12; }
        else if (id==5) {
            uint16_t control;
            if (!pci_config_read16(d->pci,at+2,&control)) { return false; }
            body=(control&128) ? 14 : 10;
            if (control&256) { body=(control&128) ? 24 : 20; }
        }
        if (body>256u-at) { return false; }
        for (unsigned int i=at;i<at+body;++i) { if (occupied[i]) { return false; } occupied[i]=true; }
        at=next;
    }
    for (unsigned int i=0;i<4;++i) { if (!found[i]) { return false; } }
    for (unsigned int i=0;i<4;++i) {
        for (unsigned int j=0;j<i;++j) {
            struct vblk_cap *a=&d->cap[i],*b=&d->cap[j];
            if (a->bar==b->bar) {
                /* Physical range overlap, including independent capabilities. */
                if ((uint64_t)a->offset+a->length>b->offset && (uint64_t)b->offset+b->length>a->offset) { return false; }
            }
        }
    } return true;
}
static bool setup(struct vblk *d,unsigned int index)
{
    uint8_t revision;
    if (!pci_config_read8(d->pci,8,&revision) || revision!=1 || !pci_interrupt_quiesce(d->pci)) { return false; }
    pci_command(d->pci,(uint16_t)((pci_read(d->pci,4)|2u|0x400u)&~4u));
    if (!capabilities(d)) { return false; }
    struct pci_mmio_range excluded[4];
    for (unsigned int i=0;i<4;++i) {
        struct vblk_cap *c=&d->cap[i];
        if (c->bar>=6 || !d->bar_valid[c->bar] ||
            !pci_map_bar(d->pci,c->bar,&d->bars[c->bar],c->offset,c->length,MMIO+index*0x80000u+i*0x20000u,&d->map[i])) { return false; }
        excluded[i]=(struct pci_mmio_range){d->bars[c->bar].base+c->offset,c->length};
    }
    if (!reset(d)) { return false; }
    R8(d,0,20)=1; R8(d,0,20)=3;
    R32(d,0,0)=0; uint64_t offered=R32(d,0,4);
    R32(d,0,0)=1; offered|=(uint64_t)R32(d,0,4)<<32;
    if (!(offered&(UINT64_C(1)<<32))) { return false; }
    d->features=offered&((UINT64_C(1)<<32)|(1u<<5)|(1u<<6)|(1u<<9));
    R32(d,0,8)=0; R32(d,0,12)=(uint32_t)d->features;
    R32(d,0,8)=1; R32(d,0,12)=1;
    R8(d,0,20)=11; if (R8(d,0,20)!=11) { return false; }
    bool stable=false;
    for (unsigned int i=0;i<100;++i) {
        uint8_t generation=R8(d,0,21);
        uint64_t sectors=R32(d,3,0); sectors|=(uint64_t)R32(d,3,4)<<32;
        d->sector=512;
        if (d->features&(1u<<6)) { if (d->cap[3].length<24) { return false; } d->sector=R32(d,3,20); }
        __asm__ volatile("lfence":::"memory");
        if (generation==R8(d,0,21)) { stable=vblk_geometry(sectors,d->sector,&d->blocks); break; }
    }
    if (!stable || !pci_request_interrupt_ex(d->pci,interrupt,d,PCI_IRQ_DEFAULT,excluded,4,&d->irq)) { return false; }
    R16(d,0,16)=pci_interrupt_mode(d->irq)==PCI_IRQ_MSIX ? 0 : 0xffff;
    if (R16(d,0,16)!=(pci_interrupt_mode(d->irq)==PCI_IRQ_MSIX ? 0 : 0xffff)) { return false; }
    R16(d,0,22)=0;
    uint16_t maximum=R16(d,0,24);
    if (!R16(d,0,18) || maximum<QUEUE || maximum>32768 || (maximum&(maximum-1)) || R16(d,0,28)) { return false; }
    R16(d,0,24)=QUEUE; if (R16(d,0,24)!=QUEUE) { return false; }
    if (!vblk_notify_offset(R16(d,0,30),d->cap[1].multiplier,d->cap[1].length,&d->notify)) { return false; }
    R16(d,0,26)=pci_interrupt_mode(d->irq)==PCI_IRQ_MSIX ? 0 : 0xffff;
    if (R16(d,0,26)!=(pci_interrupt_mode(d->irq)==PCI_IRQ_MSIX ? 0 : 0xffff)) { return false; }
    if (!dma_alloc_pages(&d->ring,1) || !dma_alloc_pages(&d->request,1) || !dma_alloc_pages(&d->bounce,VBLK_TRANSFER/4096)) { return false; }
    if (!vblk_build(d->ring.address,d->request.device_address,d->bounce.device_address,512) || (d->ring.device_address&4095) || d->ring.device_address>UINT64_MAX-4096) { return false; }
    if (!dma_device_publish(&d->ring) || !dma_device_publish(&d->request) || !dma_device_publish(&d->bounce)) { return false; }
    address(d,32,d->ring.device_address); address(d,40,d->ring.device_address+1024); address(d,48,d->ring.device_address+2048);
    __asm__ volatile("sfence":::"memory"); R16(d,0,28)=1;
    if (R16(d,0,28)!=1 || !pci_interrupt_enable(d->irq)) { return false; }
    pci_command(d->pci,(uint16_t)(pci_read(d->pci,4)|6u));
    R8(d,0,20)=15; if (R8(d,0,20)!=15) { return false; }
    d->ready=true; char name[]="virtio0"; name[6]=(char)('0'+index);
    irq_state f=arch_irq_save(); d->block=block_register(name,d->sector,d->blocks,read_blocks,d); if (d->block && !(d->features&(1u<<5))) {
        bool flush=(d->features&(1u<<9))!=0;(void)block_set_writable(d->block,write_blocks,flush?flush_blocks:0);
        (void)block_set_durability(d->block,BLOCK_DRIVER_VIRTIO,flush?BLOCK_DURABILITY_FLUSH:BLOCK_DURABILITY_UNKNOWN,flush?BLOCK_OP_VIRTIO_FLUSH:BLOCK_OP_NONE); } arch_irq_restore(f);
    return d->block!=0;
}
static bool discover(struct pci_device pci,uint32_t class_code,void *context)
{
    (void)class_code; (void)context;
    if (pci.vendor_id!=0x1af4 || pci.device_id!=0x1042 || (pci.header_type&127)!=0) { return true; }
    for (unsigned int i=0;i<DEVICES;++i) {
        struct vblk *d=&devices[i]; if (d->present) { continue; }
        d->present=true; d->pci=pci;
        if (!setup(d,i)) { fail(d,BLOCK_IO); cleanup(d); log_text("VirtIO Block initialization rejected.\n"); }
        else { log_text(pci_interrupt_mode(d->irq)==PCI_IRQ_MSIX ? "VirtIO IRQ: MSI-X\n" : pci_interrupt_mode(d->irq)==PCI_IRQ_MSI ? "VirtIO IRQ: MSI\n" : "VirtIO IRQ: INTx\n"); log_text("VirtIO Block ready: "); log_text(d->block->name); log_text("\n"); }
        break;
    } return true;
}
void virtio_block_init(void)
{
    if (initialized) { return; } initialized=true;
    pci_enumerate(discover,0);
#ifndef SEYRIX_PHYSICAL_WRITE
    static struct gpt_table table;
    for (unsigned int i=0;i<DEVICES;++i) {
        struct vblk *d=&devices[i]; if (!d->block) { continue; }
        enum gpt_result r=gpt_scan(d->block,&table); if (r==GPT_OK) { r=gpt_publish(d->block,&table); }
        log_text("VirtIO GPT "); log_text(d->block->name); log_text(r==GPT_OK ? ": OK\n" : ": absent or rejected\n");
    }
#endif
}
struct shutdown_result virtio_block_shutdown(void)
{
    struct shutdown_result result={"VirtIO Block",0,"none",SHUTDOWN_SUCCESS,0,false};
    for (unsigned int i=0;i<DEVICES;++i) {
        struct vblk *d=&devices[i]; if (!d->present || d->cleaned) { continue; }
        irq_state f=arch_irq_save(); bool busy=d->busy || d->waiter,referenced=false;
        for (unsigned int j=0;j<BLOCK_LIMIT;++j) { struct block_device *b=block_at(j); if (b && d->block && (b==d->block || b->parent==d->block) && b->references) { referenced=true; } }
        if (!busy&&!referenced) { d->stopping=true; } arch_irq_restore(f);
        if(referenced){result.identity=i;result.stage="mounted reference";result.state=SHUTDOWN_DEFERRED;return result;}
        if (busy) {
            d->stopping=true;if(d->irq)(void)pci_interrupt_disable(d->irq);pci_command(d->pci,(uint16_t)((pci_read(d->pci,4)|0x400u)&~4u));
            struct dma_region*r[]={&d->ring,&d->request,&d->bounce};for(unsigned int k=0;k<3;++k)if(r[k]->physical)dma_quarantine(r[k]);
            result.identity=i;result.stage="outstanding I/O";result.state=SHUTDOWN_DEFERRED;result.dma_quarantined=true;return result;
        }
        cleanup(d);
        if (!d->cleaned||!d->quiesced) { result.identity=i;result.stage="device reset";result.state=SHUTDOWN_TIMEOUT;result.native_error=d->map[0].active?R8(d,0,20):0;result.dma_quarantined=true;return result; }
    }
    return result;
}
static void number(uint64_t n) { char d[20]; unsigned int k=0; do { d[k++]=(char)('0'+n%10); n/=10; } while (n); while (k) { tty_write(&d[--k],1); } }
static void text(const char *s) { size_t n=0; while (s[n]) { ++n; } tty_write(s,n); }
void virtio_block_report(void)
{
    irq_state f=arch_irq_save();
    text("VirtIO Block:\n");
    for (unsigned int i=0;i<DEVICES;++i) {
        struct vblk *d=&devices[i]; if (!d->block) { continue; }
        text("  "); text(d->block->name); text(" logical block bytes: "); number(d->sector); text(" blocks: "); number(d->blocks); text(d->failed ? " OFFLINE\n" : " online\n");
        for (unsigned int j=0;j<BLOCK_LIMIT;++j) { struct block_device *b=block_at(j); if (b && b->parent==d->block) { text("    "); text(b->name); text("\n"); } }
    }
    arch_irq_restore(f);
}

