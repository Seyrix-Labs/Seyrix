/* Production ELF loader with bounded host PMM/VMM/VFS seams. QEMU supplies
 * hardware/lifecycle proof; this harness tests parser and rollback decisions. */
#include <seyrix/process.h>
#include <seyrix/vfs.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/boot.h>
#include <seyrix/elf.h>
#include <seyrix/sync.h>
static bool host_if=true;
irq_state arch_irq_save(void) { irq_state f=host_if ? 512 : 0; host_if=false; return f; }
void arch_irq_restore(irq_state f) { host_if=(f&512)!=0; }
static unsigned char frames[65][4096];
static bool allocated[65];
static uint64_t addresses[65];
static bool writable[65], executable[65];
static struct process child;
struct boot_info boot_info;
static unsigned int budget, reads, short_read;
static const unsigned char *file_data;
static size_t file_size;
_Noreturn void kernel_panic(const char *s) { (void)s; __builtin_trap(); }
void log_text(const char *s) { (void)s; }
uint64_t pmm_free_count(void) { uint64_t n=0; for(unsigned int i=1;i<=64;++i) { n+=!allocated[i]; } return n; }
uint64_t pmm_alloc_page(void)
{
    if (!budget) { return 0; } --budget;
    for(unsigned int i=1;i<=64;++i) { if(!allocated[i]) { allocated[i]=true; return i*4096; } } return 0;
}
bool pmm_free_page(uint64_t p) { unsigned int i=(unsigned int)(p/4096); if(!i||i>64||!allocated[i]) { return false; } allocated[i]=false; return true; }
bool vmm_user_map(uint64_t s,uint64_t va,uint64_t pa,bool w,bool x)
{
    (void)s; if(host_if) { __builtin_trap(); }
    for(unsigned int i=1;i<=64;++i) { if(addresses[i]==va) { return false; } }
    unsigned int i=(unsigned int)(pa/4096); addresses[i]=va; writable[i]=w; executable[i]=x; return true;
}
bool vmm_user_query(uint64_t s,uint64_t va,struct page_mapping *m)
{
    (void)s; va&=~UINT64_C(4095);
    for(unsigned int i=1;i<=64;++i) { if(addresses[i]==va) { *m=(struct page_mapping){i*4096,writable[i],executable[i],true}; return true; } } return false;
}
bool vmm_user_unmap(uint64_t s,uint64_t va)
{ (void)s; if(host_if) { __builtin_trap(); } for(unsigned int i=1;i<=64;++i) { if(addresses[i]==va) { addresses[i]=0; return true; } } return false; }
struct process *process_create(void) { child=(struct process){.pid=1,.cr3=1}; return &child; }
void process_terminate(struct process *p) { p->terminated=true; }
void process_reap(void) { irq_state f=arch_irq_save(); while(child.mappings) { struct owned_mapping m=child.owned[--child.mappings]; (void)vmm_user_unmap(1,m.address); (void)pmm_free_page(m.physical); } arch_irq_restore(f); }
int64_t vfs_read_at(struct file *f,uint64_t off,void *out,size_t n)
{
    (void)f; ++reads; if(reads==short_read) { return -SEYRIX_ERR_IO; }
    if(off>file_size||n>file_size-off) { return 0; }
    for(size_t i=0;i<n;++i) { ((unsigned char *)out)[i]=file_data[off+i]; } return (int64_t)n;
}
__declspec(dllexport) int elf_host_load(const void *data,size_t size,unsigned int allowed,unsigned int fail_read,int file)
{
    process_reap();
    for(unsigned int i=0;i<65;++i) { allocated[i]=false; addresses[i]=0; }
    boot_info.hhdm=(uint64_t)(uintptr_t)frames; budget=allowed; reads=0; short_read=fail_read;
    file_data=data; file_size=size; (void)process_create(); uint64_t entry=0;
    struct vnode node={.size=size}; struct file f={.node=&node,.used=true};
    bool ok=file ? elf_load_file(&child,&f,&entry) : elf_load(&child,data,size,&entry);
    if(!ok && (child.mappings || pmm_free_count()!=64)) { return -1; }
    return ok ? 1 : 0;
}
__declspec(dllexport) int elf_host_byte(uint64_t va)
{ struct page_mapping m; if(!vmm_user_query(1,va,&m)) { return -1; } return frames[m.physical/4096][va&4095]; }
__declspec(dllexport) int elf_host_permissions(uint64_t va)
{ struct page_mapping m; if(!vmm_user_query(1,va,&m)) { return -1; } return (m.writable?2:0)|(m.executable?1:0); }
__declspec(dllexport) int elf_host_recovery(void) { process_reap(); return pmm_free_count()==64; }
__declspec(dllexport) int startup_host_test(void)
{
    boot_info.hhdm=(uint64_t)(uintptr_t)frames;
    process_reap(); (void)process_create(); budget=64;
    irq_state flags=arch_irq_save();
    bool mapped=pmm_alloc_page() && vmm_user_map(1,USER_STACK+4096,4096,true,false);
    arch_irq_restore(flags);
    if (!mapped) { return 1; }
    child.owned[child.mappings++]=(struct owned_mapping){USER_STACK+4096,4096};
    struct process_args args={0}; uint64_t top=USER_STACK+8192-8;
    args.count=SEYRIX_ARG_MAX+1;
    if(process_startup(&child,&top,&args)) { return 2; }
    args.count=1; args.bytes=SEYRIX_ARG_BYTES+1;
    if(process_startup(&child,&top,&args)) { return 3; }
    args.bytes=1; args.offset[0]=1;
    if(process_startup(&child,&top,&args)) { return 4; }
    args.offset[0]=0; args.text[0]='x';
    if(process_startup(&child,&top,&args)) { return 5; }
    args.count=SEYRIX_ARG_MAX; args.bytes=SEYRIX_ARG_BYTES;
    for(unsigned int i=0;i<SEYRIX_ARG_BYTES;++i) { args.text[i]='x'; }
    args.text[SEYRIX_ARG_BYTES-1]=0;
    for(unsigned int i=0;i<SEYRIX_ARG_MAX;++i) { args.offset[i]=i; }
    if(!process_startup(&child,&top,&args) || (top&15) || top<USER_STACK+4096) { return 6; }
    uint64_t *words=(uint64_t *)(frames[1]+(top&4095));
    if(words[0]!=SEYRIX_ARG_MAX || words[SEYRIX_ARG_MAX+1]) { return 7; }
    for(unsigned int i=0;i<SEYRIX_ARG_MAX;++i) {
        if(words[i+1]!=USER_STACK+8192-SEYRIX_ARG_BYTES+i || elf_host_byte(words[i+1])!='x') { return 8; }
    }
    process_reap(); return pmm_free_count()==64 ? 0 : 9;
}
