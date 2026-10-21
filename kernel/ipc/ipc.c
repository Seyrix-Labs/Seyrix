#include <seyrix/ipc.h>
#include <seyrix/process.h>
#include <seyrix/syscall.h>
#include <seyrix/scheduler.h>
#include <seyrix/usercopy.h>
#include <seyrix/log.h>
#include <seyrix/sync.h>
#include <stddef.h>
struct queue { struct ipc_message message[IPC_DEPTH]; unsigned int head, count; };
struct endpoint {
    uint64_t owner[2], token[2];
    struct queue incoming[2];
    uint64_t send_wait[2][PROCESS_THREADS], receive_wait[2][PROCESS_THREADS];
};
static struct endpoint endpoints[IPC_ENDPOINTS];
static uint64_t next_token=1, sends, receives, send_blocks, receive_blocks;
static struct ipc_handle *lookup(struct process *p,uint64_t token)
{
    if(!p || !p->pid || p->terminated || p->termination_pending || !token) { return 0; }
    for(unsigned int i=0;i<IPC_HANDLES;++i) {
        struct ipc_handle *h=&p->ipc[i];
        if(h->token==token && h->endpoint<IPC_ENDPOINTS && h->side<2) {
            struct endpoint *e=&endpoints[h->endpoint];
            if(e->owner[h->side]==p->pid && e->token[h->side]==token) { return h; }
        }
    }
    return 0;
}
bool ipc_owned(struct process *p,uint64_t token) { return lookup(p,token)!=0; }
static void wake(uint64_t ids[PROCESS_THREADS])
{ for(unsigned int i=0;i<PROCESS_THREADS;++i) { if(ids[i]) { (void)thread_wake(ids[i]); ids[i]=0; } } }
static void wake_endpoint(struct endpoint *e)
{ for(unsigned int side=0;side<2;++side) { wake(e->send_wait[side]); wake(e->receive_wait[side]); } }
static void remove_waiter(uint64_t id)
{
    for(unsigned int e=0;e<IPC_ENDPOINTS;++e) {
        for(unsigned int s=0;s<2;++s) {
            for(unsigned int i=0;i<PROCESS_THREADS;++i) {
                if(endpoints[e].send_wait[s][i]==id) { endpoints[e].send_wait[s][i]=0; }
                if(endpoints[e].receive_wait[s][i]==id) { endpoints[e].receive_wait[s][i]=0; }
            }
        }
    }
}
static bool register_waiter(uint64_t ids[PROCESS_THREADS],uint64_t id)
{
    if(!id) { return false; }
    for(unsigned int i=0;i<PROCESS_THREADS;++i) { if(ids[i]==id) { return true; } }
    for(unsigned int i=0;i<PROCESS_THREADS;++i) { if(!ids[i]) { ids[i]=id; return true; } }
    return false;
}
int64_t ipc_wait_probe(struct process *p,uint64_t token)
{
    struct ipc_handle *h=lookup(p,token);
    if(!h) { return -SEYRIX_ERR_BADF; }
    struct endpoint *e=&endpoints[h->endpoint]; unsigned int side=h->side,peer=side^1;
    if(e->incoming[side].count) { return 1; }
    return e->owner[peer] ? 0 : -SEYRIX_ERR_PIPE;
}
int64_t ipc_wait_register(struct process *p,uint64_t token,uint64_t id)
{
    struct ipc_handle *h=lookup(p,token);
    if(!h) { return -SEYRIX_ERR_BADF; }
    struct endpoint *e=&endpoints[h->endpoint]; unsigned int side=h->side,peer=side^1;
    if(e->incoming[side].count) { return 1; }
    if(!e->owner[peer]) { return -SEYRIX_ERR_PIPE; }
    return register_waiter(e->receive_wait[side],id) ? 0 : -SEYRIX_ERR_BUSY;
}
void ipc_wait_unregister(uint64_t id) { remove_waiter(id); }
static void close_handle(struct process *p,struct ipc_handle *h)
{
    struct endpoint *e=&endpoints[h->endpoint]; unsigned int side=h->side;
    wake_endpoint(e); e->owner[side]=e->token[side]=0;
    /* Discard data destined for the closed side; peer can drain already sent data. */
    e->incoming[side]=(struct queue){0};
    if(p->inherited_ipc==h->token) { p->inherited_ipc=0; }
    *h=(struct ipc_handle){0};
    if(!e->owner[0] && !e->owner[1]) { *e=(struct endpoint){0}; }
}
void ipc_cleanup(struct process *p)
{
    if(!p) { return; }
    for(unsigned int i=0;i<IPC_HANDLES;++i) { if(p->ipc[i].token) { close_handle(p,&p->ipc[i]); } }
    p->inherited_ipc=0;
}
bool ipc_move(struct process *parent,struct process *child,uint64_t token)
{
    struct ipc_handle *h=lookup(parent,token);
    if(!h || !child || !child->pid || child->terminated || child->termination_pending || child->inherited_ipc) { return false; }
    for(unsigned int i=0;i<IPC_HANDLES;++i) {
        if(!child->ipc[i].token) {
            struct endpoint *e=&endpoints[h->endpoint]; wake_endpoint(e);
            child->ipc[i]=*h; child->inherited_ipc=token; e->owner[h->side]=child->pid;
            if(parent->inherited_ipc==token) { parent->inherited_ipc=0; }
            *h=(struct ipc_handle){0}; return true;
        }
    }
    return false;
}
void ipc_snapshot(struct ipc_stats *s)
{
    *s=(struct ipc_stats){.sends=sends,.receives=receives,.send_blocks=send_blocks,.receive_blocks=receive_blocks};
    for(unsigned int i=0;i<IPC_ENDPOINTS;++i) {
        struct endpoint *e=&endpoints[i]; s->endpoints+=e->owner[0]!=0 || e->owner[1]!=0;
        for(unsigned int side=0;side<2;++side) {
            s->handles+=e->owner[side]!=0; s->messages+=e->incoming[side].count;
            for(unsigned int w=0;w<PROCESS_THREADS;++w) { s->waiters+=(e->send_wait[side][w]!=0)+(e->receive_wait[side][w]!=0); }
        }
    }
}
void ipc_report(void)
{
    struct ipc_stats s; ipc_snapshot(&s);
    log_hex("Phase8G endpoints final: ",s.endpoints); log_hex("Phase8G handles final: ",s.handles);
    log_hex("Phase8G messages final: ",s.messages); log_hex("Phase8G waiters final: ",s.waiters);
    log_hex("Phase8G sends: ",s.sends); log_hex("Phase8G receives: ",s.receives);
    log_hex("Phase8G send blocks: ",s.send_blocks); log_hex("Phase8G receive blocks: ",s.receive_blocks);
    log_hex("Phase8G endpoint static bytes: ",sizeof(endpoints));
}
static int64_t pair(struct process *p,uint64_t output)
{
    unsigned int slots[2],count=0,index=IPC_ENDPOINTS;
    for(unsigned int i=0;i<IPC_HANDLES && count<2;++i) { if(!p->ipc[i].token) { slots[count++]=i; } }
    if(count!=2) { return -SEYRIX_ERR_MFILE; }
    for(unsigned int i=0;i<IPC_ENDPOINTS;++i) { if(!endpoints[i].owner[0] && !endpoints[i].owner[1]) { index=i; break; } }
    if(index==IPC_ENDPOINTS) { return -SEYRIX_ERR_NOSPC; }
    /* Signed syscall returns and fail-closed exhaustion. Never wrap or reuse. */
    if(next_token>INT64_MAX-1) { return -SEYRIX_ERR_OVERFLOW; }
    struct ipc_pair result={{next_token,next_token+1}}; next_token+=2;
    if(!usercopy_to(output,&result,sizeof(result))) { return -SEYRIX_ERR_FAULT; }
    for(unsigned int side=0;side<2;++side) {
        p->ipc[slots[side]]=(struct ipc_handle){result.side[side],index,side};
        endpoints[index].owner[side]=p->pid; endpoints[index].token[side]=result.side[side];
    }
    return 0;
}
int64_t ipc_syscall(struct syscall_frame *f,struct process *p)
{
    /* Native entry holds IF clear; also guard direct host/kernel callers. */
    irq_state flags=arch_irq_save(); int64_t result=-SEYRIX_ERR_INVAL;
    struct ipc_message messages[IPC_DEPTH];
    bool sending=f->rdi==IPC_SEND || f->rdi==IPC_SEND_BATCH;
    bool receiving=f->rdi==IPC_RECEIVE || f->rdi==IPC_RECEIVE_BATCH;
    bool send_batch=f->rdi==IPC_SEND_BATCH,receive_batch=f->rdi==IPC_RECEIVE_BATCH;
    unsigned int batch_count=1;
    if(!p || !p->pid || p->terminated || p->termination_pending) { result=-SEYRIX_ERR_ACCESS; goto done; }
    if(f->rdi==IPC_PAIR) { result=pair(p,f->rdx); goto done; }
    if(f->rdi==IPC_INHERITED) { result=ipc_owned(p,p->inherited_ipc) ? (int64_t)p->inherited_ipc : -SEYRIX_ERR_BADF; goto done; }
    if(f->rdi==IPC_STATS) { struct ipc_stats s; ipc_snapshot(&s); result=usercopy_to(f->rdx,&s,sizeof(s)) ? 0 : -SEYRIX_ERR_FAULT; goto done; }
    if(f->rdi!=IPC_CLOSE && !sending && !receiving) { goto done; }
    if(!lookup(p,f->rsi)) { result=-SEYRIX_ERR_BADF; goto done; }
    if(f->rdi==IPC_CLOSE) { close_handle(p,lookup(p,f->rsi)); result=0; goto done; }
    if(f->r10 & ~IPC_NONBLOCK) { goto done; }
    if(send_batch || receive_batch) {
        if(!f->r8 || f->r8>IPC_DEPTH) { goto done; }
        batch_count=(unsigned int)f->r8;
        if(batch_count>(UINT64_MAX-f->rdx)/sizeof(struct ipc_message)) {
            result=-SEYRIX_ERR_FAULT; goto done;
        }
    }
    if(sending) {
        size_t bytes=(size_t)batch_count*sizeof(struct ipc_message);
        if(!usercopy_from(messages,f->rdx,bytes)) { result=-SEYRIX_ERR_FAULT; goto done; }
        for(unsigned int index=0;index<batch_count;++index) {
            if(messages[index].version!=IPC_VERSION || messages[index].reserved ||
               messages[index].length>IPC_PAYLOAD) { goto done; }
            /* Do not leak unused caller bytes through the fixed-size receive ABI. */
            for(unsigned int i=messages[index].length;i<IPC_PAYLOAD;++i) { messages[index].data[i]=0; }
        }
    }
    for(;;) {
        struct ipc_handle *h=lookup(p,f->rsi);
        if(!h) { result=-SEYRIX_ERR_BADF; break; }
        struct endpoint *e=&endpoints[h->endpoint]; unsigned int side=h->side,peer=side^1;
        struct queue *q=&e->incoming[sending ? peer : side];
        if(sending && !e->owner[peer]) { result=-SEYRIX_ERR_PIPE; break; }
        if(sending && batch_count<=IPC_DEPTH-q->count) {
            for(unsigned int index=0;index<batch_count;++index) {
                q->message[(q->head+q->count)%IPC_DEPTH]=messages[index];
                ++q->count; ++sends;
            }
            wake(e->receive_wait[peer]); result=send_batch ? (int64_t)batch_count : 0; break;
        }
        if(receiving && q->count) {
            unsigned int count=q->count<batch_count ? q->count : batch_count;
            bool copied=true;
            for(unsigned int index=0;index<count;++index) {
                uint64_t destination=f->rdx+(uint64_t)index*sizeof(struct ipc_message);
                if(!usercopy_to(destination,&q->message[(q->head+index)%IPC_DEPTH],sizeof(struct ipc_message))) {
                    copied=false; break;
                }
            }
            if(!copied) { result=-SEYRIX_ERR_FAULT; break; }
            for(unsigned int index=0;index<count;++index) {
                q->message[q->head]=(struct ipc_message){0}; q->head=(q->head+1)%IPC_DEPTH; --q->count;
            }
            receives+=count;
            wake(e->send_wait[peer]); result=receive_batch ? (int64_t)count : 0; break;
        }
        if(!e->owner[peer]) { result=-SEYRIX_ERR_PIPE; break; }
        if(f->r10 & IPC_NONBLOCK) { result=-SEYRIX_ERR_AGAIN; break; }
        uint64_t id=thread_current_id();
        if(!register_waiter(sending ? e->send_wait[side] : e->receive_wait[side],id)) { result=-SEYRIX_ERR_BUSY; break; }
        if(sending) { ++send_blocks; } else { ++receive_blocks; }
        /* Only bounded kernel data survives sleep. No endpoint pointer is used after wake. */
        arch_syscall_block(); remove_waiter(id);
    }
done:
    arch_irq_restore(flags); return result;
}
