#include <seyrix/syscall.h>
#include <seyrix/graphics.h>
#include <seyrix/display.h>
#include <seyrix/abi.h>
#include <seyrix/process.h>
#include <seyrix/scheduler.h>
#include <seyrix/usercopy.h>
#include <seyrix/log.h>
#include <seyrix/vmm.h>
#include <seyrix/panic.h>
#include <seyrix/sync.h>
#include <seyrix/pmm.h>
#include <seyrix/log.h>
#include <stddef.h>
#include <seyrix/tty.h>
#include <seyrix/framebuffer.h>
#include <seyrix/nvme.h>
#include <seyrix/storage.h>
#include <seyrix/ahci.h>
#include <seyrix/vfs.h>
#include <seyrix/power.h>
#include <seyrix/time.h>
#ifdef SEYRIX_REGRESSION
static struct process *diagnostic_cancel_owner;
static struct process *stack_cancel_owner;
struct stack_cancel_request { struct process *owner; uint64_t sentinel; };
static int64_t stack_cancel_work(void *argument)
{
    struct stack_cancel_request *r = argument;
    irq_state flags = arch_irq_save(); process_terminate(r->owner);
    if (!r->owner->io_references || r->owner->terminated || !r->owner->termination_pending) { kernel_panic("VFS worker stack pin"); }
    arch_irq_restore(flags); thread_yield();
    if (r->sentinel != UINT64_C(0x8d123456)) { kernel_panic("Blocked syscall stack changed"); }
    r->sentinel = UINT64_C(0x8dabcdef); return 0x8d;
}
static bool diagnostic_cancel_checkpoint(void)
{
    if (!diagnostic_cancel_owner) { return false; }
    irq_state flags = arch_irq_save();
    struct process *p = diagnostic_cancel_owner;
    process_terminate(p);
    if (!p->io_references || p->terminated || !p->termination_pending) { kernel_panic("Diagnostic worker lifetime pin"); }
    arch_irq_restore(flags); return true;
}
#else
static bool diagnostic_cancel_checkpoint(void) { return false; }
#endif
static void sys_mount(struct syscall_frame *f,struct process *p)
{
    if (!process_has_capability(p, PROCESS_CAP_MOUNT)) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_ACCESS; return; }
    if (!f->rdi) { f->rax=(uint64_t)(int64_t)vfs_unmount(); return; }
    char device[BLOCK_NAME],path[VFS_PATH_MAX];
    for (unsigned int field=0;field<2;++field) {
        char *dst=field ? path : device; unsigned int limit=field ? sizeof(path) : sizeof(device);
        uint64_t address=field ? f->rsi : f->rdi; bool ended=false;
        for (unsigned int i=0;i<limit;++i) {
            if (address>UINT64_MAX-i || !usercopy_from(dst+i,address+i,1)) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_FAULT; return; }
            if (!dst[i]) { ended=true; break; }
        }
        if (!ended) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_NAMETOOLONG; return; }
    }
    f->rax=(uint64_t)(int64_t)vfs_mount_block(device,path);
}
static uint64_t calls;
static const uint32_t syscall_table_version = SEYRIX_ABI_VERSION;
static bool canonical_user(uint64_t p) { return p >= USER_MIN && p < USER_END && p <= UINT64_C(0x00007fffffffffff); }
typedef void (*syscall_handler)(struct syscall_frame *, struct process *);
static void sys_exit(struct syscall_frame *f, struct process *p)
{
    p->exit_status = (int64_t)f->rdi; process_terminate(p); thread_cancel_process(p); arch_syscall_abandon_user_gs(); thread_exit();
}
static void sys_write_debug(struct syscall_frame *f, struct process *p)
{
    uint64_t length = f->rsi;
    if (length > 256) { f->rax = (uint64_t)-(int64_t)SEYRIX_ERR_INVAL; return; }
    char buffer[257];
    if (!usercopy_from(buffer, f->rdi, (size_t)length)) { f->rax = (uint64_t)-(int64_t)SEYRIX_ERR_FAULT; return; }
    buffer[length] = 0; log_text("USER: "); log_text(buffer); log_text("\n"); f->rax = length;
    if (p->stdio) { tty_write(buffer,(size_t)length); tty_write("\n",1); }
    (void)p;
}
static void sys_getpid(struct syscall_frame *f, struct process *p) { f->rax = p->pid; }
static bool storage_test_busy,storage_test_done,storage_test_pass;
static uint64_t storage_test_waiter;
static void storage_test_worker(void *argument)
{
    (void)argument;
    bool passed=diagnostic_cancel_checkpoint() ? false : storage_readtest();
    (void)arch_irq_save();
    storage_test_pass=passed; storage_test_done=true;
    (void)thread_wake(storage_test_waiter);
    /* Publish completion and terminate atomically before the waiter reaps. */
    thread_exit();
}
static void sys_storage_info(struct syscall_frame *f, struct process *p)
{
    if (!process_has_capability(p, PROCESS_CAP_DIAGNOSTICS)) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_ACCESS; return; }
#ifdef SEYRIX_REGRESSION
    if (stack_cancel_owner == p) {
        struct stack_cancel_request r = {p, UINT64_C(0x8d123456)};
        int64_t result = vfs_io(stack_cancel_work, &r);
        if (result != 0x8d || r.sentinel != UINT64_C(0x8dabcdef) || p->io_references || !p->termination_pending) { kernel_panic("VFS worker cancellation unwind"); }
        f->rax = 0; return;
    }
#endif
    if (!f->rdi) { storage_report(); f->rax=0; return; }
    if (f->rdi==2) { ahci_diagnostic_report(); f->rax=0; return; }
    if (f->rdi!=1) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_INVAL; return; }
    if (storage_test_busy || p->io_references == UINT32_MAX) {
        const char message[]="READ TEST FAIL: another read test is running\n";
        tty_write(message,sizeof(message)-1); f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_INVAL; return;
    }
    storage_test_busy=true; storage_test_done=false; storage_test_waiter=thread_current_id();
    ++p->io_references;
    if (!thread_create(storage_test_worker,0)) {
        storage_test_busy=false; --p->io_references;
        const char message[]="READ TEST FAIL: worker thread allocation failed\n";
        tty_write(message,sizeof(message)-1);
        f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_INVAL; return;
    }
    while (!storage_test_done) { arch_syscall_block(); }
    thread_reap(); storage_test_busy=false; --p->io_references;
    f->rax=storage_test_pass ? 0 : (uint64_t)-(int64_t)SEYRIX_ERR_INVAL;
}
int64_t file_syscall(struct syscall_frame *f, struct process *p);
int64_t tty_syscall(struct syscall_frame *f, struct process *p);
int64_t native_syscall(struct syscall_frame *f, struct process *p);
static void sys_tty(struct syscall_frame *f, struct process *p) { f->rax = (uint64_t)tty_syscall(f,p); }
static void sys_native(struct syscall_frame *f, struct process *p) { f->rax = (uint64_t)native_syscall(f,p); }
static void sys_file(struct syscall_frame *f, struct process *p) { f->rax = (uint64_t)file_syscall(f, p); }
static void sys_graphics(struct syscall_frame *f, struct process *p) { f->rax=(uint64_t)graphics_syscall(f,p); }
static void sys_display(struct syscall_frame *f, struct process *p) { f->rax=(uint64_t)display_syscall(f,p); }
static void sys_ipc(struct syscall_frame *f, struct process *p) { f->rax=(uint64_t)ipc_syscall(f,p); }
static void sys_memory(struct syscall_frame *f, struct process *p)
{
    if (f->rdi == SEYRIX_MEMORY_ALLOC) {
        uint64_t address = 0;
        if (!process_region_allocate(p, f->rsi, &address)) {
            f->rax = (uint64_t)-(int64_t)SEYRIX_ERR_NOMEM; return;
        }
        f->rax = address; return;
    }
    if (f->rdi == SEYRIX_MEMORY_FREE) {
        f->rax = process_region_free(p, f->rsi) ? 0 : (uint64_t)-(int64_t)SEYRIX_ERR_INVAL;
        return;
    }
    f->rax = (uint64_t)-(int64_t)SEYRIX_ERR_INVAL;
}
static bool console_test_busy,console_test_done;
static uint64_t console_test_waiter;
static void console_test_worker(void *argument)
{
    (void)argument;
    if (!diagnostic_cancel_checkpoint()) { console_benchmark(); }
    (void)arch_irq_save();
    console_test_done=true; (void)thread_wake(console_test_waiter); thread_exit();
}
static void sys_console_bench(struct syscall_frame *f, struct process *p)
{
    if (!process_has_capability(p, PROCESS_CAP_DIAGNOSTICS)) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_ACCESS; return; }
    if (console_test_busy || p->io_references == UINT32_MAX) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_BUSY; return; }
    console_test_busy=true; console_test_done=false; console_test_waiter=thread_current_id();
    ++p->io_references;
    if (!thread_create(console_test_worker,0)) { console_test_busy=false; --p->io_references; f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_NOMEM; return; }
    while (!console_test_done) { arch_syscall_block(); }
    thread_reap(); console_test_busy=false; --p->io_references; f->rax=0;
}
static int64_t power_work(void *argument)
{
    if (!arch_irq_enabled()) { kernel_panic("Power worker requires enabled interrupts"); }
    uint64_t operation=*(uint64_t *)argument; return power_request(operation==2,operation==3);
}
static void sys_power(struct syscall_frame *f,struct process *p)
{
    if (!process_has_capability(p, PROCESS_CAP_POWER)) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_ACCESS; return; }
    if(f->rdi==0){power_status();f->rax=0;return;}
    if(f->rdi>3){f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_INVAL;return;}
    uint64_t operation=f->rdi; f->rax=(uint64_t)vfs_io(power_work,&operation);
}
static void sys_fs(struct syscall_frame *f,struct process *p)
{
    if (f->rax==SEYRIX_SYS_FS_CONTROL && !process_has_capability(p, PROCESS_CAP_FS_ADMIN)) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_ACCESS; return; }
    if (f->rax==SEYRIX_SYS_FS_CONTROL && f->rdi==3) { f->rax=(uint64_t)(int64_t)vfs_sync(); return; }
    uint64_t address=f->rax==SEYRIX_SYS_FS_CONTROL ? f->rsi : f->rdi;
    char path[VFS_PATH_MAX]; bool ended=false;
    for (unsigned int i=0;i<sizeof(path);++i) {
        if (address>UINT64_MAX-i || !usercopy_from(path+i,address+i,1)) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_FAULT; return; }
        if (!path[i]) { ended=true; break; }
    }
    if (!ended) { f->rax=(uint64_t)-(int64_t)SEYRIX_ERR_NAMETOOLONG; return; }
    int result;
    if (f->rax==SEYRIX_SYS_FS_CONTROL) {
        result=f->rdi==1 || f->rdi==2 ? vfs_test_volume(path,f->rdi==1) : -SEYRIX_ERR_INVAL;
    } else {
        enum vfs_change op=f->rax==SEYRIX_SYS_CREATE ? VFS_CREATE : f->rax==SEYRIX_SYS_MKDIR ? VFS_MKDIR :
            f->rax==SEYRIX_SYS_REMOVE ? VFS_REMOVE : VFS_TRUNCATE;
        result=vfs_change_path(path,op,f->rsi);
    }
    f->rax=(uint64_t)(int64_t)result;
}
static const struct { uint32_t version; size_t count; const syscall_handler *entries; } syscall_table = {
    SEYRIX_ABI_VERSION, 27, (const syscall_handler[]){sys_exit, sys_write_debug, sys_getpid, sys_file, sys_file, sys_file, sys_file, sys_tty, sys_tty, sys_native, sys_native, sys_native, sys_native, sys_storage_info,sys_mount,sys_console_bench,sys_power,sys_fs,sys_fs,sys_fs,sys_fs,sys_fs,sys_graphics,sys_ipc,sys_native,sys_memory,sys_display}
};
void syscall_dispatch(struct syscall_frame *f)
{
    struct process *p = thread_current_process();
    if (arch_syscall_user_gs_base() != 0) {
        process_terminate(p); thread_cancel_process(p); arch_syscall_abandon_user_gs(); thread_exit();
    }
    if (!p || p->terminated) { kernel_panic("Syscall without live process"); }
#ifdef SEYRIX_REGRESSION
    if (!calls) {
        process_memory_usercopy_test(p);
        uint64_t writable = UINT64_MAX, executable = UINT64_MAX;
        for (unsigned int i = 0; i < p->mappings; ++i) {
            struct page_mapping mapping;
            if (vmm_user_query(p->cr3, p->owned[i].address, &mapping)) {
                if (mapping.writable && writable == UINT64_MAX) { writable = p->owned[i].address; }
                if (mapping.executable && executable == UINT64_MAX) { executable = p->owned[i].address; }
            }
        }
        unsigned char value = 0x5a, observed = 0, original = 0;
        if (writable == UINT64_MAX || executable == UINT64_MAX || !usercopy_from(&original, writable, 1) ||
            !usercopy_to(writable, &value, 1) ||
            !usercopy_from(&observed, writable, 1) || observed != value || usercopy_to(executable, &value, 1)) { kernel_panic("User-copy permission self-test"); }
        value = original; if (!usercopy_to(writable, &value, 1)) { kernel_panic("User-copy restoration"); }
        log_text("PASS: Phase5A user-copy writable and executable permissions verified.\n");
        log_text("PASS: Phase5A SYSCALL observed from CPL3 with trusted TSS kernel stack and active process CR3.\n");
        log_text("PASS: Phase5A independently linked ELF reached native syscall dispatch.\n");
    }
#endif
    ++calls; ++p->entries;
    if (syscall_table.version != syscall_table_version || syscall_table.version != SEYRIX_ABI_VERSION || f->rax >= syscall_table.count) {
        f->rax = (uint64_t)-(int64_t)SEYRIX_ERR_NOSYS; return;
    }
    syscall_table.entries[f->rax](f, p);
}
void process_syscall_enter(struct syscall_frame *f)
{
    uint16_t cs; uint64_t live_flags;
    __asm__ volatile("mov %%cs,%0; pushfq; popq %1":"=r"(cs),"=r"(live_flags));
    uint64_t top = arch_get_rsp0();
    if (!f || cs != 8 || (live_flags & UINT64_C(0x40400)) || arch_irq_enabled() || !thread_current_process() ||
        (uint64_t)f < top - 16 * PAGE_SIZE || (uint64_t)f + sizeof(*f) > top ||
        top < KERNEL_STACK_GUARD || vmm_active_root() != thread_current_process()->cr3) { kernel_panic("Syscall entry invariant"); }
    struct process *p = thread_current_process();
    if (!canonical_user(f->rip) || !canonical_user(f->rsp) || (f->rflags & ((UINT64_C(3) << 12) | (UINT64_C(1) << 14) | (UINT64_C(1) << 17))) || !(f->rflags & 2)) {
        p->fault_vector = 13; process_terminate(p); thread_cancel_process(p); arch_syscall_abandon_user_gs(); thread_exit();
    }
    syscall_dispatch(f);
    if(p->termination_pending) { process_terminate(p); arch_syscall_abandon_user_gs(); thread_exit(); }
    if (!canonical_user(f->rip) || !canonical_user(f->rsp)) { kernel_panic("Syscall return validation"); }
    /* IRET fallback handles TF/DF/AC and flags whose SYSRET behavior is unsuitable. */
    f->iret = (f->rflags & (UINT64_C(1) | UINT64_C(1) << 8 | UINT64_C(1) << 10 | UINT64_C(1) << 16 | UINT64_C(1) << 18)) != 0;
}
void syscall_return(struct syscall_frame *frame) { (void)frame; }
uint64_t syscall_count(void) { return calls; }
#ifdef SEYRIX_REGRESSION
void syscall_worker_lifetime_test(void)
{
    uint64_t baseline = pmm_free_count();
    for (unsigned int mode = 0; mode < 4; ++mode) {
        /* Invoke the real native wait; UD2 must never be reached after cancel. */
        unsigned char image[] = {0xb8,0,0,0,0,0xbf,1,0,0,0,0x0f,0x05,0x0f,0x0b};
        image[1] = mode == 1 ? SEYRIX_SYS_CONSOLE_BENCH : SEYRIX_SYS_STORAGE_INFO;
        struct process *p = process_create();
        if (!p || !process_map(p, USER_CODE, false, true, image, sizeof(image))) { kernel_panic("Diagnostic lifetime setup"); }
        p->stdio = true; p->capabilities = PROCESS_CAP_DIAGNOSTICS;
        if (mode >= 2) { stack_cancel_owner = p; } else { diagnostic_cancel_owner = p; }
        if (!thread_create_user(p, USER_CODE)) { kernel_panic("Diagnostic lifetime thread"); }
        uint64_t deadline = kernel_ticks() + 300;
        while (!p->terminated) {
            if (kernel_ticks() > deadline) { kernel_panic("Diagnostic lifetime timeout"); }
            thread_yield();
        }
        if (p->fault_vector || p->entries != 1 || p->io_references || storage_test_busy || console_test_busy) { kernel_panic("Diagnostic lifetime unwind"); }
        diagnostic_cancel_owner = 0; stack_cancel_owner = 0; thread_reap(); process_reap();
        if (pmm_free_count() != baseline) { kernel_panic("Diagnostic lifetime recovery"); }
    }
    log_text("PASS: Phase8D real blocked diagnostic worker cancellation, busy-state unwind and exact PMM recovery.\n");
    log_text("PASS: Phase8D VFS worker retains cancelled blocked syscall request/argument stacks through yield and repeated exact recovery.\n");
}
#endif
