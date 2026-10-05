#include <seyrix/arch.h>
#include <seyrix/panic.h>

_Noreturn void kernel_panic(const char *reason)
{
    arch_disable_interrupts();
    (void)arch_serial_write("SEYRIX PANIC: ");
    (void)arch_serial_write(reason);
    (void)arch_serial_write("\n");
    arch_halt();
}
