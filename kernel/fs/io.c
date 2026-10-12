#include <seyrix/vfs.h>
#include <seyrix/scheduler.h>
#include <seyrix/syscall.h>
#include <seyrix/sync.h>
#include <seyrix/process.h>
/* Syscalls retain IF-clear and active GS. Only disk work moves to an ordinary
 * kernel worker; usercopy and descriptor mutations stay in the caller. */
struct request { int64_t (*operation)(void *); void *argument; int64_t result; uint64_t waiter; bool done; };
static bool busy;
static void worker(void *argument)
{
    struct request *r=argument;
    r->result=r->operation(r->argument);
    (void)arch_irq_save(); r->done=true; (void)thread_wake(r->waiter); thread_exit();
}
int64_t vfs_io(int64_t (*operation)(void *), void *argument)
{
    irq_state flags=arch_irq_save();
    if (busy) { arch_irq_restore(flags); return -SEYRIX_ERR_BUSY; }
    busy=true;
    struct process *owner=thread_current_process();
    if(owner) {
        if(owner->io_references==UINT32_MAX) { busy=false; arch_irq_restore(flags); return -SEYRIX_ERR_BUSY; }
        ++owner->io_references;
    }
    if (flags & 512) {
        arch_irq_restore(flags); int64_t result=operation(argument);
        (void)arch_irq_save(); busy=false; if(owner) { --owner->io_references; } arch_irq_restore(flags); return result;
    }
    struct request r={.operation=operation,.argument=argument,.waiter=thread_current_id()};
    if (!thread_create(worker,&r)) { busy=false; if(owner) { --owner->io_references; } return -SEYRIX_ERR_NOMEM; }
    while (!r.done) { arch_syscall_block(); }
    thread_reap(); busy=false; if(owner) { --owner->io_references; } return r.result;
}
