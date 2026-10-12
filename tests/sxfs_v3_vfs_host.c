#include <seyrix/sxfs_kernel.h>
#include <seyrix/sync.h>
#include <seyrix/memory.h>
#include <seyrix/abi.h>
#include <seyrix/snapshotfs.h>
static bool enabled=true,reenter,fail_reads,close_read,close_write;
static unsigned int interleave_error;
static unsigned int writes,flushes,protected_writes;
static unsigned char disk[SX_SECTORS*512];
static struct block_device *target;
static struct file *first,*second;
irq_state arch_irq_save(void) { irq_state f=enabled ? 512 : 0; enabled=false; return f; }
void arch_irq_restore(irq_state f) { enabled=(f&512)!=0; }
bool arch_irq_enabled(void) { return enabled; }
_Noreturn void kernel_panic(const char *s) { (void)s; __builtin_trap(); }
void log_text(const char *s) { (void)s; }
int64_t vfs_io(int64_t (*op)(void *),void *a) {
    if(close_read) {
        close_read=false; vfs_close(second);
        if(!second->used || !second->closing || !second->operations || vfs_unmount()!=-SEYRIX_ERR_BUSY || vfs_power_begin() || vfs_change_path("/file",VFS_TRUNCATE,1)!=-SEYRIX_ERR_BUSY) { interleave_error=1; }
    }
    return !enabled ? -SEYRIX_ERR_INVAL : op(a);
}
bool virtio_block_sxfs_identity(struct block_device *d)
{ return d==target && d->driver==BLOCK_DRIVER_VIRTIO && d->blocks==SX_SECTORS && d->sector_size==512; }
static enum block_result read_disk(void *c,uint64_t l,uint32_t n,void *b,size_t z)
{ (void)c; if (fail_reads) { return BLOCK_IO; } if (!enabled || z!=n*512u || l>SX_SECTORS || n>SX_SECTORS-l) { return BLOCK_INVALID; } if(close_read) {
    close_read=false; vfs_close(second);
    if(!second->used || !second->closing || !second->operations || vfs_unmount()!=-SEYRIX_ERR_BUSY || vfs_power_begin() || vfs_change_path("/file",VFS_TRUNCATE,1)!=-SEYRIX_ERR_BUSY) { interleave_error=1; }
} memcpy(b,disk+l*512,z); return BLOCK_OK; }
static enum block_result write_disk(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{
    (void)c; ++writes;
    if (!enabled || z!=n*512u || l>SX_SECTORS || n>SX_SECTORS-l) { return BLOCK_INVALID; }
    if (reenter) {
        struct file *f=0;
        if (vfs_open("/file",&f)!=-SEYRIX_ERR_BUSY || vfs_unmount()!=-SEYRIX_ERR_BUSY ||
            vfs_change_path("/other",VFS_CREATE,0)!=-SEYRIX_ERR_BUSY || vfs_power_begin()) { return BLOCK_IO; }
    }
    if(close_write) {
        close_write=false; vfs_close(first);
        if(!first->used || !first->closing || !first->operations || vfs_unmount()!=-SEYRIX_ERR_BUSY || vfs_seek(second,0,0)!=-SEYRIX_ERR_BUSY) { interleave_error=2; }
    }
    memcpy(disk+l*512,b,z); return BLOCK_OK;
}
static enum block_result flush_disk(void *c) { (void)c; ++flushes; return enabled ? BLOCK_OK : BLOCK_INVALID; }
static enum block_result protected_write(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{ (void)c;(void)l;(void)n;(void)b;(void)z;++protected_writes;return BLOCK_OK; }
static int root_lookup(const char *,const struct vnode **);
static int64_t root_read(const struct vnode *n,uint64_t o,void *b,size_t z) { (void)n;(void)o;(void)b;(void)z;return 0; }
static int root_enum(const struct vnode *n,uint64_t o,struct seyrix_dirent *e) { (void)n;(void)o;(void)e;return 0; }
static const struct filesystem rootfs={.lookup=root_lookup,.read=root_read,.readdir=root_enum};
static const struct vnode root={&rootfs,0,0,true};
static int root_lookup(const char *p,const struct vnode **out) { if (p[0]=='/' && !p[1]) { *out=&root;return 0; }return -SEYRIX_ERR_NOENT; }
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
__declspec(dllexport) int sxfs_vfs_contract(unsigned int mode,unsigned int event,unsigned int kind)
{
    CHECK(!vfs_mount(&rootfs));
    CHECK(!block_partition((struct block_device *)(uintptr_t)1,"invalid",0,1));
    target=block_register("virtio0",512,SX_SECTORS,read_disk,0); CHECK(target);
    CHECK(block_set_writable(target,write_disk,flush_disk));
    CHECK(block_set_durability(target,BLOCK_DRIVER_VIRTIO,BLOCK_DURABILITY_FLUSH,BLOCK_OP_VIRTIO_FLUSH));
    if (mode==1) {
        target->blocks=SX_SECTORS+1; CHECK(vfs_test_volume("virtio0",true)==-SEYRIX_ERR_ROFS && !writes && !flushes); return 0;
    }
    struct block_device *physical=block_register("physical",512,SX_SECTORS,read_disk,0); CHECK(physical);
    CHECK(block_set_writable(physical,protected_write,flush_disk));
    CHECK(block_set_durability(physical,BLOCK_DRIVER_AHCI,BLOCK_DURABILITY_FLUSH,BLOCK_OP_ATA_FLUSH_EXT));
    CHECK(vfs_test_volume("physical",true)==-SEYRIX_ERR_ROFS);
    CHECK(block_write(physical,0,1,disk,512)==BLOCK_UNSUPPORTED && !protected_writes);
    CHECK(!block_writer_claim(physical,&rootfs));
    CHECK(block_retain(target)); CHECK(vfs_test_volume("virtio0",true)==-SEYRIX_ERR_BUSY); block_release(target);
    struct block_device *alias=block_partition(target,"alias",0,SX_SECTORS); CHECK(alias);
    CHECK(vfs_test_volume("virtio0",true)==-SEYRIX_ERR_BUSY); CHECK(block_unregister(alias));
    CHECK(block_writer_claim(target,&rootfs));
    CHECK(!block_writer_claim(target,&root)); CHECK(vfs_test_volume("virtio0",true)==-SEYRIX_ERR_BUSY);
    CHECK(block_writer_release(target,&rootfs)); CHECK(!writes && !flushes);
    CHECK(!vfs_test_volume("virtio0",true)); CHECK(!target->references);
    if (mode==3 || mode==4) {
        if (mode==3) { fail_reads=true; } else { disk[0]^=1;
#ifdef SEYRIX_PHASE8C
            disk[512]^=1;
#endif
        }
        CHECK(vfs_test_volume("virtio0",false)==-SEYRIX_ERR_IO);
        CHECK(target->references==(mode==3 ? 1u : 0u));
        CHECK(sxfs_power_ready()==(mode==4)); return 0;
    }
    CHECK(!vfs_test_volume("virtio0",false)); CHECK(target->references==1);
    CHECK(!block_unregister(target)); CHECK(!block_partition(target,"alias",0,SX_SECTORS));
    CHECK(!sxfs_power_ready()); CHECK(vfs_test_volume("virtio0",false)==-SEYRIX_ERR_BUSY);
    CHECK(!vfs_change_path("/file",VFS_CREATE,0));
    CHECK(!vfs_open_mode("/file",&first,true)); CHECK(!vfs_open("/file",&second));
    if (mode==2) {
        sxfs_inject(event,kind); CHECK(vfs_write_at(first,0,"new",3)==-SEYRIX_ERR_IO);
        CHECK(sxfs_events()==event); CHECK(vfs_sync()==-SEYRIX_ERR_IO);
        unsigned char bytes[4]; CHECK(vfs_read_at(second,0,bytes,sizeof(bytes))==-SEYRIX_ERR_IO);
        CHECK(vfs_write_at(first,0,"retry",5)==-SEYRIX_ERR_IO && sxfs_events()==event);
        vfs_close(first); vfs_close(second); CHECK(vfs_unmount()==-SEYRIX_ERR_IO);
        CHECK(target->references==1 && !sxfs_power_ready()); return 0;
    }
    reenter=true; CHECK(vfs_write_at(first,0,"content",7)==7); reenter=false;
    CHECK(vfs_seek(second,0,2)==7 && second->node->size==7);
    CHECK(vfs_unmount()==-SEYRIX_ERR_BUSY); CHECK(vfs_change_path("/file",VFS_REMOVE,0)==-SEYRIX_ERR_BUSY);
    CHECK(!vfs_change_path("/file",VFS_TRUNCATE,3)); CHECK(vfs_seek(second,0,2)==3);
    CHECK(vfs_write_at(second,0,"bad",3)==-SEYRIX_ERR_ROFS);
    unsigned char buffer[512]; CHECK(vfs_read_at(second,0,buffer,sizeof(buffer))==3 && !memcmp(buffer,"con",3));
    struct vnode stale=*first->node;
    if(mode==5) {
        close_read=true; CHECK(vfs_read_at(second,0,buffer,3)==3); CHECK(!interleave_error && !second->used);
        CHECK(!vfs_open("/file",&second));
        close_write=true; CHECK(vfs_write_at(first,2,"X",1)==1); CHECK(!interleave_error && !first->used);
        vfs_close(second); CHECK(!vfs_unmount()); return 0;
    }
    vfs_close(first); vfs_close(second);
    CHECK(vfs_read_at(first,0,buffer,3)==-SEYRIX_ERR_INVAL);
    CHECK(!vfs_change_path("/file",VFS_REMOVE,0)); CHECK(!vfs_change_path("/file",VFS_CREATE,0));
    CHECK(stale.fs->read(&stale,0,buffer,3)==-SEYRIX_ERR_BADF);
    CHECK(!vfs_change_path("/dir",VFS_MKDIR,0)); CHECK(!vfs_change_path("/dir/child",VFS_CREATE,0));
    CHECK(vfs_change_path("/dir",VFS_REMOVE,0)==-SEYRIX_ERR_BUSY);
    CHECK(!vfs_opendir("/dir",&first)); struct seyrix_dirent item;
    CHECK(vfs_readdir(first,&item)==1 && !memcmp(item.name,"child",6));
    CHECK(vfs_change_path("/dir",VFS_REMOVE,0)==-SEYRIX_ERR_BUSY); vfs_close(first);
    CHECK(!vfs_open_mode("/file",&first,true)); memset(buffer,0x5a,sizeof(buffer));
    CHECK(vfs_write_at(first,0,buffer,512)==512);
#ifdef SEYRIX_PHASE8C
    CHECK(vfs_write_at(first,1,buffer,512)==512);
    CHECK(!vfs_change_path("/file",VFS_TRUNCATE,67108864));
    CHECK(vfs_write_at(first,67108864,buffer,1)==-SEYRIX_ERR_NOSPC);
    CHECK(!vfs_change_path("/file",VFS_TRUNCATE,512));
#else
    CHECK(vfs_write_at(first,1,buffer,512)==-SEYRIX_ERR_NOSPC);
#endif
    vfs_close(first);
    for (unsigned int i=0;i<SX_NODES-4;++i) { char name[]="/n0000"; name[2]=(char)('0'+i/1000); name[3]=(char)('0'+(i/100)%10); name[4]=(char)('0'+(i/10)%10); name[5]=(char)('0'+i%10); CHECK(!vfs_change_path(name,VFS_CREATE,0)); }
    CHECK(vfs_change_path("/full",VFS_CREATE,0)==-SEYRIX_ERR_NOSPC);
#ifdef SEYRIX_PHASE8C
    /* Ensure both parent indices and vnode tokens retain bits above bit 7. */
    CHECK(!vfs_change_path("/n8187",VFS_REMOVE,0));
    CHECK(!vfs_change_path("/high",VFS_MKDIR,0));
    CHECK(!vfs_change_path("/n8186",VFS_REMOVE,0));
    CHECK(!vfs_change_path("/high/child",VFS_CREATE,0));
    CHECK(!vfs_opendir("/high",&first));
    CHECK(vfs_readdir(first,&item)==1 && !memcmp(item.name,"child",6)); vfs_close(first);
#endif
    CHECK(vfs_change_path("/initramfs/foo",VFS_CREATE,0)==-SEYRIX_ERR_ROFS);
    CHECK(!vfs_sync()); CHECK(!vfs_unmount()); CHECK(!target->references && sxfs_power_ready());
    CHECK(vfs_power_begin()); CHECK(vfs_test_volume("virtio0",false)==-SEYRIX_ERR_BUSY); vfs_power_end();
    for (unsigned int i=0;i<3;++i) {
        CHECK(!vfs_test_volume("virtio0",false)); CHECK(!vfs_open("/file",&first));
        CHECK(vfs_read_at(first,0,buffer,512)==512 && buffer[511]==0x5a); vfs_close(first); CHECK(!vfs_unmount());
    }
    CHECK(!protected_writes && !target->references); return 0;
}
