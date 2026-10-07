#include <stddef.h>
#include <seyrix/cpu.h>
#include <seyrix/panic.h>
#include <seyrix/framebuffer.h>
#if SEYRIX_EARLY_FB && SEYRIX_DESCRIPTOR_STOP
#define DC(n) framebuffer_descriptor_checkpoint(n)
#else
#define DC(n) ((void)0)
#endif

struct table_pointer { uint16_t limit; uint64_t base; } __attribute__((packed));
struct tss64 {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3, iomap;
} __attribute__((packed));
_Static_assert(sizeof(struct tss64) == 104, "TSS layout");
_Static_assert(offsetof(struct tss64, ist) == 36, "TSS IST offset");
/* User code/data: 3/4; SYSRET data/code: 5/6; TSS: 7/8. */
static uint64_t gdt[9] __attribute__((aligned(16))) = {
    0, UINT64_C(0x00af9a000000ffff), UINT64_C(0x00cf92000000ffff), UINT64_C(0x00affa000000ffff), UINT64_C(0x00cff2000000ffff),
    UINT64_C(0x00cff2000000ffff), UINT64_C(0x00affa000000ffff), 0, 0
};
static struct tss64 tss;
struct syscall_gs { uint64_t stack, user_rsp; };
static struct syscall_gs syscall_gs;
static void syscall_gs_update(uint64_t top)
{
    syscall_gs.stack = top;
    uint64_t base = (uint64_t)&syscall_gs;
    DC(9);
    __asm__ volatile("wrmsr" : : "c"(UINT32_C(0xc0000102)), "a"((uint32_t)base), "d"((uint32_t)(base >> 32)) : "memory");
    DC(10);
}
static uint8_t emergency_stacks[3][16384] __attribute__((aligned(4096)));
extern void arch_load_gdt(const struct table_pointer *pointer);

void arch_gdt_init(void)
{
    DC(1);
    struct table_pointer pointer = { sizeof(gdt) - 1, (uint64_t)gdt }, observed;
    if (((gdt[3] >> 45) & 3) != 3 || ((gdt[4] >> 45) & 3) != 3 ||
        !(gdt[3] & (UINT64_C(1) << 53)) || (gdt[3] & (UINT64_C(1) << 54))) { kernel_panic("User GDT validation"); }
    DC(2);
    arch_load_gdt(&pointer);
    __asm__ volatile ("sgdt %0" : "=m"(observed));
    uint16_t cs, ss;
    __asm__ volatile ("mov %%cs, %0; mov %%ss, %1" : "=r"(cs), "=r"(ss));
    if (observed.base != pointer.base || observed.limit != pointer.limit || cs != 8 || ss != 16) {
        kernel_panic("GDT verification failed");
    }
}

void arch_tss_init(void)
{
    DC(11);
    tss.iomap = sizeof(tss); /* No I/O permission bitmap. */
    for (unsigned int i = 0; i < 3; ++i) {
        tss.ist[i] = (uint64_t)&emergency_stacks[i][sizeof(emergency_stacks[i])];
    }
    __asm__ volatile ("mov %%rsp, %0" : "=r"(tss.rsp[0]));
    syscall_gs_update(tss.rsp[0]);
    uint64_t base = (uint64_t)&tss;
    gdt[7] = (sizeof(tss) - 1) | ((base & 0xffffff) << 16) |
             (UINT64_C(0x89) << 40) | (((base >> 24) & 0xff) << 56);
    gdt[8] = base >> 32;
    DC(12);
    uint16_t selector = 56, observed;
    DC(13);
    __asm__ volatile ("ltr %1; str %0" : "=r"(observed) : "r"(selector) : "memory");
    DC(14);
    if (observed != selector) {
        kernel_panic("TSS verification failed");
    }
}

void arch_set_exception_stacks(uint64_t df, uint64_t nmi, uint64_t mc, uint64_t rsp0)
{
    tss.ist[0] = df;
    tss.ist[1] = nmi;
    tss.ist[2] = mc;
    tss.rsp[0] = rsp0;
}

struct idt_gate {
    uint16_t offset_low, selector;
    uint8_t ist, attributes;
    uint16_t offset_middle;
    uint32_t offset_high, reserved;
} __attribute__((packed));
_Static_assert(sizeof(struct idt_gate) == 16, "IDT gate layout");
static struct idt_gate idt[256] __attribute__((aligned(16)));
#if SEYRIX_EARLY_FB && SEYRIX_DESCRIPTOR_STOP
static struct idt_gate diagnostic_idt[256] __attribute__((aligned(16)));
#else
#define diagnostic_idt idt
#endif
extern void (*const arch_exception_stubs[256])(void);

void arch_diagnostic_idt_init(void)
{
#if SEYRIX_EARLY_FB
    DC(7);
    /* GDT is now owned, but LTR/WRMSR have not run. No IST requires a TSS. */
    for (unsigned int i=0;i<256;++i) {
        uint64_t address=(uint64_t)arch_exception_stubs[i];
        diagnostic_idt[i]=(struct idt_gate){.offset_low=(uint16_t)address,.selector=8,
            .attributes=0x8e,.offset_middle=(uint16_t)(address>>16),
            .offset_high=(uint32_t)(address>>32)};
    }
    struct table_pointer pointer={sizeof(diagnostic_idt)-1,(uint64_t)diagnostic_idt};
    __asm__ volatile("lidt %0" : : "m"(pointer) : "memory");
    DC(8);
#if SEYRIX_TEST_MODE == 2
    __asm__ volatile("ud2"); /* Explicit diagnostic fault test before TSS. */
#endif
#endif
}

void arch_idt_init(void)
{
    DC(15);
    for (unsigned int i = 0; i < 256; ++i) {
        uint64_t address = (uint64_t)arch_exception_stubs[i];
        idt[i] = (struct idt_gate){
            .offset_low = (uint16_t)address, .selector = 8,
            .ist = i == 8 ? 1 : i == 2 ? 2 : i == 18 ? 3 : 0,
            .attributes = i == 128 ? 0xee : 0x8e, .offset_middle = (uint16_t)(address >> 16),
            .offset_high = (uint32_t)(address >> 32), .reserved = 0
        };
    }
    DC(16);
    struct table_pointer pointer = { sizeof(idt) - 1, (uint64_t)idt }, observed;
    DC(17);
    __asm__ volatile ("lidt %1; sidt %0" : "=m"(observed) : "m"(pointer) : "memory");
    DC(18);
    DC(19);
    if (observed.base != pointer.base || observed.limit != pointer.limit) {
        kernel_panic("IDT verification failed");
    }
#if SEYRIX_EARLY_FB && SEYRIX_DESCRIPTOR_STOP
    struct table_pointer gdtr;
    uint16_t tr, cs, ss;
    __asm__ volatile("sgdt %0; str %1; mov %%cs,%2; mov %%ss,%3"
                     : "=m"(gdtr), "=r"(tr), "=r"(cs), "=r"(ss));
    if (gdtr.base != (uint64_t)gdt || gdtr.limit != sizeof(gdt)-1 ||
        tr != 56 || cs != 8 || ss != 16 || ((gdt[7] >> 40) & 15) != 11 ||
        tss.iomap != sizeof(tss)) {
        kernel_panic("Descriptor probe final validation failed");
    }
#endif
    DC(20);
}

void arch_set_rsp0(uint64_t top) { tss.rsp[0] = top; syscall_gs_update(top); }
uint64_t arch_get_rsp0(void) { return tss.rsp[0]; }
