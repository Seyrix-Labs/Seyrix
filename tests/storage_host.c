#include <seyrix/block.h>
#include <seyrix/gpt.h>
#include <seyrix/nvme.h>
#include <seyrix/sync.h>
#include <seyrix/memory.h>
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
static const uint8_t *disk;
static size_t disk_length;
static uint32_t disk_sector;
static uint64_t observed;
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state state) { (void)state; }
void log_text(const char *text) { (void)text; }
void log_hex(const char *text,uint64_t n) { (void)text; (void)n; }
static enum block_result read_disk(void *context,uint64_t lba,uint32_t count,void *buffer,size_t length)
{
    (void)context; observed=lba;
    if (count>1) { return BLOCK_INVALID; } /* Prove GPT can use a constrained backend. */
    if (lba>disk_length/disk_sector || length>disk_length-lba*disk_sector) { return BLOCK_IO; }
    memcpy(buffer,disk+lba*disk_sector,length); return BLOCK_OK;
}
__declspec(dllexport) int storage_contract(void)
{
    static uint8_t data[4096]; disk=data; disk_length=sizeof(data); disk_sector=512;
    struct block_device *d=block_register("disk",512,8,read_disk,0);
    CHECK(d && d->bytes==4096 && d->id && block_get(d->id)==d);
    CHECK(!block_register("disk",512,8,read_disk,0));
    CHECK(!block_register("bad",512,UINT64_MAX,read_disk,0));
    CHECK(!block_register("bad",513,8,read_disk,0));
    CHECK(!block_register("bad",512,0,read_disk,0));
    CHECK(block_read(d,0,0,data,0)==BLOCK_INVALID);
    CHECK(block_read(d,0,1,data,511)==BLOCK_INVALID);
    CHECK(block_read(d,0,1,0,512)==BLOCK_INVALID);
    CHECK(block_read(d,UINT64_MAX,1,data,512)==BLOCK_RANGE);
    CHECK(block_read(d,7,2,data,1024)==BLOCK_RANGE);
    CHECK(block_read(d,7,1,data,512)==BLOCK_OK);
    CHECK(block_write(d,0,1,data,512)==BLOCK_UNSUPPORTED && block_flush(d)==BLOCK_UNSUPPORTED);
    struct block_device *p=block_partition(d,"diskp1",2,3);
    CHECK(p && p->sector_size==512 && !block_unregister(d));
    CHECK(block_read(p,2,1,data,512)==BLOCK_OK && observed==4);
    CHECK(block_read(p,2,2,data,1024)==BLOCK_RANGE);
    CHECK(!block_partition(d,"escape",7,2));
    CHECK(block_unregister(p));
    uint64_t old=d->id; CHECK(block_unregister(d) && !block_get(old) && !block_get(0));
    struct block_device *all[BLOCK_LIMIT];
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { char name[4]={'d',(char)('A'+i/26),(char)('A'+i%26),0}; all[i]=block_register(name,512,8,read_disk,0); CHECK(all[i] && all[i]->id>old); }
    CHECK(!block_register("full",512,8,read_disk,0));
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { CHECK(block_unregister(all[i])); }
    struct nvme_caps cap;
    uint64_t valid=31|(UINT64_C(1)<<24)|(UINT64_C(1)<<37);
    CHECK(nvme_validate_cap(valid,0x10400,&cap) && cap.depth==32 && cap.stride==4 && cap.timeout_ticks==100);
    CHECK(!nvme_validate_cap(UINT64_MAX,0x10400,&cap));
    CHECK(!nvme_validate_cap(valid|(UINT64_C(1)<<48),0x10400,&cap));
    CHECK(!nvme_validate_cap(valid&~(UINT64_C(1)<<37),0x10400,&cap));
    CHECK(nvme_validate_cap(valid&~(UINT64_C(255)<<24),0x10400,&cap) && cap.timeout_ticks==50);
    CHECK(!nvme_validate_cap(valid&~UINT64_C(65535),0x10400,&cap));
    uint64_t list[512],a,b;
    CHECK(nvme_prp(0x1000,4096,0,0,0,&a,&b) && a==0x1000 && !b);
    CHECK(nvme_prp(0x1000,8192,0,0,0,&a,&b) && b==0x2000);
    CHECK(nvme_prp(0x1000,NVME_TRANSFER,0x100000,list,512,&a,&b) && b==0x100000 && list[30]==0x20000);
    CHECK(!nvme_prp(0x1001,4096,0,0,0,&a,&b));
    CHECK(!nvme_prp(0x1000,12288,0x100000,list,1,&a,&b));
    CHECK(!nvme_prp(0x1000,NVME_TRANSFER+1,0x100000,list,512,&a,&b));
    CHECK(!nvme_prp(UINT64_MAX-4095,8192,0,0,0,&a,&b));
    uint8_t ns[4096]={0}; ns[0]=8; ns[8]=8; ns[130]=9;
    struct nvme_namespace_info info;
    CHECK(nvme_namespace_parse(ns,&info) && info.block_size==512);
    ns[130]=12; CHECK(nvme_namespace_parse(ns,&info) && info.block_size==4096);
    ns[128]=1; CHECK(!nvme_namespace_parse(ns,&info)); ns[128]=0;
    ns[26]=1; CHECK(!nvme_namespace_parse(ns,&info)); ns[26]=0;
    ns[29]=1; CHECK(!nvme_namespace_parse(ns,&info)); ns[29]=0;
    ns[8]=9; CHECK(!nvme_namespace_parse(ns,&info));
    CHECK(gpt_crc32("123456789",9)==0xcbf43926);
    return 0;
}
__declspec(dllexport) int storage_gpt(const uint8_t *data,size_t bytes,unsigned int sector,int expected)
{
    disk=data; disk_length=bytes; disk_sector=sector;
    struct block_device *d=block_register("fixture",sector,bytes/sector,read_disk,0); CHECK(d);
    static struct gpt_table table;
    enum gpt_result r=gpt_scan(d,&table);
    CHECK((int)r==expected);
    if (r==GPT_OK) {
        CHECK(table.count==2 && table.partitions[0].first==64 && table.partitions[1].index==2);
        if (sector==512) {
            CHECK(gpt_scratch_audit(d,1024,32,&table)==GPT_OK);
            struct gpt_scratch_evidence evidence;
            CHECK(gpt_scratch_inspect(d,1024,32,&table,&evidence)==GPT_OK);
            CHECK(evidence.scratch_nonzero); /* fixture pattern has unknown ownership */
            CHECK(gpt_scratch_inspect(d,1023,2,&table,&evidence)==GPT_INVALID);
            CHECK(gpt_scratch_inspect(d,UINT64_MAX,32,&table,&evidence)==GPT_INVALID);
            CHECK(gpt_scratch_inspect(d,1024,33,&table,&evidence)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,1023,2,&table)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,2047,2,&table)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,0,1,&table)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,d->blocks-33,32,&table)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,d->blocks-1,2,&table)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,UINT64_MAX,32,&table)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,1024,0,&table)==GPT_INVALID);
            CHECK(gpt_scratch_audit(d,1024,32,&table)==GPT_OK);
        } else { CHECK(gpt_scratch_audit(d,1024,32,&table)==GPT_INVALID); }
        struct block_device *collision=block_register("fixturep2",sector,8,read_disk,0); CHECK(collision);
        CHECK(gpt_publish(d,&table)==GPT_LIMIT);
        unsigned int registered=0;
        for (unsigned int i=0;i<BLOCK_LIMIT;++i) { if (block_at(i)) { ++registered; } }
        CHECK(registered==2 && block_unregister(collision));
        CHECK(gpt_publish(d,&table)==GPT_OK);
        unsigned int children=0;
        for (unsigned int i=0;i<BLOCK_LIMIT;++i) { struct block_device *p=block_at(i); if (p && p->parent==d) { uint8_t buffer[4096]; CHECK(block_read(p,p->blocks-1,1,buffer,sector)==BLOCK_OK && observed==p->first+p->blocks-1); CHECK(block_unregister(p)); ++children; } }
        CHECK(children==2);
    } else { CHECK(!table.count); CHECK(gpt_scratch_audit(d,1024,32,&table)!=GPT_OK); }
    CHECK(block_unregister(d)); return 0;
}

__declspec(dllexport) int scratch_signature_contract(void)
{
    uint8_t sample[512]={0};
    CHECK(!gpt_storage_signatures(sample,sizeof(sample)));
    memcpy(sample+3,"NTFS    ",8); CHECK(gpt_storage_signatures(sample,sizeof(sample))==GPT_SIGNATURE_FS);
    memset(sample,0,sizeof(sample)); memcpy(sample+504,"LABELONE",8);
    CHECK(gpt_storage_signatures(sample,sizeof(sample))==GPT_SIGNATURE_LVM);
    memset(sample,0,sizeof(sample)); sample[0]=0xfc; sample[1]=0x4e; sample[2]=0x2b; sample[3]=0xa9;
    CHECK(gpt_storage_signatures(sample,sizeof(sample))==GPT_SIGNATURE_RAID);
    memset(sample,0,sizeof(sample)); sample[511]='L'; CHECK(!gpt_storage_signatures(sample,sizeof(sample)));
    sample[17]=1; CHECK(!gpt_storage_signatures(sample,sizeof(sample))); /* unknown stays unknown */
    CHECK(!gpt_storage_signatures(0,512));
    return 0;
}
__declspec(dllexport) int scratch_evidence_contract(const uint8_t *data,size_t bytes,int nonzero,unsigned int flags,int expected)
{
    disk=data; disk_length=bytes; disk_sector=512;
    struct block_device *d=block_register("evidence",512,bytes/512,read_disk,0); CHECK(d);
    struct gpt_table table; struct gpt_scratch_evidence evidence;
    enum gpt_result r=gpt_scratch_inspect(d,1024,32,&table,&evidence);
    CHECK((int)r==expected);
    if (r==GPT_OK) { CHECK(evidence.scratch_nonzero==(nonzero!=0)); CHECK(evidence.signatures==flags); }
    CHECK(block_unregister(d)); return 0;
}
static unsigned int write_calls,flush_calls;
static enum block_result mock_write_result=BLOCK_OK;
static enum block_result mock_write(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{ (void)c; (void)n; (void)b; (void)z; observed=l; ++write_calls; return mock_write_result; }
static enum block_result mock_flush(void *c) { (void)c; ++flush_calls; return BLOCK_OK; }
__declspec(dllexport) int block_write_contract(void)
{
    uint8_t data[1025]; write_calls=flush_calls=0;
    struct block_device *d=block_register("write-contract",512,8,read_disk,0); CHECK(d);
    CHECK(block_write(d,0,1,data,512)==BLOCK_UNSUPPORTED && !write_calls);
    CHECK(block_set_writable(d,mock_write,mock_flush));
    struct block_device *p=block_partition(d,"write-contractp1",2,3); CHECK(p && p->writable && p->flushable);
    CHECK(block_write(p,0,1,data+1,512)==BLOCK_OK && observed==2);
    CHECK(block_write(p,2,1,data+1,512)==BLOCK_OK && observed==4);
    CHECK(block_write(p,1,2,data+1,1024)==BLOCK_OK && observed==3);
    CHECK(d->write_generation==3&&p->write_generation==0&&block_is_dirty(d));
    CHECK(block_write(p,2,2,data,1024)==BLOCK_RANGE);
    CHECK(block_write(p,UINT64_MAX,1,data,512)==BLOCK_RANGE);
    CHECK(block_write(p,0,UINT32_MAX,data,SIZE_MAX)==BLOCK_INVALID);
    CHECK(block_write(p,0,0,data,0)==BLOCK_INVALID);
    CHECK(block_write(p,0,1,data,513)==BLOCK_INVALID && write_calls==3);
    p->first=7; CHECK(block_write(p,1,1,data,512)==BLOCK_RANGE && write_calls==3); p->first=2;
    CHECK(block_flush(p)==BLOCK_OK && flush_calls==1);
    CHECK(!block_is_dirty(d)&&d->durable_generation==d->write_generation);
    mock_write_result=BLOCK_WRITE_UNKNOWN;CHECK(block_write(p,0,1,data,512)==BLOCK_WRITE_UNKNOWN&&d->uncertain_write&&block_is_dirty(d));
    CHECK(block_flush(d)==BLOCK_OK&&!block_is_dirty(d)&&d->uncertain_write);mock_write_result=BLOCK_OK;
    CHECK(block_sync_freeze(d)&&block_write(p,0,1,data,512)==BLOCK_BUSY);block_sync_thaw(d);CHECK(block_write(p,0,1,data,512)==BLOCK_OK);
    CHECK(block_retain(p)); block_offline(d);
    CHECK(block_write(p,0,1,data,512)==BLOCK_OFFLINE && block_flush(p)==BLOCK_OFFLINE && write_calls==5 && flush_calls==2);
    CHECK(!block_unregister(p)); block_release(p); CHECK(block_unregister(p) && block_unregister(d));
    CHECK(block_write(d,0,1,data,512)==BLOCK_INVALID); return 0;
}
