#include <calyx/arch.h>
#include <calyx/panic.h>

_Noreturn void kernel_main(void)
{
#ifdef CALYX_TEST_PANIC
    kernel_panic("Phase 0 panic self-test");
#endif
    if (!arch_serial_write("Calyx Kernel\n"
                           "Architecture: x86_64\n"
                           "Kernel initialization started.\n")) {
        kernel_panic("Serial output timed out");
    }
    if (!arch_serial_write("Phase 0 complete; halting CPU.\n")) {
        kernel_panic("Serial output timed out");
    }
    arch_halt();
}
