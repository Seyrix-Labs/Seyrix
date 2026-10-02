#include <stdint.h>
#include <limine.h>
#include <calyx/arch.h>
#include <calyx/panic.h>

__attribute__((used, section(".limine_requests_start")))
static volatile LIMINE_REQUESTS_START_MARKER

__attribute__((used, section(".limine_requests")))
static volatile LIMINE_BASE_REVISION(3)

__attribute__((used, section(".limine_requests_end")))
static volatile LIMINE_REQUESTS_END_MARKER

_Noreturn void kernel_main(void);

_Noreturn void calyx_entry(void)
{
    arch_disable_interrupts();
    if (!arch_serial_init()) {
        kernel_panic("COM1 initialization failed");
    }
    if (!LIMINE_BASE_REVISION_SUPPORTED) {
        kernel_panic("Limine base revision 3 unsupported");
    }
    kernel_main();
}
