#define SEYRIX_PATRIOT_4K 1
#define SEYRIX_ACCEPTANCE_HOST_TEST 1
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
/* Audit parsing and engine bytes have independent real-code suites. These
 * stubs isolate the production fresh-inventory/IDENTIFY and submission gates. */
static enum gpt_result audit_result;
static uint32_t signatures;
enum gpt_result gpt_scratch_inspect(struct block_device *d,uint64_t l,uint32_t n,struct gpt_table *t,struct gpt_scratch_evidence *e)
{ (void)d; (void)l; (void)n; *t=(struct gpt_table){0}; *e=(struct gpt_scratch_evidence){.signatures=signatures}; return audit_result; }
uint32_t gpt_storage_signatures(const uint8_t *b,size_t n) { (void)b; (void)n; return signatures; }
void framebuffer_boot_trace(unsigned int stage) { (void)stage; }
void tty_clear(void) { }
bool tty_acceptance_confirmation(const char *phrase) { (void)phrase; return false; }
__declspec(dllexport) int ahci_acceptance_contract(void)
{
    struct ahci_header command; struct ahci_table table;
    CHECK(ahci_build(&command,&table,0x100000,0x200000,4096,true,0x35,ACCEPTANCE_FIRST,8));
    CHECK(!ahci_build(&command,&table,0x100000,0x200000,512,true,0x35,ACCEPTANCE_FIRST,1));
    CHECK(!ahci_build(&command,&table,0x100000,0x200000,4096,true,0x35,ACCEPTANCE_FIRST+1,8));
    CHECK(!ahci_build(&command,&table,0x100000,0x200000,3584,true,0x35,ACCEPTANCE_FIRST,8));
    CHECK(!ahci_build(&command,&table,0x100000,0x200000,4608,true,0x35,ACCEPTANCE_FIRST,9));
    memset(hbas,0,sizeof(hbas)); memset(registers,0,sizeof(registers));
    allocated=released=quarantined=0; ticks=0; interrupts_enabled=true;
    fault=GOOD; sector=512; mode=PCI_IRQ_MSI; writable_test=true; quiet=false;
    uint8_t *id=acceptance_identify_response;
    putword(id,0,0x40); putword(id,49,0x300); putword(id,83,0x6400); putword(id,86,0x400);
    for (unsigned int i=0;i<4;++i) { putword(id,100+i,(uint16_t)(ACCEPTANCE_BLOCKS>>(16*i))); }
    const char serial[]=ACCEPTANCE_SERIAL;
    for (unsigned int i=0;i<20;i+=2) { putword(id,10+i/2,((uint16_t)serial[i]<<8)|(uint8_t)serial[i+1]); }
    char model[40]; memset(model,' ',sizeof(model)); memcpy(model,ACCEPTANCE_MODEL,13);
    for (unsigned int i=0;i<40;i+=2) { putword(id,27+i/2,((uint16_t)model[i]<<8)|(uint8_t)model[i+1]); }
    *reg(0)=(1u<<31)|0x300004; *reg(0x10)=0x10301; *reg(12)=1u<<4; *reg(0x24)=1;
    *reg(0x328)=0x103; *reg(0x324)=0x101;
    struct hba *h=&hbas[0]; h->used=true; h->pci=(struct pci_device){.bus=2,.function=1};
    CHECK(initialize(h));
    struct sata_port *p=&h->port[4]; CHECK(p->block && physical_matches(p));
    CHECK(block_retain(p->block)); acceptance_target=p->block; acceptance_target_id=p->block->id;
    CHECK(acceptance_recheck(p->block));
    unsigned int before=issues;
    CHECK(submit(p,0x35,ACCEPTANCE_FIRST,1,512)==BLOCK_UNSUPPORTED && issues==before);
    CHECK(!block_physical_authorize(p->block));
    CHECK(submit(p,0x35,ACCEPTANCE_FIRST,8,4096)==BLOCK_UNSUPPORTED && issues==before);
    CHECK(submit(p,0xea,0,0,0)==BLOCK_UNSUPPORTED && issues==before);
    block_physical_disarm();
    id[20]^=1; CHECK(!acceptance_rediscover()); id[20]^=1;
    CHECK(acceptance_recheck(p->block));
    p->identity.serial[0]^=1; CHECK(!physical_matches(p)); p->identity.serial[0]^=1;
    h->pci.bus=1; CHECK(!physical_matches(p)); h->pci.bus=2;
    p->number=3; CHECK(!physical_matches(p)); p->number=4;
    p->identity.wwn_present=true; CHECK(!physical_matches(p)); p->identity.wwn_present=false;
    p->identity.blocks++; CHECK(!physical_matches(p)); p->identity.blocks--;
    p->identity.sector_size=4096; CHECK(!physical_matches(p)); p->identity.sector_size=512;
    p->block->offline=true; CHECK(!acceptance_recheck(p->block)); p->block->offline=false;
    acceptance_target_id++; CHECK(!acceptance_recheck(p->block)); acceptance_target_id--;
    audit_result=GPT_INVALID; CHECK(!acceptance_recheck(p->block)); audit_result=GPT_OK;
    signatures=GPT_SIGNATURE_RAID; CHECK(!acceptance_recheck(p->block)); signatures=0;
    *reg(0x328)=0; CHECK(!acceptance_rediscover()); *reg(0x328)=0x103;
    struct sata_port *duplicate=&h->port[1]; duplicate->hba=h; duplicate->identity=p->identity; duplicate->block=p->block;
    struct sata_port *selected=0; CHECK(physical_match_count(&selected)==2 && !acceptance_recheck(p->block));
    memset(duplicate,0,sizeof(*duplicate));
    CHECK(acceptance_recheck(p->block));
    CHECK(!block_physical_authorize(p->block));
    before=issues;
    CHECK(write_blocks(p,ACCEPTANCE_FIRST,8,acceptance_audit_bytes,4096)==BLOCK_UNSUPPORTED && issues==before);
    block_physical_disarm();
    CHECK(!unsafe_release);
    return 0;
}
