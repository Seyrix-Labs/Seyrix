/* Execute the production syscall + I/O worker handoff without device access. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include "../kernel/syscall/syscall.c"
#include "../kernel/fs/io.c"
static struct process caller={.pid=17,.stdio=true};
static bool host_if, worker_context, allocation_failure, cancel_worker;
static unsigned int operations, blocks, reaps, control_calls;
static void (*pending_entry)(void *);
static void *pending_argument;
static jmp_buf worker_exit;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"hardening_power_host:%d\n",__LINE__);return 1;}}while(0)
irq_state arch_irq_save(void) {irq_state f=host_if?512:0;host_if=false;return f;}
void arch_irq_restore(irq_state f) {host_if=(f&512)!=0;}
bool arch_irq_enabled(void) {return host_if;}
_Noreturn void kernel_panic(const char *s) {fprintf(stderr,"panic:%s\n",s);abort();}
struct process *thread_current_process(void) {return worker_context?NULL:&caller;}
uint64_t thread_current_id(void) {return worker_context?42:17;}
uint64_t thread_create(void (*entry)(void *),void *arg)
{if(allocation_failure)return 0;pending_entry=entry;pending_argument=arg;return 42;}
bool thread_wake(uint64_t n) {if(n!=17)abort();return true;}
_Noreturn void thread_exit(void) {if(!worker_context || host_if)abort();longjmp(worker_exit,1);}
void thread_reap(void) {++reaps;}
void arch_syscall_block(void)
{
    if(host_if || caller.io_references!=1 || !pending_entry)abort();++blocks;
    if(!setjmp(worker_exit)) {
        worker_context=true;host_if=true;
        if(cancel_worker)caller.termination_pending=true;
        pending_entry(pending_argument);abort();
    }
    worker_context=false;host_if=false;pending_entry=NULL;
}
int power_request(bool shutdown,bool firmware)
{if(!host_if || !worker_context)abort();++operations;return 40+shutdown+2*firmware;}
void power_status(void) {++control_calls;}
void storage_report(void) {++control_calls;}
void ahci_diagnostic_report(void) {++control_calls;}
bool storage_readtest(void) {++control_calls;return true;}
void console_benchmark(void) {++control_calls;}
void tty_write(const char *s,size_t n) {(void)s;(void)n;}
bool usercopy_from(void *d,uint64_t a,size_t n) {(void)d;(void)a;(void)n;abort();}
int vfs_unmount(void) {++control_calls;return 0;}
int vfs_mount_block(const char *d,const char *p) {(void)d;(void)p;++control_calls;return 0;}
int vfs_sync(void) {++control_calls;return 0;}
int vfs_test_volume(const char *n,bool format) {(void)n;(void)format;++control_calls;return 0;}
int vfs_change_path(const char *p,enum vfs_change op,uint64_t n) {(void)p;(void)op;(void)n;++control_calls;return 0;}
int main(void)
{
    struct syscall_frame f={.rdi=1};
    sys_mount(&f,&caller);CHECK((int64_t)f.rax==-SEYRIX_ERR_ACCESS);
    sys_storage_info(&f,&caller);CHECK((int64_t)f.rax==-SEYRIX_ERR_ACCESS);
    sys_console_bench(&f,&caller);CHECK((int64_t)f.rax==-SEYRIX_ERR_ACCESS);
    sys_power(&f,&caller);CHECK((int64_t)f.rax==-SEYRIX_ERR_ACCESS);
    f.rax=SEYRIX_SYS_FS_CONTROL;sys_fs(&f,&caller);CHECK((int64_t)f.rax==-SEYRIX_ERR_ACCESS);
    CHECK(!operations && !control_calls && !blocks);
    caller.stdio=false;caller.capabilities=PROCESS_CAP_POWER;
    for(unsigned int op=1;op<=3;++op){f.rdi=op;sys_power(&f,&caller);CHECK(f.rax==40+(op==2)+2*(op==3));CHECK(!host_if && !caller.io_references && !busy);}
    CHECK(operations==3 && blocks==3 && reaps==3);
    allocation_failure=true;f.rdi=1;sys_power(&f,&caller);CHECK((int64_t)f.rax==-SEYRIX_ERR_NOMEM && !caller.io_references && !busy && !host_if && operations==3);
    allocation_failure=false;cancel_worker=true;sys_power(&f,&caller);CHECK(caller.termination_pending && !caller.io_references && !busy && !host_if);
    puts("PASS: admin denial has no side effects; non-terminal power grant, IF-enabled worker, OOM and cancellation unwind.");return 0;
}
