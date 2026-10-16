#include <seyrix/process.h>
#include <seyrix/panic.h>

/* The reboot verifier has no user process, filesystem, or syscall runtime.
 * Keep the shared interrupt/scheduler objects linkable while failing closed
 * if any disabled user-process entry point is reached. */
void process_reap(void) { }
void process_irq_check(const struct exception_frame *frame) { (void)frame; }
void process_gateway(struct exception_frame *frame)
{
    (void)frame;
    kernel_panic("Disabled syscall gateway reached in read-only USB verifier");
}
_Noreturn void process_fault(const struct exception_frame *frame)
{
    (void)frame;
    kernel_panic("User process fault reached in read-only USB verifier");
}
