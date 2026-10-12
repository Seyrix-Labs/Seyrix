#include <seyrix/ipc.h>
#include <seyrix/process.h>
#include <seyrix/scheduler.h>
#include <seyrix/boot.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/time.h>
#include <seyrix/panic.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
_Static_assert(SEYRIX_SYS_IPC==23 && IPC_PAIR==0 && IPC_SEND==3 && IPC_RECEIVE==4 && IPC_DEPTH==8,"Regression image ABI");
extern const unsigned char ipc_test_boot_receive[],ipc_test_receive[],ipc_test_receive_end[];
extern const unsigned char ipc_test_boot_send[],ipc_test_send[],ipc_test_send_end[];
extern const unsigned char ipc_test_peer_send[],ipc_test_peer_receive[],ipc_test_peer_end[];
static void require(bool ok) { if(!ok) {kernel_panic("Phase8G IPC lifecycle fixture");} }
static void wait_state(struct process *p,bool completed,unsigned int waiters)
{
    uint64_t deadline=kernel_ticks()+300;
    for(;;) {
        struct ipc_stats s;irq_state flags=arch_irq_save();ipc_snapshot(&s);
        struct page_mapping m;require(vmm_user_query(p->cr3,USER_DATA,&m));
        volatile uint64_t *data=(volatile uint64_t *)(boot_info.hhdm+m.physical);
        bool ready=completed ? data[0x218/8]==1 && s.waiters==waiters : s.waiters==waiters;
        arch_irq_restore(flags);if(ready) {return;}
        require(kernel_ticks()<deadline && !p->terminated);thread_yield();
    }
}
void ipc_lifecycle_test(void)
{
    uint64_t baseline=pmm_free_count();unsigned int processes=process_live_count(),threads=thread_live_count();
    for(unsigned int mode=0;mode<4;++mode) {
        bool sending=mode&1,cancel=mode&2;
        struct process *p=process_create(),*q=process_create();require(p && q);
        p->parent_pid=q->parent_pid=UINT64_MAX; /* fixture holds records through cancellation */
        struct { struct ipc_pair pair; unsigned char gap[48]; struct ipc_message message; } data={.message={.version=IPC_VERSION,.type=19,.length=1,.data={0x8}}};
        const unsigned char *start=sending ? ipc_test_boot_send : ipc_test_boot_receive;
        const unsigned char *entry=sending ? ipc_test_send : ipc_test_receive;
        const unsigned char *end=sending ? ipc_test_send_end : ipc_test_receive_end;
        require(process_map(p,USER_DATA,true,false,&data,sizeof(data)) && process_map(p,USER_CODE,false,true,start,(unsigned int)(end-start)));
        require(thread_create_user(p,USER_CODE)!=0);
        wait_state(p,false,1);
        irq_state flags=arch_irq_save();
        require(ipc_move(p,q,p->ipc[1].token));
        for(unsigned int i=1;i<PROCESS_THREADS;++i) {require(thread_create_user(p,USER_CODE+(uint64_t)(entry-start))!=0);}
        arch_irq_restore(flags);wait_state(p,false,PROCESS_THREADS);
        if(cancel) {
            flags=arch_irq_save();
            /* Include outstanding I/O: capabilities close at cancellation request,
             * then final address-space teardown waits for the worker guard. */
            p->io_references=1;process_terminate(p);
            require(p->termination_pending && !p->terminated && !p->ipc[0].token);
            p->io_references=0;process_terminate(p);arch_irq_restore(flags);
        }
        _Alignas(8) unsigned char peer_data[0x220]={0};
        *(uint64_t *)peer_data=q->inherited_ipc;
        *(struct ipc_message *)(peer_data+64)=data.message;
        *(uint64_t *)(peer_data+0x200)=cancel ? (sending ? IPC_DEPTH+1 : 1) : (sending ? IPC_DEPTH+PROCESS_THREADS : PROCESS_THREADS);
        const unsigned char *peer=sending ? ipc_test_peer_receive : ipc_test_peer_send;
        require(process_map(q,USER_DATA,true,false,peer_data,sizeof(peer_data)) && process_map(q,USER_CODE,false,true,peer,(unsigned int)(ipc_test_peer_end-peer)));
        require(thread_create_user(q,USER_CODE)!=0);wait_state(q,true,0);
        struct page_mapping m;require(vmm_user_query(q->cr3,USER_DATA,&m));
        int64_t result=((int64_t *)(boot_info.hhdm+m.physical))[0x210/8];
        require(result==(cancel ? -SEYRIX_ERR_PIPE : 0));
        flags=arch_irq_save();process_terminate(p);process_terminate(q);p->parent_pid=q->parent_pid=0;thread_reap();process_reap();
        struct ipc_stats s;ipc_snapshot(&s);require(!s.endpoints && !s.handles && !s.messages && !s.waiters);
        require(pmm_free_count()==baseline && process_live_count()==processes && thread_live_count()==threads);arch_irq_restore(flags);
    }
    log_text("PASS: Phase8G eight real Ring3 send/receive waiters, wake-all, forced cancellation, deferred I/O cleanup and exact PMM/process/thread recovery.\n");
}
