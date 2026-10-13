/* Production process/scheduler paths, with bounded memory and hardware seams. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/process/process.c"
#undef LIMIT
#include "../kernel/scheduler/scheduler.c"
struct boot_info boot_info;
static bool host_if;
static jmp_buf panic_target;
static bool expect_panic;
static const char *panic_reason;
static unsigned int host_pages, block_calls;
static uint64_t host_space=16;
static unsigned char ram[16*4096];
static struct page_mapping host_mapping[16];
static uint64_t host_address[16];
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"hardening_process_host:%d\n",__LINE__); return 1; } } while(0)
irq_state arch_irq_save(void) { irq_state f=host_if?512:0;host_if=false;return f; }
void arch_irq_restore(irq_state f) {host_if=(f&512)!=0;}
bool arch_irq_enabled(void) {return host_if;}
void arch_irq_enable(void) {host_if=true;}
void arch_idle_wait(void) {abort();}
_Noreturn void kernel_panic(const char *reason) {panic_reason=reason;if(expect_panic)longjmp(panic_target,1);fprintf(stderr,"panic: %s\n",reason);abort();}
void log_text(const char *s) {(void)s;}
void log_hex(const char *s,uint64_t n) {(void)s;(void)n;}
bool tty_ready(void) {return true;}
bool tty_waiting(void) {return false;}
void tty_cancel(uint64_t n) {(void)n;}
void graphics_cleanup(uint64_t n) {(void)n;}
void ipc_cleanup(struct process *p) {(void)p;}
void fd_cleanup(struct process *p) {(void)p;}
uint64_t vmm_space_create(void) {return ++host_space;}
void vmm_space_destroy(uint64_t s) {(void)s;}
uint64_t vmm_active_root(void) {return 4096;}
uint64_t vmm_kernel_root(void) {return 4096;}
void vmm_activate(uint64_t s) {(void)s;}
uint64_t arch_get_rsp0(void) {return 0;}
void arch_set_rsp0(uint64_t s) {(void)s;}
uint64_t pmm_alloc_page(void) {return host_pages<15 ? ++host_pages*PAGE_SIZE : 0;}
bool pmm_free_page(uint64_t p) {if(p!=host_pages*PAGE_SIZE)return false;--host_pages;return true;}
uint64_t pmm_free_count(void) {return 15-host_pages;}
bool vmm_user_map(uint64_t s,uint64_t a,uint64_t p,bool w,bool x)
{(void)s;unsigned int i=(unsigned int)(p/PAGE_SIZE);host_address[i]=a;host_mapping[i]=(struct page_mapping){p,w,x,true};return true;}
bool vmm_user_query(uint64_t s,uint64_t a,struct page_mapping *m)
{(void)s;a&=~UINT64_C(4095);for(unsigned int i=1;i<16;++i)if(host_address[i]==a){*m=host_mapping[i];return true;}return false;}
bool vmm_user_unmap(uint64_t s,uint64_t a)
{(void)s;for(unsigned int i=1;i<16;++i)if(host_address[i]==a){host_address[i]=0;return true;}return false;}
bool vmm_query_page(uint64_t a,struct page_mapping *m) {(void)a;(void)m;return false;}
bool vmm_map_page(uint64_t a,uint64_t p,bool w,bool x) {(void)a;(void)p;(void)w;(void)x;abort();}
bool vmm_unmap_page(uint64_t a) {(void)a;abort();}
void arch_context_switch(struct thread_context *a,const struct thread_context *b) {(void)a;(void)b;abort();}
_Noreturn void arch_user_enter(uint64_t a,uint64_t b) {(void)a;(void)b;abort();}
uint64_t kernel_ticks(void) {return 0;}
uint64_t kernel_time_ns(void) {return 0;}
void arch_syscall_block(void)
{
    ++block_calls;unsigned int old=current;current=1;threads[1].process=threads[0].process;
    if(process_wait(2)!=-SEYRIX_ERR_BUSY)abort();current=old;
    processes[1].terminated=true;
}
int main(void)
{
    boot_info.hhdm=(uint64_t)(uintptr_t)ram;
    struct process *p=process_create();CHECK(p && p->stdio && !p->capabilities);
    p->capabilities=PROCESS_CAP_ALL;p->terminated=true;process_reap();
    p=process_create();CHECK(p && !p->capabilities);
    CHECK(process_map(p,USER_CODE,false,true,"x",1));
    for(unsigned int i=1;i<LIMIT;++i)threads[i].id=i+1;
    uint64_t baseline=pmm_free_count();unsigned int maps=p->mappings;
    struct process_args bad={.count=SEYRIX_ARG_MAX+1};
    for(unsigned int n=0;n<PROCESS_THREADS+2;++n){
        CHECK(!thread_create_user_args(p,USER_CODE,&bad));
        CHECK(!p->stacks && p->mappings==maps && pmm_free_count()==baseline);
        CHECK(!thread_create_user(p,USER_CODE));
        CHECK(!p->stacks && p->mappings==maps && pmm_free_count()==baseline);
    }
    expect_panic=true;
    if(!setjmp(panic_target)){validate_entry(NULL,p,0);CHECK(false);}
    CHECK(!strcmp(panic_reason,"User entry missing frame/process"));
    struct exception_frame frame={0};
    if(!setjmp(panic_target)){validate_entry(&frame,NULL,0);CHECK(false);}
    CHECK(!strcmp(panic_reason,"User entry missing frame/process"));expect_panic=false;
    memset(processes,0,sizeof(processes));memset(threads,0,sizeof(threads));
    processes[0]=(struct process){.pid=1,.cr3=20,.members=1};
    processes[1]=(struct process){.pid=2,.cr3=21,.parent_pid=1};
    threads[0]=(struct thread){.id=10,.process=&processes[0]};threads[1].id=11;current=0;
    CHECK(!process_wait(2) && block_calls==1 && !processes[1].pid);
    processes[1]=(struct process){.pid=2,.cr3=21,.parent_pid=1,.terminated=true,.waiter=11};
    CHECK(process_wait(2)==-SEYRIX_ERR_BUSY && processes[1].pid==2);
    puts("PASS: production capability reset, stack startup/OOM rollback, null diagnostics and wait ownership.");return 0;
}
