#ifndef SEYRIX_SYSCALL_H
#define SEYRIX_SYSCALL_H
#include <stdint.h>
struct syscall_frame { uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rbp,rdi,rsi,rdx,rcx,rbx,rax,rip,rflags,rsp,iret; };
_Static_assert(sizeof(struct syscall_frame)==152, "Assembly syscall saved-frame layout");
void arch_syscall_init(void);
uint64_t arch_syscall_user_gs_base(void);
void arch_syscall_abandon_user_gs(void);
/* IF-clear syscall suspension; restores active syscall GS before returning. */
void arch_syscall_block(void);
void syscall_dispatch(struct syscall_frame *frame);
void process_syscall_enter(struct syscall_frame *frame);
void syscall_return(struct syscall_frame *frame);
uint64_t syscall_count(void);
void syscall_worker_lifetime_test(void);
#endif
