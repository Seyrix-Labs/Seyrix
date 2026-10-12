#include <seyrix/sxfs_kernel.h>
#include <seyrix/snapshotfs.h>
#include <seyrix/virtio_block.h>
#include <seyrix/sync.h>
#include <seyrix/memory.h>
#include <seyrix/abi.h>
#include <seyrix/log.h>
#ifndef SEYRIX_PHASE8A
#error SXFS kernel adapter requires the isolated Phase8A build
#endif
_Static_assert(sizeof(size_t)==8,"SXFS adapter requires 64-bit offsets");
static struct sx_volume volume;
static struct block_device *device;
static uint64_t device_id,serial;
static struct vnode nodes[SX_NODES];
static const struct filesystem driver;
#ifdef SEYRIX_FS_FIXTURE
static unsigned int events,fail_event,fail_kind;
void sxfs_inject(unsigned int event,unsigned int kind) { events=0; fail_event=event; fail_kind=kind; }
unsigned int sxfs_events(void) { return events; }
static bool injected(void) { return ++events==fail_event; }
#else
static bool injected(void) { return false; }
#endif
static bool valid(void)
{ return device && block_get(device_id)==device && device->writer_owner==&volume && !device->offline; }
static int read_disk(void *c,uint32_t l,uint32_t n,void *b)
{ (void)c; return !valid() || block_read(device,l,n,b,(size_t)n*512)!=BLOCK_OK; }
static int write_disk(void *c,uint32_t l,uint32_t n,const void *b)
{
    (void)c;
    if (!valid()) { return 1; }
    if (injected()) {
#ifdef SEYRIX_FS_FIXTURE
        if (fail_kind) { (void)block_write_owned(device,&volume,l,n,b,(size_t)n*512); device->uncertain_write=true; }
#endif
        return 1;
    }
    return block_write_owned(device,&volume,l,n,b,(size_t)n*512)!=BLOCK_OK;
}
static int flush_disk(void *c)
{
    (void)c;
    if (!valid()) { return 1; }
    if (injected()) {
#ifdef SEYRIX_FS_FIXTURE
        if (fail_kind) { (void)block_flush(device); device->uncertain_write=true; }
#endif
        return 1;
    }
    return block_flush(device)!=BLOCK_OK;
}
static int error(int r)
{
    switch (r) {
    case SX_OK:return 0; case SX_DENIED:return -SEYRIX_ERR_ROFS;
    case SX_IO: case SX_CORRUPT:return -SEYRIX_ERR_IO;
    case SX_FULL:return -SEYRIX_ERR_NOSPC; case SX_NOENT:return -SEYRIX_ERR_NOENT;
    case SX_EXISTS:return -SEYRIX_ERR_EXIST; case SX_BUSY:return -SEYRIX_ERR_BUSY;
    case SX_UNSUPPORTED:return -SEYRIX_ERR_NOSYS; default:return -SEYRIX_ERR_INVAL;
    }
}
static int64_t request_work(void *r) { return error(sx_exec(&volume,r)); }
static int request(struct sx_request *r) { return (int)vfs_io(request_work,r); }
static void update_node(unsigned int i)
{
    unsigned char *e=volume.image+i*64;
    if(!e[0]) { nodes[i]=(struct vnode){0}; return; }
    if(!nodes[i].fs) { ++serial; nodes[i].data=(const void *)(uintptr_t)(serial*SX_NODES+i); }
    nodes[i].fs=&driver; nodes[i].size=sx_size(e); nodes[i].directory=e[0]==2;
}
static void update(void) { for(unsigned int i=0;i<SX_NODES;++i) { update_node(i); } }
static int index(const struct vnode *node,unsigned int *out)
{
    unsigned int i=(unsigned int)((uintptr_t)node->data&(SX_NODES-1));
    if (!volume.mounted || volume.poisoned || !valid()) { return -SEYRIX_ERR_IO; }
    if (node->fs!=&driver || !nodes[i].fs || nodes[i].data!=node->data) { return -SEYRIX_ERR_BADF; }
    *out=i; return 0;
}
static int refresh(struct vnode *node)
{ unsigned int i; int r=index(node,&i); if (!r) { *node=nodes[i]; } return r; }
/* VFS supplies canonical absolute paths. Traversal stays within the 128-byte
 * path limit, 31-byte component limit and SX_NODES-bounded tree. */
static int resolve_path(const char *path,unsigned int *out,bool parent,char name[32])
{
    unsigned int current=0,at=1;
    if (!volume.mounted || volume.poisoned || !valid()) { return -SEYRIX_ERR_IO; }
    if (!path[1]) { if (parent) { return -SEYRIX_ERR_INVAL; } *out=0; return 0; }
    while (path[at]) {
        unsigned int n=0;
        while (path[at] && path[at]!='/') { if (n==31) { return -SEYRIX_ERR_NAMETOOLONG; } name[n++]=path[at++]; }
        name[n]=0;
        if (!path[at] && parent) { *out=current; return 0; }
        struct sx_request r={.op=SX_LOOKUP,.parent=current,.name=name}; int result=request(&r);
        if (result) { return result; } current=r.node;
        if (path[at]) { if (!nodes[current].directory) { return -SEYRIX_ERR_NOTDIR; } ++at; }
    }
    *out=current; return 0;
}
static int lookup(const char *path,const struct vnode **out)
{ unsigned int i; char name[32]; int r=resolve_path(path,&i,false,name); if (!r) { *out=&nodes[i]; } return r; }
static int64_t read_node(const struct vnode *node,uint64_t offset,void *buffer,size_t size)
{
    unsigned int i; int result=index(node,&i); if (result) { return result; }
    struct sx_request r={.op=SX_READ,.node=i,.offset=(size_t)offset,.size=size,.buffer=buffer};
    result=request(&r); return result ? result : (int64_t)r.transferred;
}
static int64_t write_node(const struct vnode *node,uint64_t offset,const void *buffer,size_t size)
{
    unsigned int i; int result=index(node,&i); if (result) { return result; }
    struct sx_request r={.op=SX_WRITE,.node=i,.offset=(size_t)offset,.size=size,.buffer=(void *)buffer};
    result=request(&r); if (!result) { update_node(r.node); } return result ? result : (int64_t)r.transferred;
}
static int change(const char *path,enum vfs_change op,uint64_t size)
{
    unsigned int i; char name[32]; bool creating=op==VFS_CREATE || op==VFS_MKDIR;
    int result=resolve_path(path,&i,creating,name); if (result) { return result; }
    struct sx_request r={.op=op==VFS_CREATE ? SX_CREATE : op==VFS_MKDIR ? SX_MKDIR : op==VFS_REMOVE ? SX_REMOVE : SX_TRUNCATE,
        .node=i,.parent=i,.name=name,.size=(size_t)size};
    /* Reserve enough token space for all nodes before committing metadata. */
    if (serial>UINTPTR_MAX/SX_NODES-SX_NODES) { return -SEYRIX_ERR_OVERFLOW; }
    result=request(&r); if (!result) { update_node(r.node); } return result;
}
static int enumerate(const struct vnode *node,uint64_t offset,struct seyrix_dirent *out)
{
    unsigned int parent; int result=index(node,&parent); if (result) { return result; }
    uint64_t seen=0;
    for (unsigned int i=1;i<SX_NODES;++i) {
        unsigned char *e=volume.image+i*64;
        if (!e[0] || sx_parent(e)!=parent) { continue; }
        if (seen++!=offset) { continue; }
        *out=(struct seyrix_dirent){.size=nodes[i].size,.type=nodes[i].directory ? 1u : 0u};
        for (unsigned int j=0;j<32 && sx_name(e)[j];++j) { out->name[j]=(char)sx_name(e)[j]; } return 1;
    }
    return 0;
}
static int sync_volume(void) { struct sx_request r={.op=SX_SYNC}; return request(&r); }
static int release(void)
{
    struct sx_request r={.op=SX_UNMOUNT}; int result=request(&r); if (result) { return result; }
    irq_state f=arch_irq_save(); bool released=block_writer_release(device,&volume); arch_irq_restore(f);
    if (!released) { volume.poisoned=true; return -SEYRIX_ERR_IO; }
    device=0; memset(nodes,0,sizeof(nodes)); return 0;
}
static const struct filesystem driver={.lookup=lookup,.read=read_node,.readdir=enumerate,
    .write=write_node,.change=change,.refresh=refresh,.sync=sync_volume,.release=release};
struct prepare_request { struct block_device *device; bool format; };
static int64_t prepare_work(void *argument)
{
    struct prepare_request *r=argument; struct block_device *d=r->device;
    if (device) { return -SEYRIX_ERR_BUSY; }
    if (!d) { return -SEYRIX_ERR_INVAL; } uint64_t id=d->id;
    if (!virtio_block_sxfs_identity(d)) { return -SEYRIX_ERR_ROFS; }
    if (serial>UINTPTR_MAX/SX_NODES-SX_NODES) { return -SEYRIX_ERR_OVERFLOW; }
    irq_state f=arch_irq_save(); bool claimed=block_get(id)==d && block_writer_claim(d,&volume); arch_irq_restore(f);
    if (!claimed) { return -SEYRIX_ERR_BUSY; } device=d; device_id=d->id;
#ifdef SEYRIX_PHASE8C
    log_text("SXFS grant: VirtIO GET_ID SEYRIX-SXFS-8C, PCI 0000:00:06.0, 524288x512, exclusive root.\n");
#elif defined(SEYRIX_PHASE8B)
    log_text("SXFS grant: VirtIO GET_ID SEYRIX-SXFS-8B, PCI 0000:00:06.0, 32768x512, exclusive root.\n");
#else
    log_text("SXFS grant: VirtIO GET_ID SEYRIX-SXFS-8A, PCI 0000:00:06.0, 38x512, exclusive root.\n");
#endif
    struct sx_backend b={.fixture_authorized=true,.sectors=SX_SECTORS,.read=read_disk,.write=write_disk,.flush=flush_disk};
    sx_init(&volume,&b); struct sx_request q={.op=r->format ? SX_FORMAT : SX_MOUNT};
    int result=error(sx_exec(&volume,&q));
    if (r->format || result) {
        /* A poisoned session keeps the exclusive claim until reboot. Releasing
         * it would let a second caller replay an operation of unknown outcome. */
        if (!volume.poisoned) {
            f=arch_irq_save(); (void)block_writer_release(d,&volume); arch_irq_restore(f); device=0;
        }
        return result;
    }
    memset(nodes,0,sizeof(nodes)); update(); return 0;
}
int sxfs_prepare(struct block_device *d,bool format,const struct filesystem **out)
{
    struct prepare_request r={d,format}; int result=(int)vfs_io(prepare_work,&r);
    if (!result && !format) { *out=&driver; } return result;
}
bool sxfs_power_ready(void) { return !device || (!volume.poisoned && !volume.mounted); }

#ifdef SEYRIX_PHASE8C_INTERRUPT
#include <seyrix/scheduler.h>
void sxfs_commit_observe(unsigned int stage,uint64_t generation)
{
    if(stage!=SEYRIX_PHASE8C_INTERRUPT || generation<=1) { return; }
    log_hex("SXFS8C live interruption generation: ",generation);
    log_hex("SXFS8C live interruption stage: ",stage);
    log_text("SXFS8C live interruption HOLD: worker paused before next durability step.\n");
    for(;;) { thread_yield(); }
}
#endif
