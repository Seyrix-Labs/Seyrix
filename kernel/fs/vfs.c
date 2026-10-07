#include <seyrix/vfs.h>
#include <seyrix/abi.h>
#include <seyrix/panic.h>
#include <seyrix/fat32.h>
static const struct filesystem *root;
static const struct filesystem *bootstrap;
static bool mounting;
static unsigned int lookups;
static struct file files[VFS_FILES];
static struct { const char *name; const struct filesystem *fs; } drivers[4];
static bool same(const char *a,const char *b) { while (*a && *a==*b) { ++a; ++b; } return *a==*b; }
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
        ++lookups; r=bootstrap->lookup(canonical[i] ? canonical+i : "/",node); --lookups; return r;
    }
    if (!root) { return -SEYRIX_ERR_INVAL; }
    ++lookups; r=root->lookup(canonical,node); --lookups; return r;
}
int vfs_mount_block(const char *device,const char *path)
{
    if (!device || !*device) { return -SEYRIX_ERR_INVAL; }
    char canonical[VFS_PATH_MAX]; int r=vfs_normalize(path,canonical);
    if (r) { return r; }
    if (!same(canonical,"/")) { return -SEYRIX_ERR_INVAL; }
    if (mounting || lookups || vfs_open_count() || root!=bootstrap) { return -SEYRIX_ERR_BUSY; }
    struct block_device *d=0;
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { struct block_device *b=block_at(i); if (b && same(device,b->name)) { d=b; break; } }
    if (!d) { return -SEYRIX_ERR_NOENT; }
    mounting=true;
    const struct filesystem *fs=0; r=fat32_prepare(d,&fs); mounting=false;
    if (r) { return r; }
    r=vfs_register("fat32",fs); if (r) { fat32_release(); return r; }
    root=fs; return 0;
}
int vfs_unmount(void)
{
    if (mounting || lookups || vfs_open_count()) { return -SEYRIX_ERR_BUSY; }
    if (root==bootstrap) { return -SEYRIX_ERR_INVAL; }
    root=bootstrap; fat32_release(); return 0;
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
{
    int error = 0;
    if (error) { return error; }
    if (!root || !out) { return -SEYRIX_ERR_INVAL; }
    const struct vnode *node = 0;
    error = resolve(path, &node);
    if (error) { return error; }
    if (node->directory) { return -SEYRIX_ERR_ISDIR; }
    for (unsigned int i = 0; i < VFS_FILES; ++i) {
        if (!files[i].used) { files[i] = (struct file){.offset=0,.used=true,.owned=*node}; files[i].node=node->fs==bootstrap ? node : &files[i].owned; *out = &files[i]; return 0; }
    }
    return -SEYRIX_ERR_MFILE;
}
void vfs_close(struct file *f)
{
    uintptr_t address = (uintptr_t)f, base = (uintptr_t)files;
    if (address < base || address - base >= sizeof(files) || (address - base) % sizeof(*f) || !f->used) { kernel_panic("VFS close ownership"); }
    *f = (struct file){0};
}
int64_t vfs_read_at(struct file *f, uint64_t offset, void *buffer, size_t size)
{
    if (!f || !f->used || (!buffer && size)) { return -SEYRIX_ERR_INVAL; }
    if (f->node->directory) { return -SEYRIX_ERR_ISDIR; }
    return f->node->fs->read(f->node, offset, buffer, size);
}
int64_t vfs_seek(struct file *f, int64_t offset, unsigned int whence)
{
    if (!f || !f->used || whence > 2) { return -SEYRIX_ERR_INVAL; }
    uint64_t base = whence == 0 ? 0 : whence == 1 ? f->offset : f->node->size;
    uint64_t result;
    if (offset < 0) {
        uint64_t magnitude = (uint64_t)(-(offset + 1)) + 1;
        if (magnitude > base) { return -SEYRIX_ERR_INVAL; }
        result = base - magnitude;
    } else {
        if ((uint64_t)offset > INT64_MAX - base) { return -SEYRIX_ERR_OVERFLOW; }
        result = base + (uint64_t)offset;
    }
    if (result > f->node->size) { return -SEYRIX_ERR_INVAL; }
    f->offset = result; return (int64_t)result;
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
    error = resolve(path, &node);
    if (error) { return error; }
    if (!node->directory) { return -SEYRIX_ERR_NOTDIR; }
    for (unsigned int i = 0; i < VFS_FILES; ++i) {
        if (!files[i].used) { files[i] = (struct file){.used=true,.owned=*node}; files[i].node=node->fs==bootstrap ? node : &files[i].owned; *out = &files[i]; return 0; }
    }
    return -SEYRIX_ERR_MFILE;
}
int vfs_readdir(struct file *f, struct seyrix_dirent *entry)
{
    if (!f || !f->used) { return -SEYRIX_ERR_BADF; }
    if (!f->node->directory) { return -SEYRIX_ERR_NOTDIR; }
    if (!f->node->fs->readdir) { return -SEYRIX_ERR_NOSYS; }
    return f->node->fs->readdir(f->node,f->offset,entry);
}
