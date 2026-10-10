#include <seyrix/boot_checkpoint.h>
#include <seyrix/arch.h>
#include <seyrix/panic.h>
#include <seyrix/framebuffer.h>

_Noreturn void kernel_panic(const char *reason)
{
    arch_disable_interrupts();
    boot_checkpoint_panic();
#if SEYRIX_EARLY_FB
    uint32_t code=UINT32_C(2166136261);
    for (const char *p=reason;*p;++p) { code=(code^(uint8_t)*p)*UINT32_C(16777619); }
    framebuffer_probe_failure(code,false);
#endif
    (void)arch_serial_write("SEYRIX PANIC: ");
    (void)arch_serial_write(reason);
    (void)arch_serial_write("\n");
    arch_halt();
}
