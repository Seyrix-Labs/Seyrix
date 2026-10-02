#include <calyx/arch.h>
#include <calyx/panic.h>

_Noreturn void kernel_panic(const char *reason)
{
    arch_disable_interrupts();
    (void)arch_serial_write("CALYX PANIC: ");
    (void)arch_serial_write(reason);
    (void)arch_serial_write("\n");
    arch_halt();
}
