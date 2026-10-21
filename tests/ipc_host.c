#include <seyrix/ipc.h>
#include <seyrix/process.h>
#include <seyrix/syscall.h>
#include <seyrix/sync.h>
#include <seyrix/usercopy.h>
#include <seyrix/scheduler.h>
#include <stddef.h>
/* Compile the unmodified transport in this TU to test token exhaustion without
 * exporting test controls in the production kernel. */
#include "../kernel/ipc/ipc.c"
void *memset(void *out,int value,size_t n) { uint8_t *d=out; for(size_t i=0;i<n;++i) {d[i]=(uint8_t)value;} return out; }
void *memcpy(void *out,const void *in,size_t n) { uint8_t *d=out; const uint8_t *s=in; for(size_t i=0;i<n;++i) {d[i]=s[i];} return out; }
static uint8_t ram[8192];
static bool bad_copy;
static unsigned int blocks,wakes,action;
static uint64_t current=1;
static unsigned int irq_depth;
static struct process p={.pid=10}, child={.pid=11}, stranger={.pid=12};
static struct ipc_pair handles;
static struct ipc_message message={.version=IPC_VERSION,.type=42,.length=IPC_PAYLOAD};
static int64_t op(struct process *owner,uint64_t operation,uint64_t token,uint64_t ptr,uint64_t flags)
{ struct syscall_frame f={.rdi=operation,.rsi=token,.rdx=ptr,.r10=flags}; return ipc_syscall(&f,owner); }
static int64_t batch_op(struct process *owner,uint64_t operation,uint64_t token,uint64_t ptr,
                        uint64_t flags,uint64_t count)
{ struct syscall_frame f={.rdi=operation,.rsi=token,.rdx=ptr,.r10=flags,.r8=count}; return ipc_syscall(&f,owner); }
irq_state arch_irq_save(void) { return irq_depth++; }
void arch_irq_restore(irq_state f) { irq_depth=(unsigned int)f; }
uint64_t thread_current_id(void) { return current; }
bool thread_wake(uint64_t id) { wakes+=id!=0; return id!=0; }
void log_hex(const char *label,uint64_t v) { (void)label;(void)v; }
bool usercopy_from(void *dst,uint64_t src,size_t n)
{
    if(bad_copy || src<0x400000 || src-0x400000>sizeof(ram) || n>sizeof(ram)-(src-0x400000)) {return false;}
    uint8_t *d=dst; for(size_t i=0;i<n;++i) {d[i]=ram[src-0x400000+i];} return true;
}
bool usercopy_to(uint64_t dst,const void *src,size_t n)
{
    if(bad_copy || dst<0x400000 || dst-0x400000>sizeof(ram) || n>sizeof(ram)-(dst-0x400000)) {return false;}
    const uint8_t *s=src; for(size_t i=0;i<n;++i) {ram[dst-0x400000+i]=s[i];} return true;
}
void arch_syscall_block(void)
{
    ++blocks;
    if(action==1) { (void)op(&p,IPC_SEND,handles.side[0],0x400100,IPC_NONBLOCK); }
    if(action==2) { (void)op(&child,IPC_RECEIVE,handles.side[1],0x400500,IPC_NONBLOCK); }
    if(action==3) { (void)op(&child,IPC_CLOSE,handles.side[1],0,0); }
    if(action==4) { ipc_cleanup(&p); p.termination_pending=true; }
    if(action==5) { ipc_cleanup(&child); }
    if(action==6) { /* spurious wake, next wait delivers */ action=1; }
    if(action==7) { /* mutate send source while sleeping; copied data must survive */
        ram[0x100+16]=0xff; (void)op(&child,IPC_RECEIVE,handles.side[1],0x400500,IPC_NONBLOCK);
    }
    if(action==8) { (void)ipc_move(&p,&stranger,handles.side[0]); }
    if(action==9) { /* Reuse the same pool slot before the old operation resumes. */
        ipc_cleanup(&p);ipc_cleanup(&child);(void)op(&stranger,IPC_PAIR,0,0x400000,0);
    }
    if(action==10) { (void)batch_op(&p,IPC_SEND_BATCH,handles.side[0],0x400100,IPC_NONBLOCK,2); }
    if(action==11) { (void)batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],0x400500,IPC_NONBLOCK,IPC_DEPTH); }
}
#define CHECK(x) do { if(!(x)) { return __LINE__; } } while(0)
static int setup(void)
{
    ipc_cleanup(&p); ipc_cleanup(&child); ipc_cleanup(&stranger);
    p.terminated=p.termination_pending=child.terminated=child.termination_pending=false;
    CHECK(op(&p,IPC_PAIR,0,0x400000,0)==0);
    CHECK(usercopy_from(&handles,0x400000,sizeof(handles)));
    CHECK(ipc_move(&p,&child,handles.side[1]));
    for(unsigned int i=0;i<IPC_PAYLOAD;++i) {message.data[i]=(uint8_t)i;}
    CHECK(usercopy_to(0x400100,&message,sizeof(message))); return 0;
}
__declspec(dllexport) int ipc_security_test(void)
{
    CHECK(setup()==0);
    CHECK(op(&p,IPC_INHERITED,0,0,0)==-SEYRIX_ERR_BADF);
    CHECK(op(&child,IPC_INHERITED,0,0,0)==(int64_t)handles.side[1]);
    CHECK(op(&p,IPC_CLOSE,handles.side[1],0,0)==-SEYRIX_ERR_BADF);
    for(unsigned int operation=IPC_CLOSE;operation<=IPC_RECEIVE;++operation) {
        CHECK(op(&stranger,operation,handles.side[0],0x400100,IPC_NONBLOCK)==-SEYRIX_ERR_BADF);
        CHECK(op(&p,operation,UINT64_MAX,0x400100,IPC_NONBLOCK)==-SEYRIX_ERR_BADF);
    }
    CHECK(!ipc_move(&stranger,&p,handles.side[0]));
    CHECK(op(&p,999,0,0,0)==-SEYRIX_ERR_INVAL);
    CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,2)==-SEYRIX_ERR_INVAL);
    CHECK(op(&p,IPC_SEND,handles.side[0],0,0)==-SEYRIX_ERR_FAULT);
    CHECK(op(&p,IPC_SEND,handles.side[0],UINT64_MAX,0)==-SEYRIX_ERR_FAULT);
    for(unsigned int field=0;field<3;++field) {
        struct ipc_message bad=message;
        if(field==0) {bad.version=2;} if(field==1) {bad.reserved=1;} if(field==2) {bad.length=IPC_PAYLOAD+1;}
        CHECK(usercopy_to(0x400100,&bad,sizeof(bad)));
        CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==-SEYRIX_ERR_INVAL);
    }
    CHECK(usercopy_to(0x400100,&message,sizeof(message)));
    CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==0);
    CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x401fff,0)==-SEYRIX_ERR_FAULT);
    bad_copy=true; CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==-SEYRIX_ERR_FAULT);bad_copy=false;
    CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==0);
    struct ipc_message got; CHECK(usercopy_from(&got,0x400500,sizeof(got)));
    CHECK(got.type==42 && got.length==IPC_PAYLOAD && got.data[255]==255);
    uint64_t stale=handles.side[0]; CHECK(setup()==0);
    CHECK(handles.side[0]!=stale && op(&p,IPC_CLOSE,stale,0,0)==-SEYRIX_ERR_BADF);
    ipc_cleanup(&p);ipc_cleanup(&child); return 0;
}
__declspec(dllexport) int ipc_queue_test(void)
{
    CHECK(setup()==0);
    CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,IPC_NONBLOCK)==-SEYRIX_ERR_AGAIN);
    for(unsigned int cycle=0;cycle<20;++cycle) {
        for(unsigned int i=0;i<IPC_DEPTH;++i) {
            message.type=i; CHECK(usercopy_to(0x400100,&message,sizeof(message)));
            CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,IPC_NONBLOCK)==0);
            CHECK(op(&child,IPC_SEND,handles.side[1],0x400100,IPC_NONBLOCK)==0);
        }
        CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,IPC_NONBLOCK)==-SEYRIX_ERR_AGAIN);
        for(unsigned int i=0;i<IPC_DEPTH;++i) {
            CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==0);
            struct ipc_message got;CHECK(usercopy_from(&got,0x400500,sizeof(got)));CHECK(got.type==i);
            CHECK(op(&p,IPC_RECEIVE,handles.side[0],0x400500,0)==0);
        }
    }
    message.length=0;CHECK(usercopy_to(0x400100,&message,sizeof(message)));
    CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==0);
    CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==0);
    struct ipc_message got;CHECK(usercopy_from(&got,0x400500,sizeof(got)));
    for(unsigned int i=0;i<IPC_PAYLOAD;++i) {CHECK(got.data[i]==0);}
    message.length=IPC_PAYLOAD;
    CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==0);
    CHECK(op(&p,IPC_CLOSE,handles.side[0],0,0)==0);
    CHECK(op(&child,IPC_SEND,handles.side[1],0x400100,0)==-SEYRIX_ERR_PIPE);
    CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==0);
    CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==-SEYRIX_ERR_PIPE);
    ipc_cleanup(&child);return 0;
}
__declspec(dllexport) int ipc_batch_test(void)
{
    static struct ipc_message messages[IPC_DEPTH],received[IPC_DEPTH];
    CHECK(setup()==0);
    for(unsigned int i=0;i<IPC_DEPTH;++i) {
        messages[i]=(struct ipc_message){.version=IPC_VERSION,.type=100u+i,.length=1,.data={(uint8_t)i}};
    }
    CHECK(usercopy_to(0x400100,messages,sizeof(messages)));
    CHECK(batch_op(&p,IPC_SEND_BATCH,handles.side[0],0x400100,0,0)==-SEYRIX_ERR_INVAL);
    CHECK(batch_op(&p,IPC_SEND_BATCH,handles.side[0],0x400100,0,IPC_DEPTH+1u)==-SEYRIX_ERR_INVAL);
    CHECK(batch_op(&p,IPC_SEND_BATCH,handles.side[0],UINT64_MAX,0,2)==-SEYRIX_ERR_FAULT);
    messages[1].length=IPC_PAYLOAD+1u; CHECK(usercopy_to(0x400100,messages,3u*sizeof(messages[0])));
    CHECK(batch_op(&p,IPC_SEND_BATCH,handles.side[0],0x400100,0,3)==-SEYRIX_ERR_INVAL);
    struct ipc_stats stats; ipc_snapshot(&stats); CHECK(!stats.messages);
    messages[1].length=1; CHECK(usercopy_to(0x400100,messages,IPC_DEPTH*sizeof(messages[0])));
    CHECK(batch_op(&p,IPC_SEND_BATCH,handles.side[0],0x400100,0,3)==3);
    CHECK(batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],UINT64_MAX,IPC_NONBLOCK,3)==-SEYRIX_ERR_FAULT);
    CHECK(batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],0x401d00,IPC_NONBLOCK,3)==-SEYRIX_ERR_FAULT);
    ipc_snapshot(&stats); CHECK(stats.messages==3);
    CHECK(batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],0x400500,IPC_NONBLOCK,IPC_DEPTH)==3);
    CHECK(usercopy_from(received,0x400500,3u*sizeof(received[0])));
    for(unsigned int i=0;i<3;++i) {
        CHECK(received[i].type==100u+i && received[i].length==1 && received[i].data[0]==i);
        for(unsigned int byte=1;byte<IPC_PAYLOAD;++byte) { CHECK(received[i].data[byte]==0); }
    }
    for(unsigned int i=0;i<5;++i) {
        message.type=i; CHECK(usercopy_to(0x400100,&message,sizeof(message)));
        CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,IPC_NONBLOCK)==0);
    }
    CHECK(batch_op(&p,IPC_SEND_BATCH,handles.side[0],0x400100,IPC_NONBLOCK,4)==-SEYRIX_ERR_AGAIN);
    CHECK(batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],0x400500,IPC_NONBLOCK,3)==3);
    CHECK(batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],0x400500,IPC_NONBLOCK,IPC_DEPTH)==2);
    CHECK(batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],0x400500,IPC_NONBLOCK,1)==-SEYRIX_ERR_AGAIN);
    CHECK(setup()==0); blocks=0;
    messages[0]=(struct ipc_message){.version=IPC_VERSION,.type=200,.length=1,.data={1}};
    messages[1]=(struct ipc_message){.version=IPC_VERSION,.type=201,.length=1,.data={2}};
    CHECK(usercopy_to(0x400100,messages,2u*sizeof(messages[0])));
    action=10;
    CHECK(batch_op(&child,IPC_RECEIVE_BATCH,handles.side[1],0x400500,0,2)==2);
    CHECK(blocks==1);
    CHECK(setup()==0);
    for(unsigned int i=0;i<5;++i) {
        CHECK(usercopy_to(0x400100,&message,sizeof(message)));
        CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,IPC_NONBLOCK)==0);
    }
    blocks=0; action=11;
    CHECK(batch_op(&p,IPC_SEND_BATCH,handles.side[0],0x400100,0,4)==4);
    CHECK(blocks==1);
    action=0; ipc_cleanup(&p); ipc_cleanup(&child); ipc_snapshot(&stats);
    CHECK(!stats.endpoints && !stats.handles && !stats.messages && !stats.waiters);
    return 0;
}
__declspec(dllexport) int ipc_block_test(void)
{
    CHECK(setup()==0); blocks=wakes=0;action=6;
    CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==0);
    CHECK(blocks==2 && wakes>0);
    for(unsigned int i=0;i<IPC_DEPTH;++i) {CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==0);}
    action=7; CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==0);
    for(unsigned int i=0;i<IPC_DEPTH;++i) {CHECK(op(&child,IPC_RECEIVE,handles.side[1],0x400500,0)==0);}
    struct ipc_message got;CHECK(usercopy_from(&got,0x400500,sizeof(got)));CHECK(got.data[0]==0);
    action=3;CHECK(op(&p,IPC_RECEIVE,handles.side[0],0x400500,0)==-SEYRIX_ERR_PIPE);
    CHECK(setup()==0);action=4;
    CHECK(op(&p,IPC_RECEIVE,handles.side[0],0x400500,0)==-SEYRIX_ERR_BADF);
    CHECK(setup()==0);
    for(unsigned int i=0;i<IPC_DEPTH;++i) {CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==0);}
    action=5;CHECK(op(&p,IPC_SEND,handles.side[0],0x400100,0)==-SEYRIX_ERR_PIPE);
    CHECK(setup()==0);action=8;
    CHECK(op(&p,IPC_RECEIVE,handles.side[0],0x400500,0)==-SEYRIX_ERR_BADF);
    CHECK(ipc_owned(&stranger,handles.side[0]));
    CHECK(setup()==0);action=9;
    CHECK(op(&p,IPC_RECEIVE,handles.side[0],0x400500,0)==-SEYRIX_ERR_BADF);
    ipc_cleanup(&stranger);
    /* Bounded multi-waiter wake and capacity, using real production registration. */
    CHECK(setup()==0); struct ipc_handle *h=lookup(&p,handles.side[0]); struct endpoint *e=&endpoints[h->endpoint];
    for(unsigned int i=0;i<PROCESS_THREADS;++i) {CHECK(register_waiter(e->receive_wait[0],100+i));}
    CHECK(!register_waiter(e->receive_wait[0],999));
    CHECK(op(&p,IPC_RECEIVE,handles.side[0],0x400500,0)==-SEYRIX_ERR_BUSY);
    unsigned int before=wakes;ipc_cleanup(&child);CHECK(wakes==before+PROCESS_THREADS);
    ipc_cleanup(&p);struct ipc_stats s;ipc_snapshot(&s);CHECK(!s.endpoints && !s.handles && !s.messages && !s.waiters);
    return 0;
}
__declspec(dllexport) int ipc_limits_test(void)
{
    static struct process owners[IPC_ENDPOINTS/4+1];
    for(unsigned int i=0;i<IPC_ENDPOINTS/4+1;++i) {owners[i]=(struct process){.pid=100+i};}
    CHECK(op(&owners[0],IPC_PAIR,0,0,0)==-SEYRIX_ERR_FAULT);
    struct ipc_stats s;ipc_snapshot(&s);CHECK(!s.endpoints);
    for(unsigned int i=0;i<IPC_ENDPOINTS;++i) {CHECK(op(&owners[i/4],IPC_PAIR,0,0x400000,0)==0);}
    CHECK(op(&owners[0],IPC_PAIR,0,0x400000,0)==-SEYRIX_ERR_MFILE);
    CHECK(op(&owners[IPC_ENDPOINTS/4],IPC_PAIR,0,0x400000,0)==-SEYRIX_ERR_NOSPC);
    for(unsigned int i=0;i<IPC_ENDPOINTS/4+1;++i) {ipc_cleanup(&owners[i]);}
    ipc_snapshot(&s);CHECK(!s.endpoints && !s.handles && !s.messages && !s.waiters);
    for(unsigned int i=0;i<100;++i) {CHECK(setup()==0);ipc_cleanup(&p);ipc_cleanup(&child);}
    uint64_t saved=next_token;next_token=INT64_MAX;
    CHECK(op(&p,IPC_PAIR,0,0x400000,0)==-SEYRIX_ERR_OVERFLOW);
    CHECK(next_token==INT64_MAX);next_token=saved;
    ipc_snapshot(&s);CHECK(!s.endpoints && !s.handles && !s.messages && !s.waiters); return 0;
}

#include "../kernel/syscall/process_syscalls.c"
static struct process spawn_child;
static unsigned int spawn_mode,thread_publications;
static bool publication_safe;
static bool executable(const struct vnode *node) { (void)node;return spawn_mode!=2; }
static const struct filesystem fake_fs={.executable=executable};
static const struct vnode fake_node={.fs=&fake_fs};
static struct file fake_file={.node=&fake_node};
struct file *fd_get(struct process *owner,uint64_t fd) { (void)owner;(void)fd;return 0; }
int vfs_readdir(struct file *file,struct seyrix_dirent *entry) { (void)file;(void)entry;return -SEYRIX_ERR_BADF; }
int vfs_opendir(const char *path,struct file **out) { (void)path;(void)out;return -SEYRIX_ERR_NOENT; }
int vfs_open(const char *path,struct file **out) { (void)path;*out=&fake_file;return spawn_mode==7 ? -SEYRIX_ERR_NOENT : 0; }
void vfs_close(struct file *file) { (void)file; }
struct process *process_create(void)
{ if(spawn_mode==5) {return 0;}spawn_child=(struct process){.pid=77};return &spawn_child; }
bool elf_load_file(struct process *owner,struct file *file,uint64_t *entry)
{
    (void)owner;(void)file;*entry=0x400000;
    if(spawn_mode==3) {ipc_cleanup(&p);p.termination_pending=true;}
    if(spawn_mode==4) {ipc_cleanup(&p);}
    return spawn_mode!=0;
}
uint64_t thread_create_user_args(struct process *owner,uint64_t entry,const struct process_args *args)
{
    (void)entry;
    publication_safe=irq_depth>0 && !owner->inherited_ipc && args->count==2 && ipc_owned(&p,handles.side[0]);
    if(spawn_mode==1) {return 0;}++thread_publications;return 101;
}
void process_terminate(struct process *owner) { ipc_cleanup(owner);owner->terminated=true; }
void thread_reap(void) { }
void process_reap(void) { }
int64_t process_wait(uint64_t pid) { (void)pid;return 0; }
int64_t process_wait_nonblock(uint64_t pid) { (void)pid;return -SEYRIX_ERR_AGAIN; }
__declspec(dllexport) int ipc_spawn_test(void)
{
    const char path[]="/bin/ipcclient",a[]="ipcclient",b[]="exchange";
    const uint64_t vector[]={0x401200,0x401240};
    CHECK(usercopy_to(0x401000,path,sizeof(path)) && usercopy_to(0x401100,vector,sizeof(vector)));
    CHECK(usercopy_to(vector[0],a,sizeof(a)) && usercopy_to(vector[1],b,sizeof(b)));
    p.capabilities=PROCESS_CAP_ALL;
    for(unsigned int mode=0;mode<8;++mode) {
        CHECK(setup()==0);spawn_mode=mode;thread_publications=0;
        struct syscall_frame f={.rax=SEYRIX_SYS_SPAWN_IPC,.rdi=0x401000,.rsi=2,.rdx=0x401100,.r10=handles.side[0]};
        int64_t expected=mode==0 ? -SEYRIX_ERR_NOEXEC : mode==1 || mode==5 ? -SEYRIX_ERR_NOMEM :
            mode==2 ? -SEYRIX_ERR_ACCESS : mode==3 || mode==4 ? -SEYRIX_ERR_BADF : mode==7 ? -SEYRIX_ERR_NOENT : 77;
        int64_t result=native_syscall(&f,&p);CHECK(result==expected);
        if(mode==6) {
            CHECK(publication_safe && thread_publications==1 && spawn_child.parent_pid==p.pid);
            CHECK(!ipc_owned(&p,handles.side[0]) && ipc_owned(&spawn_child,handles.side[0]));
            CHECK(spawn_child.inherited_ipc==handles.side[0]);
            CHECK(spawn_child.capabilities==0);
        } else {
            CHECK(!thread_publications && !spawn_child.inherited_ipc);
            if(mode!=3 && mode!=4) {CHECK(ipc_owned(&p,handles.side[0]));}
        }
        ipc_cleanup(&spawn_child);ipc_cleanup(&p);ipc_cleanup(&child);p.termination_pending=false;
    }
    CHECK(setup()==0);spawn_mode=6;
    struct syscall_frame plain={.rax=SEYRIX_SYS_SPAWN,.rdi=0x401000,.rsi=2,.rdx=0x401100,.r10=handles.side[0]};
    CHECK(native_syscall(&plain,&p)==77 && !spawn_child.inherited_ipc && ipc_owned(&p,handles.side[0]));
    CHECK(spawn_child.capabilities==PROCESS_CAP_GRAPHICS);
    plain.rax=SEYRIX_SYS_SPAWN_IPC;plain.r10=UINT64_MAX;
    CHECK(native_syscall(&plain,&p)==-SEYRIX_ERR_BADF);
    struct syscall_frame wait_frame={.rax=SEYRIX_SYS_WAIT,.rdi=77,.rsi=SEYRIX_WAIT_NOHANG};
    CHECK(native_syscall(&wait_frame,&p)==-SEYRIX_ERR_AGAIN);
    wait_frame.rsi=SEYRIX_WAIT_NOHANG+1;CHECK(native_syscall(&wait_frame,&p)==-SEYRIX_ERR_INVAL);
    ipc_cleanup(&p);ipc_cleanup(&child);ipc_cleanup(&spawn_child);
    struct ipc_stats s;ipc_snapshot(&s);CHECK(!s.endpoints && !s.handles && !s.waiters && !s.messages && !irq_depth);return 0;
}
