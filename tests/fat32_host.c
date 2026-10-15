#include <seyrix/fat32.h>
#include <seyrix/memory.h>
#include <seyrix/sync.h>
/* Single-threaded native fixture: no interrupt delivery occurs. */
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state state) { (void)state; }
#define EXPORT __declspec(dllexport)
static const unsigned char *disk;
static uint64_t bytes,reads,escapes;
static struct block_device *device;
static struct file *handles[VFS_FILES];
static bool fail_reads;
_Noreturn void kernel_panic(const char *s) { (void)s; __builtin_trap(); }
int64_t vfs_io(int64_t (*operation)(void *),void *argument) { return operation(argument); }
static enum block_result read_disk(void *ctx,uint64_t lba,uint32_t count,void *buffer,size_t size)
{
    (void)ctx; ++reads;
    if (fail_reads) { return BLOCK_IO; }
    if (count!=1 || lba>=bytes/device->sector_size || size>bytes-lba*device->sector_size) { ++escapes; return BLOCK_RANGE; }
    memcpy(buffer,disk+lba*device->sector_size,size); return BLOCK_OK;
}
static int lookup(const char *p,const struct vnode **out);
static int64_t read_empty(const struct vnode *n,uint64_t at,void *b,size_t s) { (void)n; (void)at; (void)b; (void)s; return 0; }
static int enum_empty(const struct vnode *n,uint64_t at,struct seyrix_dirent *e) { (void)n; (void)at; (void)e; return 0; }
static const struct filesystem bootstrap={.lookup=lookup,.read=read_empty,.readdir=enum_empty};
static const struct vnode root={&bootstrap,0,0,true};
static int lookup(const char *p,const struct vnode **out) { if (p[0]=='/' && !p[1]) { *out=&root; return 0; } return -SEYRIX_ERR_NOENT; }
EXPORT int fs_attach(const void *data,uint64_t length,uint32_t sector_size)
{
    static bool initialized;
    if (!initialized) { if (vfs_mount(&bootstrap)) { return -100; } initialized=true; }
    disk=data; bytes=length; reads=escapes=0; fail_reads=false;
    device=block_register("disk",sector_size,length/sector_size,read_disk,0);
    return device ? vfs_mount_block("disk","/") : -101;
}
EXPORT int fs_open(const char *path,int directory)
{
    for (unsigned int i=0;i<VFS_FILES;++i) {
        if (!handles[i]) { int r=directory ? vfs_opendir(path,&handles[i]) : vfs_open(path,&handles[i]); return r ? r : (int)i; }
    }
    struct file *f=0; return vfs_open(path,&f);
}
EXPORT int64_t fs_read(unsigned int fd,uint64_t at,void *buffer,size_t length) { return fd<VFS_FILES ? vfs_read_at(handles[fd],at,buffer,length) : -SEYRIX_ERR_BADF; }
EXPORT int64_t fs_seek(unsigned int fd,int64_t at,unsigned int whence) { return fd<VFS_FILES ? vfs_seek(handles[fd],at,whence) : -SEYRIX_ERR_BADF; }
EXPORT int fs_enum(unsigned int fd,uint64_t at,struct seyrix_dirent *out) { if (fd>=VFS_FILES || !handles[fd]) { return -SEYRIX_ERR_BADF; } handles[fd]->offset=at; return vfs_readdir(handles[fd],out); }
EXPORT int fs_close(unsigned int fd) { if (fd>=VFS_FILES || !handles[fd]) { return -1; } vfs_close(handles[fd]); handles[fd]=0; return 0; }
/* The host harness calls the kernel VFS API directly, representing an
 * authorized kernel context that has already passed the syscall capability
 * gate. This keeps the BUSY assertion independent of process permissions. */
EXPORT int fs_vfs_unmount(void) { return vfs_unmount(); }
EXPORT int fs_pinned(void) { return !block_unregister(device); }
EXPORT void fs_fail_reads(int fail) { fail_reads=fail!=0; }
EXPORT uint64_t fs_reads(void) { return reads; }
EXPORT uint64_t fs_escapes(void) { return escapes; }
EXPORT int fs_detach(void)
{
    for (unsigned int i=0;i<VFS_FILES;++i) { if (handles[i]) { vfs_close(handles[i]); handles[i]=0; } }
    if (vfs_root()!=&bootstrap && vfs_unmount()) { return -1; }
    return vfs_open_count() || device->references || !block_unregister(device) ? -2 : 0;
}
