#include <seyrix/process.h>
#include <seyrix/panic.h>

/* The physical preflight image has no user process or syscall runtime.
 * These fail-closed stubs satisfy shared interrupt/scheduler objects. */
void process_reap(void) { }
void process_irq_check(const struct exception_frame *frame) { (void)frame; }
void process_gateway(struct exception_frame *frame)
{
    (void)frame;
    kernel_panic("Disabled syscall gateway reached in USB physical preflight");
}
_Noreturn void process_fault(const struct exception_frame *frame)
{
    (void)frame;
    kernel_panic("User process fault reached in USB physical preflight");
}
