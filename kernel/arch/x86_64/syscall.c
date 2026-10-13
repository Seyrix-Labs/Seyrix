#include <seyrix/syscall.h>
#include <seyrix/panic.h>
#include <seyrix/scheduler.h>
#define EFER UINT32_C(0xc0000080)
#define STAR UINT32_C(0xc0000081)
#define LSTAR UINT32_C(0xc0000082)
#define FMASK UINT32_C(0xc0000084)
#define GS_BASE UINT32_C(0xc0000101)
#define KERNEL_GS_BASE UINT32_C(0xc0000102)
static void wrmsr(uint32_t msr, uint64_t value) { __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)value), "d"((uint32_t)(value >> 32)) : "memory"); }
void arch_syscall_init(void)
{
    uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(EFER));
    wrmsr(EFER, (((uint64_t)hi << 32) | lo) | 1);
    /* SYSRET selects SS=STAR+8 and CS=STAR+16; use dedicated 2b/33 descriptors. */
    wrmsr(STAR, (UINT64_C(0x23) << 48) | (UINT64_C(0x08) << 32));
    extern void arch_syscall_entry(void); wrmsr(LSTAR, (uint64_t)arch_syscall_entry);
    wrmsr(FMASK, UINT64_C(0x40700)); /* Clear AC, DF, TF and IF for kernel C. */
}
uint64_t arch_syscall_user_gs_base(void)
{
    uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(KERNEL_GS_BASE));
    return ((uint64_t)hi << 32) | lo;
}
void arch_syscall_abandon_user_gs(void) { wrmsr(GS_BASE, 0); }
void arch_syscall_block(void)
{
    __asm__ volatile("swapgs" : : : "memory");
    thread_block_locked();
    __asm__ volatile("swapgs" : : : "memory");
}
