#include <seyrix/physical_acceptance.h>
#include <seyrix/gpt.h>
#include <seyrix/memory.h>
#ifdef SEYRIX_4K_RUNBOUND
#include <seyrix/physical_run.h>
#endif
static uint8_t expected[ACCEPTANCE_BYTES],actual[ACCEPTANCE_BYTES];
#ifndef SEYRIX_PATRIOT_4K_VERIFY
static uint8_t original[ACCEPTANCE_BYTES];
#endif
bool acceptance_bounds(uint64_t lba,uint32_t count)
{
    return count && lba>=ACCEPTANCE_FIRST && lba-ACCEPTANCE_FIRST<ACCEPTANCE_COUNT &&
        count<=ACCEPTANCE_COUNT-(lba-ACCEPTANCE_FIRST);
}
void acceptance_pattern(uint8_t *out,size_t bytes)
{
    /* ASCII hex avoids accidental binary superblock magic in the next audit.
     * Entire byte stream depends on immutable build/test strings and offset. */
#ifdef SEYRIX_4K_RUNBOUND
    if (bytes==4096 && run_active_pattern(out)) { return; }
#endif
    const char seed[]=ACCEPTANCE_SEED;
    uint32_t state=2166136261u;
    for (size_t i=0;i<sizeof(seed)-1;++i) { state=(state^(uint8_t)seed[i])*16777619u; }
    for (size_t i=0;i<bytes;++i) {
        state^=state<<13; state^=state>>17; state^=state<<5;
        out[i]=(uint8_t)"0123456789abcdef"[state&15];
    }
}
uint32_t acceptance_checksum(const void *p,size_t bytes) { return gpt_crc32(p,bytes); }
bool acceptance_gpt_marker(const uint8_t *p,size_t bytes)
{
    if (!p) { return false; }
    for (size_t i=0;i<bytes;++i) {
        if (bytes-i>=8 && !memcmp(p+i,"EFI PART",8)) { return true; }
    }
    return false;
}
static bool geometry(struct block_device *d)
{
    return d && !d->parent && !d->offline && d->sector_size==ACCEPTANCE_SECTOR_BYTES &&
        d->blocks==ACCEPTANCE_BLOCKS && ACCEPTANCE_FIRST<d->blocks &&
        ACCEPTANCE_COUNT<=d->blocks-ACCEPTANCE_FIRST;
}
static bool compare(acceptance_report_fn report,size_t offset,size_t bytes)
{
    report("readback bytes",bytes);
    report("expected CRC32",acceptance_checksum(expected+offset,bytes));
    report("observed CRC32",acceptance_checksum(actual+offset,bytes));
    for (size_t i=offset;i<offset+bytes;++i) {
        if (actual[i]!=expected[i]) { report("mismatch byte",i); return false; }
    }
    return true;
}
bool acceptance_verify(struct block_device *d,acceptance_report_fn report)
{
    if (!report || !geometry(d)) { return false; }
    acceptance_pattern(expected,sizeof(expected));
    report("expected full CRC32",acceptance_checksum(expected,sizeof(expected)));
    enum block_result r=block_read(d,ACCEPTANCE_FIRST,ACCEPTANCE_COUNT,actual,sizeof(actual));
    report("read-only verification status",r);
    return r==BLOCK_OK && compare(report,0,sizeof(actual));
}
#ifndef SEYRIX_PATRIOT_4K_VERIFY
bool acceptance_execute(struct block_device *d,acceptance_recheck_fn recheck,acceptance_report_fn report)
{
    /* Caller supplies the unique fresh AHCI identity/layout gate, then arms the
     * submission guard. This engine never authorizes a device or retries I/O. */
#ifndef SEYRIX_PATRIOT_4K
    if (!ACCEPTANCE_DISPOSABLE) { return false; }
#endif
    if (!geometry(d) || !recheck || !report || !recheck(d)) { return false; }
    enum block_result r=block_read(d,ACCEPTANCE_FIRST,ACCEPTANCE_COUNT,original,sizeof(original));
    report("original read status",r);
    if (r!=BLOCK_OK) { return false; }
    report("original CRC32 (volatile snapshot; no restoration)",acceptance_checksum(original,sizeof(original)));
    acceptance_pattern(expected,sizeof(expected));
    report("expected full CRC32",acceptance_checksum(expected,sizeof(expected)));
    /* Small, boundary, non-power-of-two and full-window transfers. Final full
     * pattern is recoverable on a second boot without the original RAM. */
    #ifdef SEYRIX_PATRIOT_4K
    static const struct { uint32_t offset,count; } steps[]={{0,8}};
#else
    static const struct { uint32_t offset,count; } steps[]={{0,1},{31,1},{1,2},{27,3},{8,8},{0,32}};
#endif
    for (unsigned int i=0;i<sizeof(steps)/sizeof(steps[0]);++i) {
        uint64_t lba=ACCEPTANCE_FIRST+steps[i].offset;
        size_t offset=(size_t)steps[i].offset*512,bytes=(size_t)steps[i].count*512;
        if (!acceptance_bounds(lba,steps[i].count) || !geometry(d) || !recheck(d)) { return false; }
        report("write LBA",lba); report("write sectors",steps[i].count); report("write bytes",bytes);
        r=block_write(d,lba,steps[i].count,expected+offset,bytes); report("write status",r);
        if (r!=BLOCK_OK) { return false; }
        r=block_flush(d); report("FLUSH CACHE EXT status",r);
        if (r!=BLOCK_OK) { return false; }
        r=block_read(d,lba,steps[i].count,actual+offset,bytes); report("readback status",r);
        if (r!=BLOCK_OK || !compare(report,offset,bytes)) { return false; }
    }
    return true;
}

#endif
