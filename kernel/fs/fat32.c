#include <seyrix/fat32.h>
/* No disk-sized allocations. One serialized volume, one sector scratch buffer,
 * bounded traversal, and a vnode copied into each VFS handle. */
#define CHAIN_LIMIT 65536u
struct volume { struct block_device *device; uint64_t id, total, fat, data; uint32_t sector, spc, clusters, root, fat_sectors; bool mounted; };
static struct volume vol;
static unsigned char scratch[4096];
static struct vnode result_node;
static uint16_t u16(const unsigned char *p) { return (uint16_t)(p[0]|((uint16_t)p[1]<<8)); }
static uint32_t u32(const unsigned char *p) { return (uint32_t)u16(p)|((uint32_t)u16(p+2)<<16); }
static bool cluster_ok(uint32_t c) { return c>=2 && c<vol.clusters+2 && c<0x0ffffff0; }
static int sector(uint64_t lba)
{
    if (!vol.device || block_get(vol.id)!=vol.device || lba>=vol.total) { return -SEYRIX_ERR_IO; }
    return block_read(vol.device,lba,1,scratch,vol.sector)==BLOCK_OK ? 0 : -SEYRIX_ERR_IO;
}
static int next_cluster(uint32_t c,uint32_t *next)
{
    if (!cluster_ok(c)) { return -SEYRIX_ERR_IO; }
    uint64_t offset=(uint64_t)c*4;
    if (offset/vol.sector>=vol.fat_sectors || sector(vol.fat+offset/vol.sector)) { return -SEYRIX_ERR_IO; }
    uint32_t value=u32(scratch+offset%vol.sector)&0x0fffffff;
    if (value>=0x0ffffff8) { *next=0; return 0; }
    if (!cluster_ok(value)) { return -SEYRIX_ERR_IO; }
    *next=value; return 0;
}
/* Floyd detection rejects cycles even when declared size would hide them.
 * The fixed cap also bounds adversarial work on otherwise valid long chains. */
static int chain(uint32_t first,uint64_t minimum,uint32_t *length)
{
    uint32_t slow=first,fast=first,current=first,n=0;
    if (!cluster_ok(first)) { return -SEYRIX_ERR_IO; }
    while (current) {
        if (++n>CHAIN_LIMIT || n>vol.clusters || next_cluster(current,&current)) { return -SEYRIX_ERR_IO; }
        if (slow && next_cluster(slow,&slow)) { return -SEYRIX_ERR_IO; }
        for (unsigned int i=0;i<2 && fast;++i) { if (next_cluster(fast,&fast)) { return -SEYRIX_ERR_IO; } }
        if (fast && slow==fast) { return -SEYRIX_ERR_IO; }
    }
    if (minimum>(uint64_t)n*vol.spc*vol.sector) { return -SEYRIX_ERR_IO; }
    if (length) { *length=n; } return 0;
}
static int64_t prepare(void *argument)
{
    struct block_device *d=argument;
    vol=(struct volume){.device=d,.id=d->id,.total=d->blocks,.sector=d->sector_size};
    if ((vol.sector!=512 && vol.sector!=4096) || sector(0)) { return -SEYRIX_ERR_IO; }
    uint32_t spc=scratch[13],reserved=u16(scratch+14),fats=scratch[16],fs=u32(scratch+36),total=u32(scratch+32);
    uint16_t flags=u16(scratch+40);
    uint32_t root=u32(scratch+44); unsigned int media=scratch[21];
    uint16_t info=u16(scratch+48),backup=u16(scratch+50);
    if (scratch[510]!=0x55 || scratch[511]!=0xaa || u16(scratch+11)!=vol.sector ||
        !spc || spc>128 || (spc&(spc-1)) || (uint64_t)spc*vol.sector>32768 ||
        !reserved || (fats!=1 && fats!=2) || u16(scratch+17) || u16(scratch+19) || u16(scratch+22) ||
        !fs || !total || total>d->blocks || u16(scratch+42) || (flags&0xff70) ||
        ((flags&128) && (flags&15)>=fats) || (root&0xf0000000) || media<0xf0 ||
        (info!=0xffff && info>=reserved) || (backup!=0xffff && backup>=reserved)) { return -SEYRIX_ERR_INVAL; }
    uint64_t data=(uint64_t)reserved+(uint64_t)fats*fs;
    if (data>=total) { return -SEYRIX_ERR_INVAL; }
    uint64_t clusters=(total-data)/spc;
    if (clusters<65525 || clusters>0x0fffffee || (clusters+2)*4>(uint64_t)fs*vol.sector) { return -SEYRIX_ERR_INVAL; }
    vol.total=total; vol.spc=spc; vol.fat=reserved+((flags&128) ? (uint64_t)(flags&15)*fs : 0);
    vol.fat_sectors=fs; vol.data=data; vol.clusters=(uint32_t)clusters; vol.root=root;
    if (!cluster_ok(root) || chain(root,0,0)) { return -SEYRIX_ERR_IO; }
    /* Validate reserved FAT entries and FAT media descriptor. */
    if (sector(vol.fat) || (u32(scratch)&0x0fffffff)!=(0x0fffff00u|media) || (u32(scratch+4)&0x03ffffff)!=0x03ffffff) { return -SEYRIX_ERR_IO; }
    vol.mounted=true; return 0;
}
static bool equal_name(const char *a,const char *b)
{
    for (;;) {
        unsigned char x=(unsigned char)*a++,y=(unsigned char)*b++;
        if (x>='A' && x<='Z') { x+=32; } if (y>='A' && y<='Z') { y+=32; }
        if (x!=y) { return false; } if (!x) { return true; }
    }
}
static int short_name(const unsigned char *e,char *out)
{
    unsigned int n=0;
    for (unsigned int part=0;part<2;++part) {
        unsigned int start=part ? 8 : 0,end=part ? 11 : 8,stop=end;
        while (stop>start && e[stop-1]==' ') { --stop; }
        if (!part && stop==start) { return -SEYRIX_ERR_IO; }
        if (part && stop>start) { out[n++]='.'; }
        for (unsigned int j=start;j<stop;++j) {
            unsigned char c=e[j];
            if (c<33 || c>126 || c=='/' || c=='\\' || c==':' || c=='"' || c=='*' || c=='?' || c=='<' || c=='>' || c=='|' || c=='.' || c=='+' || c==',' || c==';' || c=='=' || c=='[' || c==']') { return -SEYRIX_ERR_IO; }
            if ((e[12]&(part ? 16 : 8)) && c>='A' && c<='Z') { c+=32; }
            out[n++]=(char)c;
        }
    }
    out[n]=0; return 0;
}
/* LFN intentionally unsupported: skip every LFN entry, never trust its UTF-16,
 * checksum or ordinal. Only validated short aliases can become VFS names. */
static int directory(uint32_t first,uint64_t wanted,const char *find,struct seyrix_dirent *out,struct vnode *node)
{
    uint32_t count=0;
    if (chain(first,0,&count)) { return -SEYRIX_ERR_IO; }
    uint32_t current=first; uint64_t index=0,scanned=0;
    for (uint32_t k=0;k<count;++k) {
        for (uint32_t s=0;s<vol.spc;++s) {
            if (sector(vol.data+(uint64_t)(current-2)*vol.spc+s)) { return -SEYRIX_ERR_IO; }
            for (unsigned int at=0;at<vol.sector;at+=32) {
                if (++scanned>1048576) { return -SEYRIX_ERR_IO; }
                const unsigned char *e=scratch+at;
                if (!e[0]) { return find ? -SEYRIX_ERR_NOENT : 0; }
                if (e[0]==0xe5 || e[11]==15) { continue; }
                if (e[11]&0xc0 || e[12]&~24u || ((e[11]&24)==24) || u16(e+20)&0xf000) { return -SEYRIX_ERR_IO; }
                if (e[11]&8) { continue; }
                if (e[0]=='.') {
                    bool dot=e[1]==' ',dotdot=e[1]=='.' && e[2]==' ';
                    if ((!dot && !dotdot) || !(e[11]&16) || u32(e+28)) { return -SEYRIX_ERR_IO; }
                    for (unsigned int j=dot ? 1 : 2;j<11;++j) { if (e[j]!=' ') { return -SEYRIX_ERR_IO; } }
                    continue;
                }
                char name[128]={0}; if (short_name(e,name)) { return -SEYRIX_ERR_IO; }
                uint32_t start=((uint32_t)u16(e+20)<<16)|u16(e+26),size=u32(e+28); bool dir=(e[11]&16)!=0;
                if ((dir && size) || ((dir || size) && !cluster_ok(start)) || (!dir && !size && start && !cluster_ok(start)) || (uint64_t)size>(uint64_t)vol.clusters*vol.spc*vol.sector) { return -SEYRIX_ERR_IO; }
                if (find ? !equal_name(name,find) : index++!=wanted) { continue; }
                /* Copy disk entry before chain validation overwrites scratch. */
                struct seyrix_dirent entry={.size=size,.type=dir ? 1u : 0u};
                for (unsigned int j=0;name[j];++j) { entry.name[j]=name[j]; }
                if (start && chain(start,size,0)) { return -SEYRIX_ERR_IO; }
                if (out) { *out=entry; }
                if (node) { *node=(struct vnode){.data=(const void *)(uintptr_t)start,.size=size,.directory=dir}; }
                return find ? 0 : 1;
            }
        }
        if (next_cluster(current,&current)) { return -SEYRIX_ERR_IO; }
    }
    return find ? -SEYRIX_ERR_NOENT : 0;
}
struct lookup_request { const char *path; const struct vnode **out; };
static const struct filesystem driver;
static int64_t lookup_work(void *argument)
{
    struct lookup_request *r=argument;
    if (!vol.mounted) { return -SEYRIX_ERR_INVAL; }
    struct vnode node={.fs=&driver,.data=(const void *)(uintptr_t)vol.root,.directory=true};
    const char *p=r->path+1;
    while (*p) {
        if (!node.directory) { return -SEYRIX_ERR_NOTDIR; }
        char component[VFS_PATH_MAX]={0}; unsigned int n=0;
        while (*p && *p!='/') { if (n==sizeof(component)-1) { return -SEYRIX_ERR_NAMETOOLONG; } component[n++]=*p++; }
        if (*p) { ++p; }
        int status=directory((uint32_t)(uintptr_t)node.data,0,component,0,&node);
        if (status) { return status; } node.fs=&driver;
    }
    result_node=node; *r->out=&result_node; return 0;
}
static int lookup(const char *path,const struct vnode **out) { struct lookup_request r={path,out}; return (int)vfs_io(lookup_work,&r); }
struct read_request { const struct vnode *node; uint64_t offset; void *buffer; size_t size; };
static int64_t read_work(void *argument)
{
    struct read_request *r=argument;
    if (r->offset>=r->node->size || !r->size) { return 0; }
    uint32_t c=(uint32_t)(uintptr_t)r->node->data;
    if (chain(c,r->node->size,0)) { return -SEYRIX_ERR_IO; }
    uint64_t cluster_bytes=(uint64_t)vol.spc*vol.sector,skip=r->offset/cluster_bytes;
    while (skip--) { if (next_cluster(c,&c) || !c) { return -SEYRIX_ERR_IO; } }
    size_t size=r->size; if (size>r->node->size-r->offset) { size=(size_t)(r->node->size-r->offset); }
    uint64_t within=r->offset%cluster_bytes; size_t done=0;
    while (done<size) {
        if (!cluster_ok(c) || sector(vol.data+(uint64_t)(c-2)*vol.spc+within/vol.sector)) { return -SEYRIX_ERR_IO; }
        size_t offset=(size_t)(within%vol.sector),n=vol.sector-offset;
        if (n>size-done) { n=size-done; }
        for (size_t i=0;i<n;++i) { ((unsigned char *)r->buffer)[done+i]=scratch[offset+i]; }
        done+=n; within+=n;
        if (within==cluster_bytes && done<size) { within=0; if (next_cluster(c,&c) || !c) { return -SEYRIX_ERR_IO; } }
    }
    return (int64_t)done;
}
static int64_t read_node(const struct vnode *node,uint64_t offset,void *buffer,size_t size) { struct read_request r={node,offset,buffer,size}; return vfs_io(read_work,&r); }
struct directory_request { const struct vnode *node; uint64_t offset; struct seyrix_dirent *entry; };
static int64_t directory_work(void *argument) { struct directory_request *r=argument; return directory((uint32_t)(uintptr_t)r->node->data,r->offset,0,r->entry,0); }
static int enumerate(const struct vnode *node,uint64_t offset,struct seyrix_dirent *out) { struct directory_request r={node,offset,out}; return (int)vfs_io(directory_work,&r); }
static const struct filesystem driver={.lookup=lookup,.read=read_node,.readdir=enumerate};
int fat32_prepare(struct block_device *d,const struct filesystem **out)
{
    if (!d || !out || vol.mounted) { return -SEYRIX_ERR_INVAL; }
    int r=(int)vfs_io(prepare,d);
    if (r) { if (r!=-SEYRIX_ERR_BUSY) { vol=(struct volume){0}; } return r; }
    if (!block_retain(d)) { vol=(struct volume){0}; return -SEYRIX_ERR_IO; }
    *out=&driver; return 0;
}
void fat32_release(void) { if (vol.mounted) { block_release(vol.device); } vol=(struct volume){0}; result_node=(struct vnode){0}; }
