/* Exercises the real 4KiB engine -> block -> AHCI -> IRQ completion chain.
 * All registers, interrupts, DMA and media are a host model, never hardware.
 * SEYRIX_4K_HOST_TEST authorizes only this separately compiled test library. */
#define SEYRIX_ACCEPTANCE_HOST_TEST 1
#define SEYRIX_4K_ENGINE_HOST_TEST 1
#define SEYRIX_PHYSICAL_SERIAL "7FEF070A0C0800285881"
#define SEYRIX_PHYSICAL_PINNED 1
#define SEYRIX_PHYSICAL_WWN_PRESENT 0
#define SEYRIX_PHYSICAL_WWN 0
#define SEYRIX_PHYSICAL_PORT_STABLE 1
#define SEYRIX_PHYSICAL_SEGMENT 0
#define SEYRIX_PHYSICAL_BUS 2
#define SEYRIX_PHYSICAL_DEVICE 0
#define SEYRIX_PHYSICAL_FUNCTION 1
#define SEYRIX_PHYSICAL_PORT 4
#include "ahci_host.c"
uint64_t timer_period_ns(void) { return 1000000; }
bool tty_runbound_line(char *p,size_t z) { (void)p;(void)z;return false; }

static uint8_t media[4096],expected_media[4096];
static unsigned int scenario,media_writes,media_flushes,media_readbacks,rechecks,protected_io;
enum gpt_result gpt_scratch_fingerprint(struct block_device *d,uint64_t l,uint32_t n,uint8_t out[32])
{ (void)d;(void)l;(void)n;memset(out,0x11,32);if (scenario==14 && rechecks>=2) { out[0]^=1; }return GPT_OK; }
static bool invalid_io,write_status_seen,flush_status_seen,readback_status_seen;
static uint64_t observed_write_status,observed_flush_status,observed_readback_status;
static uint8_t command_trace[128]; static unsigned int trace_count;
static void ata_string(uint8_t *id,unsigned int word,const char *s,unsigned int length)
{
    unsigned int n=0; while (s[n]) { ++n; }
    for (unsigned int i=0;i<length;i+=2) {
        uint8_t a=i<n ? (uint8_t)s[i] : ' ',b=i+1<n ? (uint8_t)s[i+1] : ' ';
        putword(id,word+i/2,((uint16_t)a<<8)|b);
    }
}
static void patriot_4k_model_identity(struct sata_port *p,uint8_t *id)
{
    if (p->number!=0) { return; }
    uint64_t blocks=UINT64_C(3907029168);
    for (unsigned int i=0;i<4;++i) { putword(id,100+i,(uint16_t)(blocks>>(16*i))); }
    ata_string(id,27,"TOSHIBA HDWD120",40); ata_string(id,10,"TOSHIBA-PROTECTED",20);
}
static void patriot_4k_model_command(struct sata_port *p,uint8_t opcode)
{
    if (opcode==0xec) { return; } /* IDENTIFY is permitted on connected Toshiba. */
    struct ahci_table *t=p->table.address;
    uint64_t lba=t->fis[4]|((uint64_t)t->fis[5]<<8)|((uint64_t)t->fis[6]<<16)|
        ((uint64_t)t->fis[8]<<24)|((uint64_t)t->fis[9]<<32)|((uint64_t)t->fis[10]<<40);
    uint32_t count=t->fis[12]|((uint32_t)t->fis[13]<<8);
    fault=GOOD;
    if (p->number!=4) { ++protected_io; invalid_io=true; return; }
    if (trace_count<sizeof(command_trace)) { command_trace[trace_count++]=opcode; }
    else { invalid_io=true; }
    if (opcode==0xea) {
        ++media_flushes;
        if (p->expected || lba || count) { invalid_io=true; }
        if (scenario==2) { fault=TIMEOUT; }
        if (scenario==4) { fault=ERROR_FIS; }
    } else {
        if (lba!=ACCEPTANCE_FIRST || count!=8 || p->expected!=4096) { invalid_io=true; return; }
        if (opcode==0x35) {
            ++media_writes; memcpy(media,p->bounce.address,4096);
            if (scenario==1) { fault=TIMEOUT; }
            if (scenario==3) { fault=ERROR_FIS; }
            if (scenario==5) { fault=SHORT_DMA; }
        } else if (opcode==0x25) {
            memcpy(p->bounce.address,media,4096);
            if (media_writes && media_flushes) {
                ++media_readbacks;
                if (scenario==6) { fault=ERROR_FIS; }
                if (scenario==7) { ((uint8_t *)p->bounce.address)[4095]^=1; }
            }
        } else { invalid_io=true; }
    }
}
/* Layout is an explicit stub here. Actual GPT parsing/exclusion is separately
 * exercised by StorageHost and the immutable packaged QEMU overlap cases. */
enum gpt_result gpt_scratch_inspect(struct block_device *d,uint64_t l,uint32_t n,struct gpt_table *t,struct gpt_scratch_evidence *e)
{
    if (!d || d->parent || d->blocks!=ACCEPTANCE_BLOCKS || l!=ACCEPTANCE_FIRST || n!=8) { invalid_io=true; return GPT_INVALID; }
    *t=(struct gpt_table){0}; *e=(struct gpt_scratch_evidence){0}; return scenario==11 && rechecks>=2 ? GPT_INVALID : GPT_OK;
}
uint32_t gpt_storage_signatures(const uint8_t *b,size_t n) { (void)b; (void)n; return 0; }
uint32_t gpt_crc32(const void *data,size_t bytes)
{
    const uint8_t *p=data; uint32_t crc=UINT32_MAX;
    for (size_t i=0;i<bytes;++i) { crc^=p[i]; for (unsigned int j=0;j<8;++j) { crc=(crc>>1)^(0xedb88320u & (0u-(crc&1))); } }
    return ~crc;
}
void framebuffer_boot_trace(unsigned int stage) { (void)stage; }
void tty_clear(void) { }
static bool fresh_recheck(struct block_device *d)
{
    ++rechecks;
    if (rechecks==2) {
        if (scenario==8) { hbas[0].port[4].identity.serial[0]^=1; }
        if (scenario==9) { hbas[0].pci.bus=1; }
        if (scenario==10) { hbas[0].port[4].block->id++; }
        if (scenario==12) { hbas[0].port[0].identity=hbas[0].port[4].identity; }
        if (scenario==13) { media[0]^=1; }
        if (scenario==15) { ticks+=100000; }
    }
    return acceptance_recheck(d);
}
static bool stage_equal(const char *a,const char *b)
{ while (*a && *a==*b) { ++a;++b; } return *a==*b; }
static void report(const char *stage,uint64_t value)
{
    if (stage_equal(stage,"write status")) { write_status_seen=true;observed_write_status=value; }
    if (stage_equal(stage,"FLUSH CACHE EXT status")) { flush_status_seen=true;observed_flush_status=value; }
    if (stage_equal(stage,"readback status")) { readback_status_seen=true;observed_readback_status=value; }
}
__declspec(dllexport) int patriot_4k_success_contract(unsigned int injected,unsigned int irq_mode)
{
    CHECK(injected<=15 && (irq_mode==1 || irq_mode==2 || irq_mode==4));
    scenario=injected; mode=irq_mode; sector=512; writable_test=true; fault=GOOD;
    memset(registers,0,sizeof(registers));memset(hbas,0,sizeof(hbas));
    memset(media,0,sizeof(media));acceptance_pattern(expected_media,sizeof(expected_media));
    uint8_t *id=acceptance_identify_response;
    putword(id,0,0x40);putword(id,49,0x300);putword(id,83,0x6400);putword(id,86,0x400);
    for (unsigned int i=0;i<4;++i) { putword(id,100+i,(uint16_t)(ACCEPTANCE_BLOCKS>>(16*i))); }
    ata_string(id,27,ACCEPTANCE_MODEL,40);ata_string(id,10,ACCEPTANCE_SERIAL,20);
    *reg(0)=(1u<<31)|0x300004;*reg(0x10)=0x10301;*reg(12)=(1u<<4)|1;*reg(0x24)=1;
    *reg(0x128)=0x103;*reg(0x124)=0x101;*reg(0x328)=0x103;*reg(0x324)=0x101;
    struct hba *h=&hbas[0];h->used=true;h->pci=(struct pci_device){.bus=2,.function=1};
    CHECK(initialize(h));
    struct sata_port *p=&h->port[4],*toshiba=&h->port[0];
    CHECK(p->block && toshiba->block && physical_matches(p) && !physical_matches(toshiba));
    CHECK(!memcmp(toshiba->identity.model,"TOSHIBA HDWD120",15));
    struct sata_port *selected=0;CHECK(physical_match_count(&selected)==1 && selected==p);
    CHECK(block_retain(p->block));acceptance_target=p->block;acceptance_target_id=p->block->id;
    unsigned int before=issues;
    CHECK(block_write(p->block,ACCEPTANCE_FIRST,8,media,4096)==BLOCK_UNSUPPORTED);
    CHECK(block_flush(p->block)==BLOCK_UNSUPPORTED && issues==before);
    struct run_record record={0};uint8_t token[32];memset(record.nonce,1,16);memset(record.image,2,32);memset(record.layout,0x11,32);
    run_identity_hash(h->pci.vendor_id,h->pci.device_id,h->caps.ports,record.identity);run_hash(media,4096,record.baseline);
    CHECK(run_begin(p->block,&record,ticks,100000));run_token(token);CHECK(run_reserve(token,ticks) && run_approve(token,ticks));run_checked=true;
    CHECK(run_active_pattern(expected_media));
    CHECK(block_physical_authorize(p->block)); /* Host model only; physical SSD never accessed. */
    CHECK(block_write(toshiba->block,ACCEPTANCE_FIRST,8,media,4096)==BLOCK_UNSUPPORTED);
    CHECK(block_flush(toshiba->block)==BLOCK_UNSUPPORTED && issues==before);
    bool success=acceptance_execute(p->block,fresh_recheck,report);
    CHECK(success==(scenario==0) && !invalid_io && !protected_io);
    if (scenario==0) {
        CHECK(media_writes==1 && media_flushes==1 && media_readbacks==1);
        CHECK(write_status_seen && flush_status_seen && readback_status_seen && observed_write_status==BLOCK_OK && observed_flush_status==BLOCK_OK && observed_readback_status==BLOCK_OK);
        CHECK(toshiba->commands>=3); /* Initial and repeated fresh IDENTIFY. */
        CHECK(!memcmp(media,expected_media,4096));
        CHECK(trace_count>=3 && command_trace[trace_count-3]==0x35 && command_trace[trace_count-2]==0xea && command_trace[trace_count-1]==0x25);
    } else if (scenario>=8) { CHECK(!media_writes && !media_flushes && !media_readbacks); }
    else if (scenario==1 || scenario==3 || scenario==5) { CHECK(media_writes==1 && !media_flushes && !media_readbacks && p->block->uncertain_write); }
    else if (scenario==2 || scenario==4) { CHECK(media_writes==1 && media_flushes==1 && !media_readbacks); }
    else { CHECK(media_writes==1 && media_flushes==1 && media_readbacks==1); }
    if (scenario==1 || scenario==3 || scenario==5) { CHECK(write_status_seen && observed_write_status==BLOCK_WRITE_UNKNOWN && !flush_status_seen && !readback_status_seen); }
    if (scenario==2 || scenario==4) { CHECK(flush_status_seen && observed_flush_status==BLOCK_WRITE_UNKNOWN && !readback_status_seen); }
    if (scenario==1 || scenario==2 || scenario==3 || scenario==4 || scenario==5 || scenario==6) {
        before=issues;
        CHECK(!acceptance_execute(p->block,fresh_recheck,report) && issues==before); /* Failed port refuses even a manually repeated invocation. */
    }
    if (scenario==0) { struct run_record commitment;uint8_t boot[16];memset(boot,3,16);CHECK(run_commit(&commitment) && run_record_verify(&commitment,boot,record.identity,record.layout,media)); }
    else { struct run_record commitment;CHECK(!run_commit(&commitment)); }
    block_physical_disarm();before=issues;
    CHECK(block_write(p->block,ACCEPTANCE_FIRST,8,media,4096)==BLOCK_UNSUPPORTED);
    CHECK(block_flush(p->block)==BLOCK_UNSUPPORTED && issues==before && !unsafe_release);
    return 0;
}
