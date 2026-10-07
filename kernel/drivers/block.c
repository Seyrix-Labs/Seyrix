#include <seyrix/block.h>
static struct block_device devices[BLOCK_LIMIT];
static uint64_t next_id = 1;
static bool equal(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static bool live(const struct block_device *d)
{
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { if (d==&devices[i]) { return d->id!=0; } }
    return false;
}
struct block_device *block_register(const char *name, uint32_t size, uint64_t blocks, block_read_fn read, void *context)
{
    if (!name || !*name || !read || size<512 || size>4096 || (size & (size-1)) || !blocks || blocks>UINT64_MAX/size || next_id==UINT64_MAX) { return 0; }
    unsigned int len=0, slot=BLOCK_LIMIT;
    while (len<BLOCK_NAME && name[len]) { if ((unsigned char)name[len]<33 || (unsigned char)name[len]>126) { return 0; } ++len; }
    if (len==BLOCK_NAME) { return 0; }
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        if (devices[i].id && equal(name,devices[i].name)) { return 0; }
        if (!devices[i].id && slot==BLOCK_LIMIT) { slot=i; }
    }
    if (slot==BLOCK_LIMIT) { return 0; }
    struct block_device *d=&devices[slot];
    *d=(struct block_device){.id=next_id++,.blocks=blocks,.bytes=blocks*size,.sector_size=size,.readable=true,.read=read,.context=context};
    for (unsigned int i=0;i<=len;++i) { d->name[i]=name[i]; }
    return d;
}
static enum block_result child_read(void *context,uint64_t lba,uint32_t count,void *buffer,size_t length)
{
    struct block_device *d=context;
    if (!live(d->parent) || lba>UINT64_MAX-d->first) { return BLOCK_RANGE; }
    return block_read(d->parent,d->first+lba,count,buffer,length);
}
struct block_device *block_partition(struct block_device *parent,const char *name,uint64_t first,uint64_t count)
{
    if (!live(parent) || !count || first>=parent->blocks || count>parent->blocks-first) { return 0; }
    struct block_device *d=block_register(name,parent->sector_size,count,child_read,0);
    if (d) { d->context=d; d->parent=parent; d->first=first; }
    return d;
}
bool block_unregister(struct block_device *d)
{
    if (!live(d) || d->references) { return false; }
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { if (devices[i].id && devices[i].parent==d) { return false; } }
    *d=(struct block_device){0}; return true;
}
struct block_device *block_get(uint64_t id)
{
    if (!id) { return 0; }
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { if (devices[i].id==id) { return &devices[i]; } }
    return 0;
}
bool block_retain(struct block_device *d)
{
    if (!live(d) || d->references==UINT32_MAX) { return false; }
    ++d->references; return true;
}
void block_release(struct block_device *d) { if (live(d) && d->references) { --d->references; } }
struct block_device *block_at(unsigned int i) { return i<BLOCK_LIMIT && devices[i].id ? &devices[i] : 0; }
enum block_result block_validate(const struct block_device *d,uint64_t lba,uint32_t count,const void *buffer,size_t length)
{
    if (!live(d) || !buffer || !count || count>SIZE_MAX/d->sector_size || length!=(size_t)count*d->sector_size) { return BLOCK_INVALID; }
    if (lba>=d->blocks || count>d->blocks-lba) { return BLOCK_RANGE; }
    return BLOCK_OK;
}
enum block_result block_read(struct block_device *d,uint64_t lba,uint32_t count,void *buffer,size_t length)
{
    enum block_result r=block_validate(d,lba,count,buffer,length);
    return r!=BLOCK_OK ? r : (!d->readable ? BLOCK_UNSUPPORTED : d->read(d->context,lba,count,buffer,length));
}
enum block_result block_write(struct block_device *d,uint64_t lba,uint32_t count,const void *buffer,size_t length)
{
    enum block_result r=block_validate(d,lba,count,buffer,length); return r==BLOCK_OK ? BLOCK_UNSUPPORTED : r;
}
enum block_result block_flush(struct block_device *d) { return live(d) ? BLOCK_UNSUPPORTED : BLOCK_INVALID; }
uint32_t block_sector_size(const struct block_device *d) { return live(d) ? d->sector_size : 0; }
uint64_t block_sector_count(const struct block_device *d) { return live(d) ? d->blocks : 0; }
