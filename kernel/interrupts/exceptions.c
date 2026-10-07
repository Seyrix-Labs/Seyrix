#include <seyrix/process.h>
#include <seyrix/arch.h>
#include <seyrix/cpu.h>
#include <seyrix/log.h>
#include <seyrix/framebuffer.h>
#include <stddef.h>

_Static_assert(offsetof(struct exception_frame, vector) == 120, "Assembly register frame");
_Static_assert(offsetof(struct exception_frame, rsp) == 160, "Long-mode saved stack");
_Static_assert(sizeof(struct exception_frame) == 176, "Assembly exception frame size");

static const char *const names[32] = {
    "Divide error", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range",
    "Invalid opcode", "Device unavailable", "Double fault", "Reserved",
    "Invalid TSS", "Segment not present", "Stack segment fault", "General protection",
    "Page fault", "Reserved", "x87 floating point", "Alignment check", "Machine check",
    "SIMD floating point", "Virtualization", "Control protection", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved", "Hypervisor injection",
    "VMM communication", "Security", "Reserved"
};
static volatile unsigned int handling;

_Noreturn void exception_dispatch(const struct exception_frame *f)
{
    arch_disable_interrupts();
    if ((f->cs & 3) == 3 && f->vector != 2 && f->vector != 8 && f->vector != 18) { process_fault(f); }
    if (handling != 0) {
        framebuffer_probe_failure((uint32_t)f->vector | UINT32_C(0x80000000),true);
        (void)arch_serial_write("Nested exception; halting.\n");
        arch_halt();
    }
    handling = 1;
    framebuffer_probe_failure((uint32_t)f->vector,true);
    log_text("SEYRIX EXCEPTION: ");
    log_text(f->vector < 32 ? names[f->vector] : "Unexpected interrupt");
    log_text("\n");
    log_hex("Vector: ", f->vector);
    log_hex("Error code (CPU or synthetic zero): ", f->error);
    log_hex("RIP: ", f->rip); log_hex("CS: ", f->cs);
    log_hex("RFLAGS: ", f->rflags); log_hex("RSP: ", f->rsp); log_hex("SS: ", f->ss);
    log_hex("RAX: ", f->rax); log_hex("RBX: ", f->rbx); log_hex("RCX: ", f->rcx);
    log_hex("RDX: ", f->rdx); log_hex("RSI: ", f->rsi); log_hex("RDI: ", f->rdi);
    log_hex("RBP: ", f->rbp); log_hex("R8: ", f->r8); log_hex("R9: ", f->r9);
    log_hex("R10: ", f->r10); log_hex("R11: ", f->r11); log_hex("R12: ", f->r12);
    log_hex("R13: ", f->r13); log_hex("R14: ", f->r14); log_hex("R15: ", f->r15);
    if (f->vector == 14) {
        uint64_t cr2;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        log_hex("CR2: ", cr2);
    }
    log_text("Unhandled kernel exception; halting CPU.\n");
    arch_halt();
}
