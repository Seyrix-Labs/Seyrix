#include <seyrix/nvme.h>
bool nvme_validate_cap(uint64_t cap,uint32_t version,struct nvme_caps *out)
{
    if (!out || cap==UINT64_MAX || (version>>16)<1 || (version>>16)>2) { return false; }
    *out=(struct nvme_caps){.depth=(unsigned int)(cap&65535)+1,.stride=4u<<((cap>>32)&15),
        .timeout_ticks=((unsigned int)((cap>>24)&255)+1)*50,.cqr=(cap&(1u<<16))!=0,
        .ams=(unsigned int)((cap>>17)&3),.nssrs=((cap>>36)&1)!=0,.css=(unsigned int)((cap>>37)&255),
        .mpsmin=(unsigned int)((cap>>48)&15),.mpsmax=(unsigned int)((cap>>52)&15)};
    /* 4 KiB pages, round-robin, conventional NVM command set, >=2 entries. */
    if (out->depth<2 || !(out->css&1) || out->mpsmin || out->mpsmax<out->mpsmin) { return false; }
    if (out->depth>32) { out->depth=32; }
    unsigned int depth=1; while (depth*2<=out->depth) { depth*=2; } out->depth=depth;
    return true;
}
static uint64_t u64(const uint8_t *p) { uint64_t n=0; for (unsigned int i=0;i<8;++i) { n|=(uint64_t)p[i]<<(8*i); } return n; }
bool nvme_namespace_parse(const uint8_t *p,struct nvme_namespace_info *out)
{
    if (!p || !out || (p[26]&0xe0) || (p[29]&7) || p[25]>15) { return false; }
    unsigned int format=p[26]&15;
    if (format>p[25] || (p[26]&16)) { return false; }
    const uint8_t *f=p+128+format*4;
    if (f[0] || f[1] || (f[2]!=9 && f[2]!=12)) { return false; }
    uint64_t size=u64(p), capacity=u64(p+8), used=u64(p+16); uint32_t block=1u<<f[2];
    if (!size || !capacity || capacity>size || used>capacity || size>UINT64_MAX/block) { return false; }
    *out=(struct nvme_namespace_info){.blocks=size,.capacity=capacity,.block_size=block}; return true;
}
bool nvme_prp(uint64_t physical,size_t length,uint64_t list_address,uint64_t *list,unsigned int capacity,uint64_t *prp1,uint64_t *prp2)
{
    if (!physical || (physical&4095) || !length || length>NVME_TRANSFER || physical>UINT64_MAX-length || !prp1 || !prp2) { return false; }
    unsigned int pages=(unsigned int)((length+4095)/4096);
    *prp1=physical; *prp2=0;
    if (pages==1) { return true; }
    if (pages==2) { *prp2=physical+4096; return true; }
    if (!list || !list_address || (list_address&4095) || capacity>512 || pages-1>capacity || list_address>UINT64_MAX-4095) { return false; }
    for (unsigned int i=0;i<pages-1;++i) { list[i]=physical+(uint64_t)(i+1)*4096; }
    *prp2=list_address; return true;
}
