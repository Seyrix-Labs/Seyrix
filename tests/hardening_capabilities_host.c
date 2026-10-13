/* Execute production spawn and immutable initramfs grant decisions. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/fs/initramfs.c"
#include "../kernel/syscall/process_syscalls.c"
static const struct filesystem *mounted;
static struct process child;
static struct file opened;
static struct vnode forged;
static const struct filesystem readable={0};
static bool use_forged,host_if=true,load_ok=true,thread_ok=true;
static uint32_t published_caps;
static unsigned int closes,terminations;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"hardening_capabilities_host:%d\n",__LINE__); return 1; } } while(0)
irq_state arch_irq_save(void) {irq_state flags=host_if?512:0;host_if=false;return flags;}
void arch_irq_restore(irq_state flags) {host_if=(flags&512)!=0;}
int vfs_path(const char *path) {(void)path;return 0;}
int vfs_mount(const struct filesystem *fs) {mounted=fs;return 0;}
int vfs_open(const char *path,struct file **file)
{
    const struct vnode *node;
    int result=mounted->lookup(path,&node);if(result)return result;
    if(use_forged){forged=*node;forged.fs=&readable;node=&forged;}
    opened=(struct file){.node=node,.used=true};*file=&opened;return 0;
}
void vfs_close(struct file *file) {if(file!=&opened || !file->used)abort();file->used=false;++closes;}
bool usercopy_from(void *out,uint64_t address,size_t n) {memcpy(out,(void *)(uintptr_t)address,n);return true;}
bool usercopy_to(uint64_t address,const void *in,size_t n) {memcpy((void *)(uintptr_t)address,in,n);return true;}
struct process *process_create(void) {child=(struct process){.pid=23,.stdio=true};return &child;}
bool elf_load_file(struct process *p,struct file *f,uint64_t *entry) {(void)p;(void)f;*entry=USER_CODE;return load_ok;}
uint64_t thread_create_user_args(struct process *p,uint64_t entry,const struct process_args *args)
{if(host_if || entry!=USER_CODE || args->count)abort();published_caps=p->capabilities;return thread_ok?24:0;}
void process_terminate(struct process *p) {p->terminated=true;++terminations;}
void thread_reap(void) {}
void process_reap(void) {}
int64_t process_wait(uint64_t pid) {(void)pid;abort();}
struct file *fd_get(struct process *p,uint64_t fd) {(void)p;(void)fd;abort();}
int vfs_readdir(struct file *f,struct seyrix_dirent *d) {(void)f;(void)d;abort();}
int vfs_opendir(const char *p,struct file **f) {(void)p;(void)f;abort();}
bool ipc_owned(struct process *p,uint64_t handle) {(void)p;return handle==9;}
bool ipc_move(struct process *p,struct process *c,uint64_t handle) {(void)p;(void)c;return handle==9;}
int main(void)
{
    struct {struct header h;struct record r[3];unsigned char data[2];} image={0};
    image.h=(struct header){UINT32_C(0x31525853),3};
    const char *paths[]={"/bin","/bin/sxfstest","/bin/hello"};
    size_t offset=sizeof(image.h)+sizeof(image.r);
    for(unsigned int i=0;i<3;++i){strcpy(image.r[i].path,paths[i]);image.r[i].offset=offset;image.r[i].size=i?1:0;image.r[i].type=i?0:1;offset+=image.r[i].size;}
    CHECK(initramfs_mount(&image,offset));
    const struct vnode *trusted;CHECK(!mounted->lookup("/bin/sxfstest",&trusted));
#ifdef SEYRIX_PHASE8A
    CHECK(initramfs_fixture_admin(trusted));forged=*trusted;
    CHECK(!initramfs_fixture_admin(&forged) && !initramfs_fixture_admin(NULL));
#endif
    struct process parent={.pid=17,.stdio=true,.capabilities=PROCESS_CAP_ALL};
    struct syscall_frame f={.rax=SEYRIX_SYS_SPAWN,.rdi=(uintptr_t)"/bin/hello"};
    CHECK(native_syscall(&f,&parent)==23 && child.parent_pid==17 && published_caps==PROCESS_CAP_GRAPHICS && host_if);
    f.rax=SEYRIX_SYS_SPAWN_IPC;f.r10=9;
    CHECK(native_syscall(&f,&parent)==23 && published_caps==PROCESS_CAP_GRAPHICS);
    f.rax=SEYRIX_SYS_SPAWN;f.rdi=(uintptr_t)"/bin/sxfstest";
#ifdef SEYRIX_PHASE8A
    uint32_t expected=PROCESS_CAP_GRAPHICS|PROCESS_CAP_MOUNT|PROCESS_CAP_FS_ADMIN;
#else
    uint32_t expected=PROCESS_CAP_GRAPHICS;
#endif
    CHECK(native_syscall(&f,&parent)==23 && published_caps==expected);
    use_forged=true;CHECK(native_syscall(&f,&parent)==23 && published_caps==PROCESS_CAP_GRAPHICS);use_forged=false;
    parent.capabilities=0;parent.stdio=true;CHECK(native_syscall(&f,&parent)==23 && !published_caps);
    parent.stdio=false;parent.capabilities=PROCESS_CAP_ALL;CHECK(native_syscall(&f,&parent)==23 && published_caps==expected);
    load_ok=false;CHECK(native_syscall(&f,&parent)==-SEYRIX_ERR_NOEXEC && child.terminated && !opened.used && host_if);
    load_ok=true;thread_ok=false;CHECK(native_syscall(&f,&parent)==-SEYRIX_ERR_NOMEM && child.terminated && !opened.used && host_if);
    CHECK(closes==8 && terminations==2);
    puts("PASS: production spawn capability noninheritance, terminal independence, fixture identity and failure cleanup.");return 0;
}
