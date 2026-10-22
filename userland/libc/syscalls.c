#include <seyrix/libc.h>
#include <seyrix/memory.h>
#include <seyrix/syscall.h>
static int64_t call(uint64_t number,uint64_t a,uint64_t b,uint64_t c) { return seyrix_syscall6(number,a,b,c,0,0,0); }
void *seyrix_region_allocate(size_t size)
{
    int64_t result=seyrix_syscall2(SEYRIX_SYS_MEMORY,SEYRIX_MEMORY_ALLOC,size);
    return result>0 ? (void *)(uintptr_t)result : 0;
}
int64_t seyrix_region_free(void *base)
{ return seyrix_syscall2(SEYRIX_SYS_MEMORY,SEYRIX_MEMORY_FREE,(uint64_t)(uintptr_t)base); }
_Noreturn void exit(int status) { (void)call(SEYRIX_SYS_EXIT,(uint64_t)(int64_t)status,0,0); for (;;) { __asm__ volatile("ud2"); } }
int64_t getpid(void) { return call(SEYRIX_SYS_GETPID,0,0,0); }
int64_t open(const char *p) { return call(SEYRIX_SYS_OPEN,(uint64_t)p,0,0); }
int64_t open_write(const char *p) { return call(SEYRIX_SYS_OPEN,(uint64_t)p,1,0); }
int64_t fs_control(unsigned int op,const char *p) { return call(SEYRIX_SYS_FS_CONTROL,op,(uint64_t)p,0); }
int64_t create(const char *p) { return call(SEYRIX_SYS_CREATE,(uint64_t)p,0,0); }
int64_t mkdir(const char *p) { return call(SEYRIX_SYS_MKDIR,(uint64_t)p,0,0); }
int64_t remove_file(const char *p) { return call(SEYRIX_SYS_REMOVE,(uint64_t)p,0,0); }
int64_t truncate_file(const char *p,uint64_t size) { return call(SEYRIX_SYS_TRUNCATE,(uint64_t)p,size,0); }
int64_t close(int64_t fd) { return call(SEYRIX_SYS_CLOSE,(uint64_t)fd,0,0); }
int64_t read(int64_t fd,void *b,size_t n) { return call(SEYRIX_SYS_READ,(uint64_t)fd,(uint64_t)b,n); }
int64_t write(int64_t fd,const void *b,size_t n) { return call(SEYRIX_SYS_WRITE,(uint64_t)fd,(uint64_t)b,n); }
int64_t seek(int64_t fd,int64_t off,unsigned int w) { return call(SEYRIX_SYS_SEEK,(uint64_t)fd,(uint64_t)off,w); }
int64_t opendir(const char *p) { return call(SEYRIX_SYS_OPENDIR,(uint64_t)p,0,0); }
int64_t readdir(int64_t fd,struct seyrix_dirent *e) { return call(SEYRIX_SYS_READDIR,(uint64_t)fd,(uint64_t)e,0); }
int64_t spawn(const char *p) { return call(SEYRIX_SYS_SPAWN,(uint64_t)p,0,0); }
int64_t spawn_args(const char *p, unsigned int argc, const char *const argv[]) { return call(SEYRIX_SYS_SPAWN,(uint64_t)p,argc,(uint64_t)argv); }
int64_t wait(int64_t pid) { return call(SEYRIX_SYS_WAIT,(uint64_t)pid,0,0); }
int64_t wait_nonblock(int64_t pid) { return call(SEYRIX_SYS_WAIT,(uint64_t)pid,SEYRIX_WAIT_NOHANG,0); }
int64_t clear(void) { return call(SEYRIX_SYS_TTY_CLEAR,0,0,0); }
int64_t storage_info(void) { return call(SEYRIX_SYS_STORAGE_INFO,0,0,0); }
int64_t mount(const char *d,const char *p) { return call(SEYRIX_SYS_MOUNT,(uint64_t)d,(uint64_t)p,0); }
int64_t unmount(void) { return call(SEYRIX_SYS_MOUNT,0,0,0); }
int64_t storage_readtest(void) { return call(SEYRIX_SYS_STORAGE_INFO,1,0,0); }

int64_t storage_ahci(void) { return call(SEYRIX_SYS_STORAGE_INFO,2,0,0); }
int64_t seyrix_display(uint64_t operation,uint64_t handle,void *request)
{ return call(SEYRIX_SYS_DISPLAY,operation,handle,(uint64_t)(uintptr_t)request); }
int64_t power(unsigned int operation) { return call(SEYRIX_SYS_POWER,operation,0,0); }
