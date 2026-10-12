#include <seyrix/vfs.h>
#include <seyrix/abi.h>
#include <seyrix/panic.h>
#include <seyrix/fat32.h>
#include <seyrix/sync.h>
#ifdef SEYRIX_PHASE8A
#include <seyrix/sxfs_kernel.h>
#endif
static const struct filesystem *root;
static const struct filesystem *bootstrap;
static bool mounting;
static unsigned int lookups;
static struct file files[VFS_FILES];
static struct { const char *name; const struct filesystem *fs; } drivers[4];
static bool same(const char *a,const char *b) { while (*a && *a==*b) { ++a; ++b; } return *a==*b; }
/* Brief IRQ guards protect lifecycle counters; disk callbacks run outside the
 * guard through vfs_io. Mutations exclude lookups/readers and other mutations. */
static bool enter(bool control)
{
    irq_state f=arch_irq_save(); bool ok=!mounting && (!control || !lookups);
    if (ok) { if (control) { mounting=true; } else { ++lookups; } } arch_irq_restore(f); return ok;
}
static void leave(bool control)
{ irq_state f=arch_irq_save(); if (control) { mounting=false; } else { --lookups; } arch_irq_restore(f); }
int vfs_register(const char *name,const struct filesystem *fs)
{
    if (!name || !*name || !fs || !fs->lookup || !fs->read || !fs->readdir) { return -SEYRIX_ERR_INVAL; }
    for (unsigned int i=0;i<4;++i) { if (drivers[i].fs && same(name,drivers[i].name)) { return drivers[i].fs==fs ? 0 : -SEYRIX_ERR_BUSY; } }
    for (unsigned int i=0;i<4;++i) { if (!drivers[i].fs) { drivers[i].name=name; drivers[i].fs=fs; return 0; } }
    return -SEYRIX_ERR_NOMEM;
}
const struct filesystem *vfs_root(void) { return root; }
int vfs_normalize(const char *p,char out[VFS_PATH_MAX])
{
    if (!p || *p!='/') { return -SEYRIX_ERR_INVAL; }
    unsigned int length=0;
    while (length<VFS_PATH_MAX && p[length]) { ++length; }
    if (length==VFS_PATH_MAX) { return -SEYRIX_ERR_NAMETOOLONG; }
    unsigned int used=1,floor=1; out[0]='/'; out[1]=0;
    for (unsigned int i=1;i<length;) {
        if (p[i]=='/') { ++i; continue; }
        unsigned int start=i;
        while (i<length && p[i]!='/') {
            unsigned char c=(unsigned char)p[i++];
            if (c<32 || c>126 || c=='\\' || c==':') { return -SEYRIX_ERR_INVAL; }
        }
        unsigned int n=i-start;
        if (n==1 && p[start]=='.') { continue; }
        if (n==2 && p[start]=='.' && p[start+1]=='.') {
            while (used>floor && out[used-1]!='/') { --used; }
            if (used>floor) { --used; } out[used]=0; continue;
        }
        if (used>1) { out[used++]='/'; }
        if (n>=VFS_PATH_MAX-used) { return -SEYRIX_ERR_NAMETOOLONG; }
        for (unsigned int j=0;j<n;++j) { out[used++]=p[start+j]; } out[used]=0;
        if (same(out,"/initramfs")) { floor=used; }
    }
    return 0;
}
static int resolve(const char *path,const struct vnode **node)
{
    char canonical[VFS_PATH_MAX]; int r=vfs_normalize(path,canonical);
    if (r) { return r; }
    /* An explicit immutable namespace keeps boot programs reachable. */
    const char prefix[]="/initramfs"; unsigned int i=0;
    while (prefix[i] && canonical[i]==prefix[i]) { ++i; }
    if (!prefix[i] && (!canonical[i] || canonical[i]=='/')) {
        if (!bootstrap) { return -SEYRIX_ERR_NOENT; }
        return bootstrap->lookup(canonical[i] ? canonical+i : "/",node);
    }
    if (!root) { return -SEYRIX_ERR_INVAL; }
    return root->lookup(canonical,node);
}
int vfs_mount_block(const char *device,const char *path)
{
    if (!device || !*device) { return -SEYRIX_ERR_INVAL; }
    char canonical[VFS_PATH_MAX]; int r=vfs_normalize(path,canonical);
    if (r) { return r; }
    if (!same(canonical,"/")) { return -SEYRIX_ERR_INVAL; }
    if (!enter(true)) { return -SEYRIX_ERR_BUSY; }
    if (vfs_open_count() || root!=bootstrap) { leave(true); return -SEYRIX_ERR_BUSY; }
    struct block_device *d=0;
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { struct block_device *b=block_at(i); if (b && same(device,b->name)) { d=b; break; } }
    if (!d) { leave(true); return -SEYRIX_ERR_NOENT; }
    const struct filesystem *fs=0; r=fat32_prepare(d,&fs);
    if (!r) { r=vfs_register("fat32",fs); if (r) { fat32_release(); } else { root=fs; } }
    leave(true); return r;
}
int vfs_unmount(void)
{
    if (!enter(true)) { return -SEYRIX_ERR_BUSY; }
    int r=0;
    if (vfs_open_count()) { r=-SEYRIX_ERR_BUSY; }
    else if (root==bootstrap) { r=-SEYRIX_ERR_INVAL; }
    else {
        if (root->release) { r=root->release(); } else { fat32_release(); }
        if (!r) { root=bootstrap; }
    }
    leave(true); return r;
}
int vfs_path(const char *p)
{
    if (!p || p[0] != '/') { return -SEYRIX_ERR_INVAL; }
    unsigned int start = 1;
    for (unsigned int i = 1; i < VFS_PATH_MAX; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (!c || c == '/') {
            unsigned int n = i - start;
            if ((!n && (i != 1 || c)) || (n == 1 && p[start] == '.') ||
                (n == 2 && p[start] == '.' && p[start + 1] == '.')) { return -SEYRIX_ERR_INVAL; }
            if (!c) { return 0; }
            start = i + 1;
        } else if (c < 33 || c > 126 || c == '\\') { return -SEYRIX_ERR_INVAL; }
    }
    return -SEYRIX_ERR_NAMETOOLONG;
}
int vfs_mount(const struct filesystem *fs)
{
    if (root || !fs || !fs->lookup || !fs->read) { return -SEYRIX_ERR_INVAL; }
    int r=vfs_register("initramfs",fs); if (r) { return r; }
    root = fs; bootstrap=fs; return 0;
}
int vfs_open(const char *path, struct file **out)
{ return vfs_open_mode(path,out,false); }
int vfs_open_mode(const char *path,struct file **out,bool writable)
{
    int error = 0;
    if (error) { return error; }
    if (!root || !out) { return -SEYRIX_ERR_INVAL; }
    if (!enter(false)) { return -SEYRIX_ERR_BUSY; }
    const struct vnode *node = 0;
    error = resolve(path, &node);
    if (error) { leave(false); return error; }
    if (node->directory) { leave(false); return -SEYRIX_ERR_ISDIR; }
    if (writable && !node->fs->write) { leave(false); return -SEYRIX_ERR_ROFS; }
    for (unsigned int i = 0; i < VFS_FILES; ++i) {
            if (!files[i].used) { files[i] = (struct file){.offset=0,.used=true,.owned=*node,.writable=writable}; files[i].node=node->fs==bootstrap ? node : &files[i].owned; *out = &files[i]; leave(false); return 0; }
    }
    leave(false); return -SEYRIX_ERR_MFILE;
}
static bool pin(struct file *f)
{
    uintptr_t a=(uintptr_t)f,b=(uintptr_t)files;
    irq_state flags=arch_irq_save();
    bool ok=a>=b && a-b<sizeof(files) && (a-b)%sizeof(*f)==0 && f->used && !f->closing && f->operations!=UINT32_MAX;
    if(ok) { ++f->operations; } arch_irq_restore(flags); return ok;
}
static void unpin(struct file *f)
{
    irq_state flags=arch_irq_save();
    if(!f->operations) { kernel_panic("VFS operation ownership"); }
    --f->operations; if(f->closing && !f->operations) { *f=(struct file){0}; } arch_irq_restore(flags);
}
void vfs_close(struct file *f)
{
    uintptr_t a=(uintptr_t)f,b=(uintptr_t)files; irq_state flags=arch_irq_save();
    if(a<b || a-b>=sizeof(files) || (a-b)%sizeof(*f) || !f->used || f->closing) { kernel_panic("VFS close ownership"); }
    f->closing=true; if(!f->operations) { *f=(struct file){0}; } arch_irq_restore(flags);
}
int64_t vfs_read_at(struct file *f,uint64_t offset,void *buffer,size_t size)
{
    if((!buffer && size) || !pin(f)) { return -SEYRIX_ERR_INVAL; }
    int64_t r;
    if(f->node->directory) { r=-SEYRIX_ERR_ISDIR; }
    else if(!enter(false)) { r=-SEYRIX_ERR_BUSY; }
    else {
        int e=f->node->fs->refresh ? f->node->fs->refresh(&f->owned) : 0;
        r=e ? e : f->node->fs->read(f->node,offset,buffer,size); unpin(f); leave(false); return r;
    }
    unpin(f); return r;
}
int64_t vfs_seek(struct file *f,int64_t offset,unsigned int whence)
{
    if(whence>2 || !pin(f)) { return -SEYRIX_ERR_INVAL; }
    if(!enter(false)) { unpin(f); return -SEYRIX_ERR_BUSY; }
    int64_t result=0; int error=f->node->fs->refresh ? f->node->fs->refresh(&f->owned) : 0;
    uint64_t base=whence==0 ? 0 : whence==1 ? f->offset : f->node->size,value=0;
    if(error) { result=error; }
    else if(offset<0) {
        uint64_t magnitude=(uint64_t)(-(offset+1))+1;
        if(magnitude>base) { result=-SEYRIX_ERR_INVAL; } else { value=base-magnitude; }
    } else if(base>INT64_MAX || (uint64_t)offset>INT64_MAX-base) { result=-SEYRIX_ERR_OVERFLOW; }
    else { value=base+(uint64_t)offset; }
    if(!result) {
        if(value>f->node->size) { result=-SEYRIX_ERR_INVAL; }
        else { f->offset=value; result=(int64_t)value; }
    }
    unpin(f); leave(false); return result;
}
unsigned int vfs_open_count(void)
{
    unsigned int count = 0;
    for (unsigned int i = 0; i < VFS_FILES; ++i) { count += files[i].used; }
    return count;
}
int vfs_opendir(const char *path, struct file **out)
{
    int error = 0; const struct vnode *node = 0;
    if (error) { return error; }
    if (!root || !out) { return -SEYRIX_ERR_INVAL; }
    if (!enter(false)) { return -SEYRIX_ERR_BUSY; }
    error = resolve(path, &node);
    if (error) { leave(false); return error; }
    if (!node->directory) { leave(false); return -SEYRIX_ERR_NOTDIR; }
    for (unsigned int i = 0; i < VFS_FILES; ++i) {
            if (!files[i].used) { files[i] = (struct file){.used=true,.owned=*node}; files[i].node=node->fs==bootstrap ? node : &files[i].owned; *out = &files[i]; leave(false); return 0; }
    }
    leave(false); return -SEYRIX_ERR_MFILE;
}
int vfs_readdir(struct file *f,struct seyrix_dirent *entry)
{
    if(!entry || !pin(f)) { return -SEYRIX_ERR_BADF; }
    int r;
    if(!f->node->directory) { r=-SEYRIX_ERR_NOTDIR; }
    else if(!f->node->fs->readdir) { r=-SEYRIX_ERR_NOSYS; }
    else if(!enter(false)) { r=-SEYRIX_ERR_BUSY; }
    else {
        r=f->node->fs->refresh ? f->node->fs->refresh(&f->owned) : 0;
        if(!r) { r=f->node->fs->readdir(f->node,f->offset,entry); }
        unpin(f); leave(false); return r;
    }
    unpin(f); return r;
}
static void refresh_handles(void)
{
    for (unsigned int i=0;i<VFS_FILES;++i) {
        struct file *f=&files[i]; if (f->used && f->node->fs->refresh) { (void)f->node->fs->refresh(&f->owned); }
    }
}
int64_t vfs_write_at(struct file *f,uint64_t offset,const void *buffer,size_t size)
{
    if((!buffer && size) || !pin(f)) { return -SEYRIX_ERR_BADF; }
    if(!f->writable || !f->node->fs->write) { unpin(f); return -SEYRIX_ERR_ROFS; }
    if(!enter(true)) { unpin(f); return -SEYRIX_ERR_BUSY; }
    int64_t r=f->node->fs->write(f->node,offset,buffer,size);
    if(r>=0) { refresh_handles(); } unpin(f); leave(true); return r;
}
int vfs_change_path(const char *path,enum vfs_change op,uint64_t size)
{
    char canonical[VFS_PATH_MAX]; int r=vfs_normalize(path,canonical); if (r) { return r; }
    const char prefix[]="/initramfs"; unsigned int i=0;
    while (prefix[i] && canonical[i]==prefix[i]) { ++i; }
    if (!prefix[i] && (!canonical[i] || canonical[i]=='/')) { return -SEYRIX_ERR_ROFS; }
    if (!root || !root->change) { return -SEYRIX_ERR_ROFS; }
    if (op<VFS_CREATE || op>VFS_TRUNCATE) { return -SEYRIX_ERR_INVAL; }
    if (!enter(true)) { return -SEYRIX_ERR_BUSY; }
    if (op==VFS_REMOVE) {
        const struct vnode *node=0; r=resolve(canonical,&node);
        if (!r) {
            for (unsigned int j=0;j<VFS_FILES;++j) {
                if (files[j].used && files[j].node->fs==node->fs && files[j].node->data==node->data) { r=-SEYRIX_ERR_BUSY; break; }
            }
        }
    }
    if (!r) { r=root->change(canonical,op,size); }
    if (!r) { refresh_handles(); } leave(true); return r;
}
int vfs_sync(void)
{
    if (!enter(true)) { return -SEYRIX_ERR_BUSY; }
    int r=root && root->sync ? root->sync() : 0; leave(true); return r;
}
bool vfs_power_begin(void) { return enter(true); }
void vfs_power_end(void) { leave(true); }
int vfs_test_volume(const char *name,bool format)
{
#ifdef SEYRIX_PHASE8A
    if (!name || !*name) { return -SEYRIX_ERR_INVAL; }
    if (!enter(true)) { return -SEYRIX_ERR_BUSY; }
    int r=-SEYRIX_ERR_NOENT;
    if (root!=bootstrap || vfs_open_count()) { r=-SEYRIX_ERR_BUSY; }
    else {
        for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
            struct block_device *d=block_at(i); if (!d || !same(name,d->name)) { continue; }
            const struct filesystem *fs=0; r=sxfs_prepare(d,format,&fs);
            if (!r && !format) { root=fs; } break;
        }
    }
    leave(true); return r;
#else
    (void)name; (void)format; return -SEYRIX_ERR_ROFS;
#endif
}
