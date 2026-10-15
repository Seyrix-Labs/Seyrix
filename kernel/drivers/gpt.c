#include <seyrix/gpt.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#include <seyrix/memory.h>
#define ENTRY_BYTES 16384u
/* Single scanning control thread; bounded scratch stays off kernel stack. */
static uint8_t sector[4096], backup[4096], entries[ENTRY_BYTES], other[ENTRY_BYTES];
static bool scanning;
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24); }
static uint64_t u64(const uint8_t *p) { return u32(p)|((uint64_t)u32(p+4)<<32); }
uint32_t gpt_crc32(const void *data,size_t bytes)
{
    const uint8_t *p=data; uint32_t crc=UINT32_MAX;
    for (size_t i=0;i<bytes;++i) { crc^=p[i]; for (unsigned int j=0;j<8;++j) { crc=(crc>>1)^(0xedb88320u & (0u-(crc&1))); } }
    return ~crc;
}
static bool zero(const uint8_t *p,unsigned int n) { for (unsigned int i=0;i<n;++i) { if (p[i]) { return false; } } return true; }
static bool read_array(struct block_device *d,uint64_t first,unsigned int count,uint8_t *buffer)
{
    /* One logical block is supported even by backends with small MDTS limits.
     * Geometry was checked before this helper; never silently shorten a read. */
    for (unsigned int i=0;i<count;++i) {
        if (block_read(d,first+i,1,buffer+(size_t)i*d->sector_size,d->sector_size)!=BLOCK_OK) { return false; }
    }
    return true;
}
static bool header(uint8_t *p,struct block_device *d,uint64_t here,uint64_t there)
{
    if (memcmp(p,"EFI PART",8) || u32(p+8)!=0x10000 || u32(p+12)<92 || u32(p+12)>d->sector_size || u32(p+20) ||
        u64(p+24)!=here || u64(p+32)!=there || u64(p+40)>u64(p+48) || u64(p+40)<2 || u64(p+48)>=d->blocks-1 || zero(p+56,16)) { return false; }
    uint32_t saved=u32(p+16); memset(p+16,0,4); uint32_t crc=gpt_crc32(p,u32(p+12));
    for (unsigned int i=0;i<4;++i) { p[16+i]=(uint8_t)(saved>>(8*i)); }
    return crc==saved;
}
static bool name(const uint8_t *p,char *out)
{
    unsigned int n=0; bool ended=false;
    for (unsigned int i=0;i<36;++i) {
        uint32_t c=p[2*i]|((uint32_t)p[2*i+1]<<8);
        if (!c) { ended=true; continue; }
        if (ended) { return false; }
        if (c>=0xd800 && c<=0xdbff) {
            if (++i>=36) { return false; }
            uint32_t low=p[2*i]|((uint32_t)p[2*i+1]<<8);
            if (low<0xdc00 || low>0xdfff) { return false; }
            c=0x10000+((c-0xd800)<<10)+(low-0xdc00);
        } else if (c>=0xdc00 && c<=0xdfff) { return false; }
        if (c<32 || c==127) { c='?'; }
        if (c<128) { out[n++]=(char)c; }
        else if (c<2048) { out[n++]=(char)(0xc0|(c>>6)); out[n++]=(char)(0x80|(c&63)); }
        else if (c<65536) { out[n++]=(char)(0xe0|(c>>12)); out[n++]=(char)(0x80|((c>>6)&63)); out[n++]=(char)(0x80|(c&63)); }
        else { out[n++]=(char)(0xf0|(c>>18)); out[n++]=(char)(0x80|((c>>12)&63)); out[n++]=(char)(0x80|((c>>6)&63)); out[n++]=(char)(0x80|(c&63)); }
    }
    out[n]=0; return true;
}
static enum gpt_result scan(struct block_device *d,struct gpt_table *out)
{
    if (!d || !out || d->blocks<6 || d->sector_size>4096) { return GPT_INVALID; }
    *out=(struct gpt_table){0};
    if (block_read(d,0,1,sector,d->sector_size)!=BLOCK_OK) { return GPT_IO; }
    if (sector[510]!=0x55 || sector[511]!=0xaa) { return GPT_NONE; }
    unsigned int protective=0;
    for (unsigned int i=0;i<4;++i) {
        uint8_t *e=sector+446+16*i;
        if (e[4]==0xee) { if (u32(e+8)!=1 || u32(e+12)!=(d->blocks-1>UINT32_MAX ? UINT32_MAX : (uint32_t)(d->blocks-1))) { return GPT_INVALID; } ++protective; }
        else if (e[4]) { return GPT_INVALID; } /* Hybrid MBR deliberately rejected. */
    }
    if (!protective) { return GPT_NONE; }
    if (protective!=1) { return GPT_INVALID; }
    if (block_read(d,1,1,sector,d->sector_size)!=BLOCK_OK || block_read(d,d->blocks-1,1,backup,d->sector_size)!=BLOCK_OK) { return GPT_IO; }
    if (!header(sector,d,1,d->blocks-1) || !header(backup,d,d->blocks-1,1) ||
        memcmp(sector+40,backup+40,32) || memcmp(sector+80,backup+80,12)) { return GPT_INVALID; }
    uint32_t count=u32(sector+80), size=u32(sector+84);
    if (!count || size<128 || size%128 || (size & (size-1)) || count>ENTRY_BYTES/size) { return GPT_LIMIT; }
    uint32_t bytes=count*size, sectors=(bytes+d->sector_size-1)/d->sector_size;
    uint64_t first=u64(sector+72), second=u64(backup+72), usable=u64(sector+40), last=u64(sector+48);
    if (first<2 || first>=usable || sectors>usable-first || second<=last || second>=d->blocks-1 || sectors>d->blocks-1-second) { return GPT_INVALID; }
    if (!read_array(d,first,sectors,entries) || !read_array(d,second,sectors,other)) { return GPT_IO; }
    if (gpt_crc32(entries,bytes)!=u32(sector+88) || gpt_crc32(other,bytes)!=u32(backup+88) || memcmp(entries,other,bytes)) { return GPT_INVALID; }
    for (unsigned int i=0;i<count;++i) {
        uint8_t *e=entries+i*size;
        if (zero(e,16)) { continue; }
        uint64_t start=u64(e+32), end=u64(e+40);
        if (start>end || start<usable || end>last || zero(e+16,16)) { return GPT_INVALID; }
        if (out->count==GPT_PARTITIONS) { return GPT_LIMIT; }
        for (unsigned int j=0;j<out->count;++j) {
            struct gpt_partition *old=&out->partitions[j];
            if ((start<=old->last && end>=old->first) || !memcmp(e+16,old->guid,16)) { return GPT_INVALID; }
        }
        struct gpt_partition *p=&out->partitions[out->count++];
        memcpy(p->type,e,16); memcpy(p->guid,e+16,16); p->first=start; p->last=end; p->index=i+1;
        if (!name(e+56,p->name)) { return GPT_INVALID; }
    }
    return GPT_OK;
}
enum gpt_result gpt_scan(struct block_device *d,struct gpt_table *out)
{
#ifdef SEYRIX_PHYSICAL_WRITE
    (void)d; (void)out; return GPT_NONE;
#endif
    irq_state f=arch_irq_save(); if (scanning) { arch_irq_restore(f); return GPT_LIMIT; } scanning=true; arch_irq_restore(f);
    enum gpt_result r=scan(d,out); if (r!=GPT_OK && out) { *out=(struct gpt_table){0}; }
    f=arch_irq_save(); scanning=false; arch_irq_restore(f); return r;
}
enum gpt_result gpt_scratch_audit(struct block_device *d,uint64_t first,uint32_t count,struct gpt_table *out)
{
    if (!d || d->parent || d->sector_size!=512 || !count || first>=d->blocks || count>d->blocks-first) { return GPT_INVALID; }
    irq_state f=arch_irq_save(); if (scanning) { arch_irq_restore(f); return GPT_LIMIT; } scanning=true; arch_irq_restore(f);
    enum gpt_result r=scan(d,out);
    if (r==GPT_OK) {
        uint64_t last=first+count-1;
        if (first<u64(sector+40) || last>u64(sector+48)) { r=GPT_INVALID; }
        for (unsigned int i=0;i<out->count;++i) {
            if (first<=out->partitions[i].last && last>=out->partitions[i].first) { r=GPT_INVALID; }
        }
    }
    f=arch_irq_save(); scanning=false; arch_irq_restore(f); return r;
}
uint32_t gpt_storage_signatures(const uint8_t *p,size_t bytes)
{
    uint32_t found=0;
    if (!p) { return 0; }
    /* Conservative positive matches anywhere in sampled sectors. This is not
     * a complete format parser and never certifies an absence of metadata. */
    for (size_t i=0;i<bytes;++i) {
        size_t left=bytes-i;
        if ((left>=8 && (!memcmp(p+i,"NTFS    ",8) || !memcmp(p+i,"EXFAT   ",8) || !memcmp(p+i,"_BHRfS_M",8))) ||
            (left>=5 && (!memcmp(p+i,"FAT32",5) || !memcmp(p+i,"FAT16",5) || !memcmp(p+i,"FAT12",5))) ||
            (left>=4 && (!memcmp(p+i,"XFSB",4) || !memcmp(p+i,"LUKS",4))) ||
            (left>=2 && p[i]==0x53 && p[i+1]==0xef)) { found|=GPT_SIGNATURE_FS; }
        if ((left>=4 && (u32(p+i)==0xa92b4efc || u32(p+i)==0xde11de11)) ||
            (left>=24 && !memcmp(p+i,"Intel Raid ISM Cfg Sig.  ",24)) ||
            (left>=4 && !memcmp(p+i,"DDF1",4))) { found|=GPT_SIGNATURE_RAID; }
        if ((left>=8 && !memcmp(p+i,"LABELONE",8)) || (left>=6 && !memcmp(p+i,"LVM2 0",6))) { found|=GPT_SIGNATURE_LVM; }
    }
    return found;
}
static enum gpt_result inspect_window(struct block_device *d,uint64_t first,uint32_t count,bool scratch,struct gpt_scratch_evidence *out)
{
    for (uint32_t i=0;i<count;++i) {
        if (block_read(d,first+i,1,sector,512)!=BLOCK_OK) { return GPT_IO; }
        out->signatures|=gpt_storage_signatures(sector,512);
        if (scratch && !zero(sector,512)) { out->scratch_nonzero=true; }
    }
    return GPT_OK;
}
enum gpt_result gpt_scratch_inspect(struct block_device *d,uint64_t first,uint32_t count,struct gpt_table *layout,struct gpt_scratch_evidence *out)
{
    if (!out) { return GPT_INVALID; }
    *out=(struct gpt_scratch_evidence){0};
    if (!count || count>32) { return GPT_INVALID; }
    enum gpt_result r=gpt_scratch_audit(d,first,count,layout);
    if (r!=GPT_OK) { return r; }
    irq_state f=arch_irq_save(); if (scanning) { arch_irq_restore(f); return GPT_LIMIT; } scanning=true; arch_irq_restore(f);
    r=inspect_window(d,first,count,true,out);
    if (r==GPT_OK) { r=inspect_window(d,0,16,false,out); }
    uint32_t tail=d->blocks<256 ? (uint32_t)d->blocks : 256;
    if (r==GPT_OK) { r=inspect_window(d,d->blocks-tail,tail,false,out); }
    for (unsigned int i=0;r==GPT_OK && i<layout->count;++i) {
        uint64_t n=layout->partitions[i].last-layout->partitions[i].first+1;
        r=inspect_window(d,layout->partitions[i].first,n<8 ? (uint32_t)n : 8,false,out);
    }
    f=arch_irq_save(); scanning=false; arch_irq_restore(f); return r;
}
enum gpt_result gpt_publish(struct block_device *d,const struct gpt_table *t)
{
    struct block_device *created[GPT_PARTITIONS]={0};
    if (!d || !t || t->count>GPT_PARTITIONS) { return GPT_INVALID; }
    irq_state f=arch_irq_save();
    for (unsigned int i=0;i<t->count;++i) {
        char text[BLOCK_NAME]; unsigned int n=0;
        while (d->name[n] && n<BLOCK_NAME-12) { text[n]=d->name[n]; ++n; }
        if (d->name[n]) { goto failure; }
        text[n++]='p'; char digits[10]; unsigned int k=0, index=t->partitions[i].index;
        if (!index || t->partitions[i].last<t->partitions[i].first) { goto failure; }
        do { digits[k++]=(char)('0'+index%10); index/=10; } while (index);
        while (k) { text[n++]=digits[--k]; } text[n]=0;
        created[i]=block_partition(d,text,t->partitions[i].first,t->partitions[i].last-t->partitions[i].first+1);
        if (!created[i]) { goto failure; }
    }
    arch_irq_restore(f);
    for (unsigned int i=0;i<t->count;++i) { log_text("GPT: "); log_text(created[i]->name); log_text("\n"); log_hex("  first LBA: ",created[i]->first); log_hex("  last LBA: ",t->partitions[i].last); }
    return GPT_OK;
failure:
    for (unsigned int i=0;i<t->count;++i) { if (created[i]) { (void)block_unregister(created[i]); } }
    arch_irq_restore(f); return GPT_LIMIT;
}

#if defined(SEYRIX_4K_RUNBOUND) || defined(SEYRIX_4K_RUNBOUND_VERIFY)
#include <seyrix/physical_run.h>
enum gpt_result gpt_scratch_fingerprint(struct block_device *d,uint64_t first,uint32_t count,uint8_t hash[32])
{
    if (!d || !hash || d->parent || d->sector_size!=512 || !count || first>=d->blocks || count>d->blocks-first) { return GPT_INVALID; }
    irq_state f=arch_irq_save();if (scanning) { arch_irq_restore(f);return GPT_LIMIT; }scanning=true;arch_irq_restore(f);
    static struct gpt_table layout;
    enum gpt_result result=scan(d,&layout);
    if (result==GPT_OK) {
        uint64_t last=first+count-1;
        if (first<u64(sector+40) || last>u64(sector+48)) { result=GPT_INVALID; }
        for (unsigned int i=0;i<layout.count;++i) { if (first<=layout.partitions[i].last && last>=layout.partitions[i].first) { result=GPT_INVALID; } }
        if (result==GPT_OK) {
            struct run_sha digest;run_sha_init(&digest);run_sha_update(&digest,sector,512);run_sha_update(&digest,backup,512);
            size_t bytes=(size_t)u32(sector+80)*u32(sector+84);run_sha_update(&digest,entries,bytes);run_sha_update(&digest,other,bytes);run_sha_finish(&digest,hash);
        }
    }
    f=arch_irq_save();scanning=false;arch_irq_restore(f);return result;
}
#endif
