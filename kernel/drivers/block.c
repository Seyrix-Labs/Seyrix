#include <seyrix/block.h>
#ifdef SEYRIX_PATRIOT_4K
#include <seyrix/physical_acceptance.h>
#endif
#include <seyrix/sync.h>
#ifdef SEYRIX_4K_RUNBOUND
#include <seyrix/physical_run.h>
#include <seyrix/time.h>
#endif
static struct block_device devices[BLOCK_LIMIT];
static uint64_t next_id = 1;
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
static struct block_device *physical_write_target;
#endif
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
#if !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_AUTH_DIAGNOSTIC)
/* Capability metadata is shared with production registration. Diagnostic mode
 * exposes it to the same predicates but has no write/flush implementation. */
static bool set_capabilities(struct block_device *d,bool writing,bool flushing)
{
    if (!live(d) || d->parent || d->offline || !writing) { return false; }
    d->writable=true; d->flushable=flushing; return true;
}
#endif
#ifdef SEYRIX_AUTH_DIAGNOSTIC
bool block_diagnostic_capabilities(struct block_device *d,bool writing,bool flushing)
{ return set_capabilities(d,writing,flushing); }
#endif
#if !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
static enum block_result child_write(void *context,uint64_t lba,uint32_t count,const void *buffer,size_t length)
{
    struct block_device *d=context;
    if (!live(d->parent) || lba>UINT64_MAX-d->first) { return BLOCK_RANGE; }
    return block_write(d->parent,d->first+lba,count,buffer,length);
}
static enum block_result child_flush(void *context)
{
    return block_flush(((struct block_device *)context)->parent);
}
bool block_set_writable(struct block_device *d,block_write_fn write,block_flush_fn flush)
{
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    (void)d; (void)write; (void)flush; (void)set_capabilities; return false;
#else
    if (!set_capabilities(d,write!=0,flush!=0)) { return false; }
    d->write=write; d->flush=flush; d->durability=flush ? BLOCK_DURABILITY_FLUSH : BLOCK_DURABILITY_UNKNOWN; return true;
#endif
}
#endif
bool block_set_durability(struct block_device *d,enum block_driver driver,enum block_durability durability,enum block_operation operation)
{
    if (!live(d) || d->parent || driver==BLOCK_DRIVER_UNKNOWN || (!d->writable && (durability!=BLOCK_DURABILITY_UNKNOWN || operation!=BLOCK_OP_NONE)) ||
        (durability==BLOCK_DURABILITY_FLUSH && (!d->flushable || !d->flush || operation==BLOCK_OP_NONE)) ||
        (durability!=BLOCK_DURABILITY_FLUSH && operation!=BLOCK_OP_NONE)) { return false; }
    d->driver=driver; d->durability=durability; d->flush_operation=operation; return true;
}
void block_error_set(struct block_device *d,enum block_operation operation,enum block_result result,uint32_t native,uint32_t auxiliary,uint64_t timeout,const char *reason)
{
    if (!d) { return; } while (d->parent) { d=d->parent; }
    if (live(d)) { d->error=(struct block_error){operation,result,native,auxiliary,timeout,reason}; }
}
bool block_sync_freeze(struct block_device *d)
{
    if (!live(d) || d->parent) { return false; }
    irq_state f=arch_irq_save();
    if (d->sync_frozen) { arch_irq_restore(f); return false; }
    d->sync_frozen=true; bool ready=!d->outstanding_writes; arch_irq_restore(f); return ready;
}
void block_sync_thaw(struct block_device *d) { if (live(d) && !d->parent) { irq_state f=arch_irq_save(); d->sync_frozen=false; arch_irq_restore(f); } }
bool block_is_dirty(const struct block_device *d) { return live(d) && !d->parent && d->write_generation!=d->durable_generation; }
uint32_t block_outstanding_writes(const struct block_device *d) { return live(d) && !d->parent ? d->outstanding_writes : 0; }
void block_offline(struct block_device *d)
{
    if (!live(d)) { return; }
    d->offline=true;
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        if (devices[i].id && devices[i].parent==d) { block_offline(&devices[i]); }
    }
}
struct block_device *block_partition(struct block_device *parent,const char *name,uint64_t first,uint64_t count)
{
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    if (live(parent) && parent->usb_write_owner) { return 0; }
#endif
#ifdef SEYRIX_PHASE8A
    if (live(parent) && parent->writer_owner) { return 0; }
#endif
    if (!live(parent) || parent->offline || !count || first>=parent->blocks || count>parent->blocks-first) { return 0; }
    struct block_device *d=block_register(name,parent->sector_size,count,child_read,0);
    if (d) { d->context=d; d->parent=parent; d->first=first; d->readable=parent->readable;
#if !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
        d->writable=parent->writable && parent->write;
        d->flushable=parent->flushable && parent->flush;
        d->write=d->writable ? child_write : 0;
        d->flush=d->flushable ? child_flush : 0;
#endif
    }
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
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
bool block_usb_experiment_claim(struct block_device *d,const void *owner,uint64_t first,uint64_t count)
{
    if (!owner || !live(d) || d->driver!=BLOCK_DRIVER_USB_BOT || d->parent || d->offline ||
        !d->readable || d->writable || d->write || d->flush || d->references ||
        d->usb_write_owner || d->outstanding_writes || d->uncertain_write || d->sync_frozen ||
        !count || !first || first>=d->blocks || count>d->blocks-first) { return false; }
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        if (devices[i].id && devices[i].parent==d) { return false; }
    }
    irq_state f=arch_irq_save();
    if (!block_retain(d)) { arch_irq_restore(f); return false; }
    d->usb_write_owner=owner; d->usb_write_first=first; d->usb_write_count=count;
    arch_irq_restore(f); return true;
}
bool block_usb_experiment_owns(const struct block_device *d,const void *owner,uint64_t first,uint64_t count)
{
    return owner && d && live(d) && d->driver==BLOCK_DRIVER_USB_BOT && d->usb_write_owner==owner &&
        d->references==1 && d->usb_write_first==first && d->usb_write_count==count &&
        !d->usb_write_outcome_unknown && !d->offline;
}
bool block_usb_experiment_release(struct block_device *d,const void *owner,bool outcome_unknown)
{
    if (!owner || !live(d) || d->parent || d->usb_write_owner!=owner || d->references!=1) { return false; }
    if (outcome_unknown) {
        d->usb_write_outcome_unknown=true; d->sync_frozen=true; d->uncertain_write=true;
        return true; /* Keep the lease and reference until reboot. */
    }
    d->usb_write_owner=0; d->usb_write_first=0; d->usb_write_count=0;
    block_release(d); return true;
}
#endif
enum block_result block_validate(const struct block_device *d,uint64_t lba,uint32_t count,const void *buffer,size_t length)
{
    if (!live(d) || !buffer || !count || count>SIZE_MAX/d->sector_size || length!=(size_t)count*d->sector_size) { return BLOCK_INVALID; }
    if (d->offline) { return BLOCK_OFFLINE; }
    if (lba>UINT64_MAX-count || lba>=d->blocks || count>d->blocks-lba) { return BLOCK_RANGE; }
    return BLOCK_OK;
}
enum block_result block_read(struct block_device *d,uint64_t lba,uint32_t count,void *buffer,size_t length)
{
    enum block_result r=block_validate(d,lba,count,buffer,length);
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    if (r==BLOCK_OK) {
        const struct block_device *root=d;
        while (root->parent) { root=root->parent; }
        if (root->usb_write_owner) { return BLOCK_BUSY; }
    }
#endif
#ifdef SEYRIX_4K_RUNBOUND
    if (r!=BLOCK_OK || !run_read_gate(d,lba,count,length)) { return r!=BLOCK_OK ? r : BLOCK_UNSUPPORTED; }
    r=!d->readable ? BLOCK_UNSUPPORTED : d->read(d->context,lba,count,buffer,length);
    run_read_result(r,buffer,length);return r;
#else
    return r!=BLOCK_OK ? r : (!d->readable ? BLOCK_UNSUPPORTED : d->read(d->context,lba,count,buffer,length));
#endif
}
#if !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
static enum block_result write_with_owner(struct block_device *d,const void *owner,uint64_t lba,uint32_t count,const void *buffer,size_t length)
{
    (void)owner;
#ifdef SEYRIX_PHASE8A
    if (!owner) { return BLOCK_UNSUPPORTED; }
#endif
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
    if (!physical_write_target || d!=physical_write_target) { return BLOCK_UNSUPPORTED; }
    #ifdef SEYRIX_PATRIOT_4K
    if (lba!=ACCEPTANCE_FIRST || count!=8 || length!=4096) { return BLOCK_RANGE; }
    #else
    if (!count || lba<UINT64_C(468861000) || lba>UINT64_C(468861031) || count>UINT64_C(468861032)-lba) { return BLOCK_RANGE; }
    #endif
#endif
    enum block_result r=block_validate(d,lba,count,buffer,length);
    if (r!=BLOCK_OK) { return r; }
    if (!d->writable || !d->write) { return BLOCK_UNSUPPORTED; }
    struct block_device *root=d; uint64_t root_lba=lba;
    while (root->parent) { if (root_lba>UINT64_MAX-root->first) { return BLOCK_RANGE; } root_lba+=root->first; root=root->parent; }
#ifdef SEYRIX_PHASE8A
    if (root->writer_owner!=owner) { return BLOCK_BUSY; }
#endif
    if (root_lba>=root->blocks || count>root->blocks-root_lba) { return BLOCK_RANGE; }
    if (!root->writable || !root->write) { return BLOCK_UNSUPPORTED; }
    irq_state f=arch_irq_save();
    if (root->sync_frozen || root->outstanding_writes==UINT32_MAX) { arch_irq_restore(f); return BLOCK_BUSY; }
#ifdef SEYRIX_4K_RUNBOUND
    if (!run_take_write(d,lba,count,length,kernel_ticks())) { arch_irq_restore(f);return BLOCK_UNSUPPORTED; }
#endif
    ++root->outstanding_writes; arch_irq_restore(f);
    root->error=(struct block_error){0}; r=root->write(root->context,root_lba,count,buffer,length);
    f=arch_irq_save();
    if (r==BLOCK_OK || r==BLOCK_WRITE_UNKNOWN) { ++root->write_generation; if (!root->write_generation) { root->write_generation=1; root->durable_generation=0; } }
    if (r==BLOCK_WRITE_UNKNOWN) { root->uncertain_write=true; }
    --root->outstanding_writes;
    if (r!=BLOCK_OK && root->error.result==BLOCK_OK) { root->error=(struct block_error){BLOCK_OP_WRITE,r,0,0,0,"block write failed"}; }
#ifdef SEYRIX_4K_RUNBOUND
    run_write_result(r);
#endif
    arch_irq_restore(f); return r;
}
enum block_result block_write(struct block_device *d,uint64_t lba,uint32_t count,const void *buffer,size_t length)
{
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    (void)d; (void)lba; (void)count; (void)buffer; (void)length; (void)&write_with_owner; return BLOCK_UNSUPPORTED;
#else
    return write_with_owner(d,0,lba,count,buffer,length);
#endif
}
#ifdef SEYRIX_PHASE8A
bool block_writer_claim(struct block_device *d,const void *owner)
{
#ifdef SEYRIX_PHASE8C
    const uint64_t sectors=524288;
#elif defined(SEYRIX_PHASE8B)
    const uint64_t sectors=32768;
#else
    const uint64_t sectors=38;
#endif
    if (!owner || !live(d) || d->driver!=BLOCK_DRIVER_VIRTIO || d->blocks!=sectors || d->sector_size!=512 ||
        !d->writable || !d->flushable || d->parent || d->writer_owner || d->references || d->offline ||
        d->outstanding_writes || d->uncertain_write || d->sync_frozen) { return false; }
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *p=&devices[i];
        if (!p->id || p==d) { continue; }
        while (p->parent) { p=p->parent; }
        if (p==d) { return false; }
    }
    if (!block_retain(d)) { return false; } d->writer_owner=owner; return true;
}
bool block_writer_release(struct block_device *d,const void *owner)
{
    if (!live(d) || !owner || d->writer_owner!=owner || d->outstanding_writes) { return false; }
    d->writer_owner=0; block_release(d); return true;
}
enum block_result block_write_owned(struct block_device *d,const void *owner,uint64_t lba,uint32_t count,const void *buffer,size_t length)
{ return !owner ? BLOCK_INVALID : write_with_owner(d,owner,lba,count,buffer,length); }
#endif
enum block_result block_flush(struct block_device *d) {
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    (void)d; return BLOCK_UNSUPPORTED;
#else
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
    if (!physical_write_target || d!=physical_write_target) { return BLOCK_UNSUPPORTED; }
#endif
    if (!live(d)) { return BLOCK_INVALID; }
    while (d->parent) { d=d->parent; }
    if (d->offline) { return BLOCK_OFFLINE; }
    if (!d->flushable || !d->flush) { return BLOCK_UNSUPPORTED; }
#ifdef SEYRIX_4K_RUNBOUND
    if (!run_take_flush(d)) { return BLOCK_UNSUPPORTED; }
#endif
    uint64_t generation=d->write_generation; d->error=(struct block_error){0}; enum block_result r=d->flush(d->context);
    if (r==BLOCK_OK) { d->durable_generation=generation; }
    if (r!=BLOCK_OK && d->error.result==BLOCK_OK) { d->error=(struct block_error){d->flush_operation ? d->flush_operation : BLOCK_OP_FLUSH,r,0,0,0,"flush failed"}; }
#ifdef SEYRIX_4K_RUNBOUND
    run_flush_result(r);
#endif
    return r;
#endif
}
#endif
uint32_t block_sector_size(const struct block_device *d) { return live(d) ? d->sector_size : 0; }
uint64_t block_sector_count(const struct block_device *d) { return live(d) ? d->blocks : 0; }
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
bool block_physical_authorize(struct block_device *d)
{
#if defined(SEYRIX_4K_RUNBOUND)
    if (physical_write_target || !live(d) || !run_authorized(d,kernel_ticks()) || !d->writable || !d->flushable) { return false; }
    physical_write_target=d;return true;
#elif defined(SEYRIX_PATRIOT_4K) && !defined(SEYRIX_4K_HOST_TEST)
    /* Preparation artifact has no executable ownership grant. No input can arm. */
    (void)d; return false;
#else
    if (physical_write_target || !live(d) || d->parent || d->offline || !d->references || !d->writable || !d->flushable ||
        d->blocks!=UINT64_C(468862128) || d->sector_size!=512) { return false; }
    physical_write_target=d; return true;
#endif
}
void block_physical_disarm(void) { physical_write_target=0;
#ifdef SEYRIX_4K_RUNBOUND
    run_abort();
#endif
}
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
bool block_acceptance_permitted(struct block_device *d,uint64_t lba,uint32_t count,bool flush)
{
    return physical_write_target && d==physical_write_target && live(d) && !d->offline &&
        !d->parent && d->references && d->blocks==UINT64_C(468862128) && d->sector_size==512 &&
        #ifdef SEYRIX_PATRIOT_4K
        (flush || (lba==ACCEPTANCE_FIRST && count==8));
#else
        (flush || (count && lba>=UINT64_C(468861000) && lba<=UINT64_C(468861031) && count<=UINT64_C(468861032)-lba));
#endif
}
#endif
#endif
