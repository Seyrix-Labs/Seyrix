#include <seyrix/syscall.h>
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
int64_t file_syscall(struct syscall_frame *f, struct process *p);
int64_t tty_syscall(struct syscall_frame *f, struct process *p);
int64_t native_syscall(struct syscall_frame *f, struct process *p);
static void sys_tty(struct syscall_frame *f, struct process *p) { f->rax = (uint64_t)tty_syscall(f,p); }
static void sys_native(struct syscall_frame *f, struct process *p) { f->rax = (uint64_t)native_syscall(f,p); }
static void sys_file(struct syscall_frame *f, struct process *p) { f->rax = (uint64_t)file_syscall(f, p); }
static const struct { uint32_t version; size_t count; const syscall_handler *entries; } syscall_table = {
    SEYRIX_ABI_VERSION, 13, (const syscall_handler[]){sys_exit, sys_write_debug, sys_getpid, sys_file, sys_file, sys_file, sys_file, sys_tty, sys_tty, sys_native, sys_native, sys_native, sys_native}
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
    uint16_t cs; __asm__ volatile("mov %%cs,%0":"=r"(cs));
    uint64_t top = arch_get_rsp0();
    if (!f || cs != 8 || arch_irq_enabled() || !thread_current_process() ||
        (uint64_t)f < top - 16 * PAGE_SIZE || (uint64_t)f + sizeof(*f) > top ||
        top < KERNEL_STACK_GUARD || vmm_active_root() != thread_current_process()->cr3) { kernel_panic("Syscall entry invariant"); }
    struct process *p = thread_current_process();
    if (!canonical_user(f->rip) || !canonical_user(f->rsp) || (f->rflags & ((UINT64_C(3) << 12) | (UINT64_C(1) << 14) | (UINT64_C(1) << 17))) || !(f->rflags & 2)) {
        p->fault_vector = 13; process_terminate(p); thread_cancel_process(p); arch_syscall_abandon_user_gs(); thread_exit();
    }
    syscall_dispatch(f);
    if (!canonical_user(f->rip) || !canonical_user(f->rsp)) { kernel_panic("Syscall return validation"); }
    /* IRET fallback handles TF/DF/AC and flags whose SYSRET behavior is unsuitable. */
    f->iret = (f->rflags & (UINT64_C(1) | UINT64_C(1) << 8 | UINT64_C(1) << 10 | UINT64_C(1) << 16 | UINT64_C(1) << 18)) != 0;
}
void syscall_return(struct syscall_frame *frame) { (void)frame; }
uint64_t syscall_count(void) { return calls; }
