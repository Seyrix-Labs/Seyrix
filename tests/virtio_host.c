#include <stdint.h>
#include <stdbool.h>
static volatile void *access_reg(void *,unsigned int,unsigned int,unsigned int);
#define R8(d,i,o) (*(volatile uint8_t *)access_reg(d,i,o,1))
#define R16(d,i,o) (*(volatile uint16_t *)access_reg(d,i,o,2))
#define R32(d,i,o) (*(volatile uint32_t *)access_reg(d,i,o,4))
#include "../kernel/drivers/virtio_block.c"
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
static uint8_t regs[4][256],config[256],arena[64*4096] __attribute__((aligned(4096)));
static unsigned int fault,allocated,released,quarantined,sleeps,wakes,mode,sector,commands,irq_live,mapping_live;
static bool enabled=true,unsafe,owned;
static uint64_t ticks;
static unsigned int last_i,last_o,last_width; static uint32_t last_value; static bool last;
struct pci_irq { unsigned int mode; }; static struct pci_irq handle;
static uint32_t value(unsigned int i,unsigned int o,unsigned int w)
{ uint32_t n=0; for (unsigned int k=0;k<w;++k) { n|=(uint32_t)regs[i][o+k]<<(8*k); } return n; }
static void put(unsigned int i,unsigned int o,uint32_t v,unsigned int w)
{ for (unsigned int k=0;k<w;++k) { regs[i][o+k]=(uint8_t)(v>>(8*k)); } }
static void sync_registers(void)
{
    if (!last) { return; }
    uint32_t v=value(last_i,last_o,last_width);
    if (last_i==0 && last_o==0) { put(0,4,v ? (fault==29 ? 0 : 1) : (fault==41 ? 0 : (1u<<5))|(1u<<6)|(1u<<28)|(1u<<29)|(1u<<9)|(1u<<12),4); }
    if (last_i==0 && last_o==20 && v!=last_value) {
        if ((v==15 && fault==38) || (v==11 && fault==1)) { put(0,20,3,1); }
        if (v==0) { if (fault==2 && owned) { put(0,20,128,1); } else { owned=false; put(0,28,0,2); } }
    }
    if (last_i==0 && last_o==28 && v==1) { owned=true; }
    if (last_i==2 && last_o==0) { put(2,0,0,1); }
    last=false;
}
static volatile void *access_reg(void *d,unsigned int i,unsigned int o,unsigned int w)
{
    (void)d; sync_registers(); if (i==0 && o==21 && fault==39) { ++regs[0][21]; } last=true; last_i=i; last_o=o; last_width=w; last_value=value(i,o,w); return regs[i]+o;
}
irq_state arch_irq_save(void) { irq_state f=enabled ? 0x200 : 0; enabled=false; return f; }
void arch_irq_restore(irq_state f) { enabled=(f&0x200)!=0; }
bool arch_irq_enabled(void) { return enabled; }
bool irq_in_dispatch(void) { return false; }
uint64_t kernel_ticks(void) { return ticks; }
uint64_t thread_current_id(void) { return 1; }
bool thread_wake(uint64_t id) { (void)id; ++wakes; return true; }
void thread_yield(void) { sync_registers(); ++ticks; }
void log_text(const char *s) { (void)s; }
void tty_write(const char *s,size_t n) { (void)s; (void)n; }
void thread_block_locked(void)
{
    sync_registers(); ++sleeps; ++ticks; struct vblk *d=&devices[0]; ++commands;
    if (fault==3) { ticks=d->deadline; virtio_block_tick(); return; }
    struct vblk_desc *desc=d->ring.address;
    uint32_t type=*(uint32_t *)d->request.address;
    if (desc[0].flags!=1 || desc[1].flags!=(type==1 ? 1 : 3) || desc[2].flags!=2 || desc[0].next!=(type==4 ? 2 : 1) || desc[1].next!=2 || desc[0].length!=16 ||
        desc[2].length!=1 || (type!=0 && type!=1 && type!=4) || !owned || !d->outstanding) { unsafe=true; }
    uint64_t lba=((uint64_t *)d->request.address)[1]/(sector/512);
    for (unsigned int i=0;i<d->expected;++i) { ((uint8_t *)d->bounce.address)[i]=(uint8_t)((lba+i/sector)*17+i%sector); }
    uint32_t *entry=(uint32_t *)((uint8_t *)d->ring.address+2052+(d->used%QUEUE)*8);
    entry[0]=fault==4 ? 1 : 0; entry[1]=fault==5 ? d->expected : d->expected+1;
    *((uint8_t *)d->request.address+16)=fault==6 ? 0xff : fault==7 ? 1 : fault==8 ? 2 : 0;
    *(uint16_t *)((uint8_t *)d->ring.address+2050)=(uint16_t)(d->used+(fault==9 ? 2 : 1));
    put(2,0,fault==10 ? 2 : 1,1); interrupt(d);
}
bool dma_alloc_pages(struct dma_region *r,unsigned int n)
{
    if ((fault>=11 && fault<=13 && allocated>=fault-11) || allocated+n>64) { return false; }
    uint64_t physical=0x1000000+allocated*4096;
    *r=(struct dma_region){.physical=physical,.device_address=physical,.address=arena+allocated*4096,.pages=n,.ownership=DMA_OWNERSHIP_CPU};
    allocated+=n; memset(r->address,0,n*4096); return true;
}
bool dma_device_publish(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_CPU) { return false; } r->ownership=DMA_OWNERSHIP_DEVICE; return true; }
bool dma_device_complete(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_DEVICE) { return false; } r->ownership=DMA_OWNERSHIP_CPU; return true; }
bool dma_device_quiesced(struct dma_region *r) { if (r->ownership!=DMA_OWNERSHIP_CPU && r->ownership!=DMA_OWNERSHIP_DEVICE) { return false; } r->ownership=DMA_OWNERSHIP_CPU; return true; }
bool dma_release(struct dma_region *r) { if (owned || r->ownership!=DMA_OWNERSHIP_CPU || r->quarantined) { unsafe=true; return false; } released+=r->pages; *r=(struct dma_region){0}; return true; }
void dma_quarantine(struct dma_region *r) { if (r->physical && !r->quarantined) { quarantined+=r->pages; } r->ownership=DMA_OWNERSHIP_QUARANTINED; r->quarantined=true; }
bool pci_interrupt_quiesce(struct pci_device d) { (void)d; return true; }
uint32_t pci_read(struct pci_device d,uint8_t at) { (void)d; (void)at; return 0; }
void pci_command(struct pci_device d,uint16_t v) { (void)d; (void)v; }
bool pci_probe_bar_size(struct pci_device d,unsigned int i,struct pci_bar *b)
{ (void)d; if (i>5) { return false; } *b=(struct pci_bar){.base=0xf0000000,.size=65536,.assigned=true,.size_known=true}; return true; }
bool pci_config_read8(struct pci_device d,unsigned int at,uint8_t *v) { (void)d; if (at>255) { return false; } *v=config[at]; return true; }
bool pci_config_read16(struct pci_device d,unsigned int at,uint16_t *v) { (void)d; if (at>254) { return false; } *v=config[at]|(uint16_t)config[at+1]<<8; return true; }
bool pci_config_read32(struct pci_device d,unsigned int at,uint32_t *v) { (void)d; if (at>252) { return false; } *v=0; for (unsigned int i=0;i<4;++i) { *v|=(uint32_t)config[at+i]<<(i*8); } return true; }
bool pci_map_bar(struct pci_device d,unsigned int bar,const struct pci_bar *resource,uint64_t off,uint64_t len,uint64_t va,struct pci_mapping *m)
{ (void)d; (void)va; if (bar>5 || !resource->size_known) { return false; } unsigned int i=(unsigned int)(off/4096); if (i>3 || fault==14 || (fault>=42 && fault<=44 && i==fault-41)) { return false; } ++mapping_live; *m=(struct pci_mapping){.pointer=regs[i],.active=true,.length=len}; return true; }
bool pci_unmap_bar(struct pci_mapping *m) { if (owned) { unsafe=true; } --mapping_live; m->active=false; return true; }
bool pci_request_interrupt_ex(struct pci_device d,irq_handler h,void *c,unsigned int allowed,const struct pci_mmio_range *r,unsigned int n,struct pci_irq **out)
{ (void)d; (void)h; (void)c; (void)allowed; (void)r; (void)n; if (fault==15) { return false; } handle.mode=mode; ++irq_live; *out=&handle; return true; }
bool pci_interrupt_enable(struct pci_irq *h) { (void)h; return fault!=16; }
bool pci_interrupt_disable(struct pci_irq *h) { (void)h; return fault!=17; }
bool pci_release_interrupt(struct pci_irq *h) { (void)h; if (fault==18) { return false; } --irq_live; return true; }
enum pci_irq_mode pci_interrupt_mode(const struct pci_irq *h) { return (enum pci_irq_mode)h->mode; }
void pci_enumerate(pci_visit fn,void *c) { (void)fn; (void)c; }
enum gpt_result gpt_scan(struct block_device *d,struct gpt_table *t) { (void)d; (void)t; return GPT_NONE; }
enum gpt_result gpt_publish(struct block_device *d,const struct gpt_table *t) { (void)d; (void)t; return GPT_NONE; }
static void prepare(void)
{
    memset(devices,0,sizeof(devices)); memset(regs,0,sizeof(regs)); memset(config,0,sizeof(config));
    last=false; owned=false; unsafe=false; ticks=0; irq_live=mapping_live=0; allocated=released=quarantined=sleeps=wakes=commands=0; enabled=true;
    config[8]=1; config[6]=16; config[0x34]=0x40;
    for (unsigned int i=0;i<4;++i) {
        unsigned int at=0x40+i*24; config[at]=9; config[at+1]=i==3 ? 0 : (uint8_t)(at+24); config[at+2]=20; config[at+3]=(uint8_t)(i+1);
        config[at+9]=(uint8_t)(i*16); config[at+12]=i==0 ? 56 : i==1 ? 8 : i==2 ? 1 : 24;
    }
    put(0,18,1,2); put(0,24,fault==19 ? 2 : 128,2); put(3,0,8192,4); put(3,20,sector,4);
    if (fault==20) { config[0x34]=0; }
    if (fault==21) { config[0x41]=0x40; }
    if (fault==22) { config[0x42]=15; }
    if (fault==23) { config[0x44]=6; }
    if (fault==24) { config[0x43]=2; }
    if (fault==25) { config[0x4b]=1; }
    if (fault==26) { put(0,30,65535,2); config[0x68]=0xff; config[0x69]=0xff; config[0x6a]=0xff; config[0x6b]=0xff; }
    if (fault==27) { put(3,0,0,4); }
    if (fault==28) { config[8]=0; }
    if (fault==30) { put(0,24,9,2); }
    if (fault==31) { put(0,24,65535,2); }
    if (fault==32) { config[0x4c]=55; }
    if (fault==33) { config[0x5a]=16; }
    if (fault==34) { config[0x48]=1; }
    if (fault==35) { config[0x48]=config[0x49]=config[0x4a]=config[0x4b]=255; }
    if (fault==36) { put(0,30,1,2); config[0x68]=3; }
    if (fault==37) { put(3,20,1024,4); }
    if (fault==40) { config[0x8b]=5; }
    devices[0].present=true;
}
__declspec(dllexport) unsigned int virtio_host_fault(void) { return fault; }
__declspec(dllexport) int virtio_host_validate(void)
{
    uint64_t n; struct vblk_desc desc[3]; struct pci_bar bar={.base=0xf0000000,.size=4096,.assigned=true,.size_known=true}; struct vblk_cap cap={.length=56};
    CHECK(vblk_cap_valid(&bar,&cap,1)); cap.offset=4090; CHECK(!vblk_cap_valid(&bar,&cap,1));
    bar.io=true; cap.offset=0; CHECK(!vblk_cap_valid(&bar,&cap,1)); bar.io=false;
    bar.base=UINT64_MAX-4095; CHECK(!vblk_cap_valid(&bar,&cap,1)); bar.base=0xf0000000;
    cap.bar=6; CHECK(!vblk_cap_valid(&bar,&cap,1)); cap.bar=0;
    cap.length=55; CHECK(!vblk_cap_valid(&bar,&cap,1)); cap.length=65537; CHECK(!vblk_cap_valid(&bar,&cap,1));
    CHECK(!vblk_cap_valid(&bar,&cap,0));
    CHECK(!vblk_build(desc,17,4096,512)); CHECK(!vblk_build(desc,16,4097,512)); CHECK(!vblk_build(desc,16,4096,VBLK_TRANSFER+1));
    CHECK(vblk_geometry(8192,4096,&n) && n==1024); CHECK(!vblk_geometry(8193,4096,&n)); CHECK(!vblk_geometry(UINT64_MAX,512,&n));
    CHECK(!vblk_geometry(0,512,&n)); CHECK(!vblk_geometry(8,1024,&n)); CHECK(vblk_geometry(1,512,&n) && n==1);
    CHECK(!vblk_notify_offset(65535,UINT32_MAX,65536,&n)); CHECK(!vblk_notify_offset(1,3,8,&n)); CHECK(vblk_notify_offset(65535,0,2,&n) && !n);
    CHECK(!vblk_build(desc,16,4096,0)); CHECK(!vblk_build(desc,UINT64_MAX-15,4096,512)); CHECK(!vblk_build(desc,16,UINT64_MAX-4095,8192));
    CHECK(vblk_build(desc,16,4096,4096) && desc[1].flags==3 && desc[2].address==32);
    static uint8_t buffer[VBLK_TRANSFER+4097];
    for (sector=512;sector<=4096;sector*=8) { for (mode=1;mode<=4;mode*=2) { for (fault=0;fault<=44;++fault) {
        prepare(); struct vblk *d=&devices[0]; bool ok=setup(d,0); sync_registers();
        if (fault==1 || (fault>=11 && fault<=16) || (fault>=19 && fault!=41)) { CHECK(!ok); }
        else { CHECK(ok); CHECK(d->block->writable==(fault==41) && d->block->flushable==(fault==41) && d->block->readable); }
        if (ok) {
            CHECK(d->features==((UINT64_C(1)<<32)|(fault==41 ? 0 : (1u<<5))|(1u<<6)|(1u<<9)));
            CHECK(read_blocks(d,d->blocks,1,buffer,sector)==BLOCK_RANGE);
            CHECK(read_blocks(d,0,0,buffer,0)==BLOCK_INVALID);
            d->available=d->used=65535; *(uint16_t *)((uint8_t *)d->ring.address+2050)=65535;
            enum block_result r=block_read(d->block,0,1,buffer+1,sector);
            if (fault==3) { CHECK(r==BLOCK_TIMEOUT && d->outstanding); unsigned int issued=commands; CHECK(block_read(d->block,0,1,buffer,sector)==BLOCK_OFFLINE && commands==issued); }
            else if (fault==8) { CHECK(r==BLOCK_UNSUPPORTED); }
            else if (fault>=4 && fault<=10) { CHECK(r==BLOCK_IO); }
            else {
                CHECK(r==BLOCK_OK && d->available==0 && d->used==0 && sleeps && wakes);
                CHECK(buffer[1]==0 && buffer[2]==1);
                CHECK(block_read(d->block,d->blocks-1,1,buffer+1,sector)==BLOCK_OK);
                CHECK(block_read(d->block,0,VBLK_TRANSFER/sector+1,buffer+1,VBLK_TRANSFER+sector)==BLOCK_OK);
                                CHECK(buffer[VBLK_TRANSFER+1]==(uint8_t)((VBLK_TRANSFER/sector)*17));
                struct block_device *child=block_partition(d->block,"virtio0p1",10,100);
                CHECK(child && block_read(child,0,1,buffer+1,sector)==BLOCK_OK && buffer[1]==170);
                CHECK(block_read(child,99,2,buffer,sector*2)==BLOCK_RANGE);
                CHECK(block_retain(child)); virtio_block_shutdown(); CHECK(!d->cleaned && d->ready);
                block_release(child);
            }
        }
        if (!ok) { fail(d,BLOCK_IO); }
        cleanup(d); sync_registers();
        CHECK(!unsafe && !d->block);
        if (fault==2 || fault==17 || fault==18) { CHECK(quarantined==allocated && !released && mapping_live==4 && irq_live==(fault==2 ? 0u : 1u)); }
        else { CHECK(released==allocated && !quarantined && !irq_live && !mapping_live); }
    } } }
    fault=0; sector=512; mode=4;
    for (unsigned int i=0;i<4;++i) {
        prepare(); config[0x43+i*24]=0;
        CHECK(!setup(&devices[0],0)); cleanup(&devices[0]);
        CHECK(!allocated && !mapping_live && !irq_live);
    }
    prepare(); config[0x42]=40; CHECK(!setup(&devices[0],0)); cleanup(&devices[0]); CHECK(!mapping_live && !irq_live);
    prepare(); config[0x61]=0; CHECK(!setup(&devices[0],0)); cleanup(&devices[0]); CHECK(!mapping_live && !irq_live);
    return 0;
}

__declspec(dllexport) int virtio_write_validate(void)
{
    static uint8_t buffer[512]; sector=512; mode=4;
    for (unsigned int flushing=0;flushing<2;++flushing) {
    for (unsigned int injection=0;injection<=10;++injection) {
        fault=41; prepare(); struct vblk *d=&devices[0]; CHECK(setup(d,0)); sync_registers();
        fault=injection==1 || injection==2 ? 0 : injection;
        unsigned int before=commands;
        d->busy=true; CHECK(block_write(d->block,0,1,buffer,512)==BLOCK_BUSY && commands==before); d->busy=false;
        enum block_result r=flushing ? block_flush(d->block) : block_write(d->block,64,1,buffer,512);
        CHECK(r==(fault ? BLOCK_WRITE_UNKNOWN : BLOCK_OK) && commands==before+1);
        if (!fault && !flushing) { CHECK(block_flush(d->block)==BLOCK_OK); }
        if (d->failed) { CHECK(block_write(d->block,64,1,buffer,512)==BLOCK_OFFLINE && commands==before+1); }
        fault=injection==2 ? 2 : injection==1 ? 18 : 0;
        cleanup(d); sync_registers(); CHECK(!unsafe && released+quarantined==allocated);
        if (fault) { CHECK(quarantined==allocated); }
    } }
    return 0;
}
