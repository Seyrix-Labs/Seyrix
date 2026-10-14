#include <seyrix/physical_acceptance.h>
#include <seyrix/memory.h>
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
static uint8_t disk[ACCEPTANCE_BYTES];
static unsigned int writes,flushes,checks,fault;
static bool bad_range;
/* Host implementation of checksum primitive; transport tests link the actual
 * AHCI/GPT code separately. Python also reconstructs the persisted bytes. */
uint32_t gpt_crc32(const void *data,size_t bytes)
{
    const uint8_t *p=data; uint32_t crc=UINT32_MAX;
    for (size_t i=0;i<bytes;++i) { crc^=p[i]; for (unsigned int j=0;j<8;++j) { crc=(crc>>1)^(0xedb88320u & (0u-(crc&1))); } }
    return ~crc;
}
static void report(const char *s,uint64_t n) { (void)s; (void)n; }
static bool recheck(struct block_device *d) { (void)d; ++checks; return fault!=4 && !(fault==5 && checks>1); }
static enum block_result read_disk(void *c,uint64_t l,uint32_t n,void *b,size_t z)
{
    (void)c;
    if (!acceptance_bounds(l,n) || z!=(size_t)n*512) { bad_range=true; return BLOCK_RANGE; }
    memcpy(b,disk+(size_t)(l-ACCEPTANCE_FIRST)*512,z);
    if (fault==3 && writes) { ((uint8_t *)b)[0]^=1; }
    if (fault==6) { return BLOCK_IO; }
    return BLOCK_OK;
}
static enum block_result write_disk(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{
    (void)c; ++writes;
    if (!acceptance_bounds(l,n) || z!=(size_t)n*512) { bad_range=true; return BLOCK_RANGE; }
    memcpy(disk+(size_t)(l-ACCEPTANCE_FIRST)*512,b,z);
    return fault==1 ? BLOCK_WRITE_UNKNOWN : BLOCK_OK;
}
static enum block_result flush_disk(void *c) { (void)c; ++flushes; return fault==2 ? BLOCK_WRITE_UNKNOWN : BLOCK_OK; }
__declspec(dllexport) int acceptance_host_contract(void)
{
    CHECK(ACCEPTANCE_BYTES==4096 && ACCEPTANCE_COUNT==8);
    CHECK(acceptance_bounds(ACCEPTANCE_FIRST,8));
    CHECK(acceptance_bounds(ACCEPTANCE_FIRST+7,1));
    CHECK(!acceptance_bounds(ACCEPTANCE_FIRST-1,1) && !acceptance_bounds(ACCEPTANCE_FIRST+7,2));
    CHECK(!acceptance_bounds(UINT64_MAX,UINT32_MAX) && !acceptance_bounds(ACCEPTANCE_FIRST,0));
    memset(disk,0,sizeof(disk)); memcpy(disk+508,"EFI PART",8);
    CHECK(acceptance_gpt_marker(disk,sizeof(disk)) && !acceptance_gpt_marker(disk,512));
    CHECK(!acceptance_gpt_marker(0,UINT64_MAX));
    struct block_device *d=block_register("patriot",512,ACCEPTANCE_BLOCKS,read_disk,0);
    CHECK(d && block_set_writable(d,write_disk,flush_disk) && block_retain(d));
    for (fault=0;fault<=6;++fault) {
        memset(disk,0,sizeof(disk)); writes=flushes=checks=0; bad_range=false;
        block_physical_disarm();
        CHECK(!acceptance_verify(d,report) && !writes && !flushes);
        CHECK(block_physical_authorize(d));
        bool success=acceptance_execute(d,recheck,report);
        block_physical_disarm();
        CHECK(!bad_range && success==(fault==0));
        if (!fault) {
            CHECK(writes==1 && flushes==1);
            CHECK(acceptance_verify(d,report)); /* independently rebuilt pattern */
            CHECK(writes==1 && flushes==1);
            disk[4095]^=1; CHECK(!acceptance_verify(d,report));
        } else if (fault==1) { CHECK(writes==1 && flushes==0); }
        else if (fault==2 || fault==3) { CHECK(writes==1 && flushes==1); }
        else { CHECK(!writes && !flushes); }
    }
    d->blocks--; writes=flushes=0;
    CHECK(!acceptance_execute(d,recheck,report) && !writes && !flushes);
    uint8_t pattern[4096]; acceptance_pattern(pattern,sizeof(pattern));
    CHECK(gpt_crc32(pattern,sizeof(pattern))==0x411c632eu);
    return 0;
}
