#include <seyrix/syscall.h>
static __attribute__((noreturn)) void fail(uint64_t code)
{
    __asm__ volatile("mov %0,%%rax; ud2" : : "r"(code) : "rax", "memory");
    __builtin_unreachable();
}
void _start(void)
{
    static char crossing[8192] __attribute__((aligned(4096)));
    static const char message[] = "Hello from Seyrix userspace";
    int64_t pid = seyrix_syscall0(SEYRIX_SYS_GETPID);
    if (pid <= 0) { fail(1); }
    if (seyrix_syscall6(SEYRIX_SYS_GETPID, 123, 456, 789, 1011, 1213, 1415) != pid) { fail(12); }
    if (seyrix_syscall0(999) != -SEYRIX_ERR_NOSYS) { fail(2); }
    if (crossing[0] || crossing[4091] || crossing[8191]) { fail(9); }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, UINT64_C(0xffffffff80000000), 1) != -SEYRIX_ERR_FAULT) { fail(3); }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, UINT64_C(0x50000000), 1) != -SEYRIX_ERR_FAULT) { fail(4); }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, SEYRIX_USER_END - 1, 2) != -SEYRIX_ERR_FAULT) { fail(5); }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, UINT64_MAX - 3, 8) != -SEYRIX_ERR_FAULT) { fail(6); }
    for (unsigned int i = 0; i < sizeof(message) - 1; ++i) { crossing[4092 + i] = message[i]; }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, (uint64_t)&crossing[8191], 2) != -SEYRIX_ERR_FAULT) { fail(8); }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, (uint64_t)&crossing[4092], sizeof(message) - 1) != sizeof(message) - 1) { fail(7); }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, SEYRIX_USER_END, 0) != 0) { fail(10); }
    if (seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG, (uint64_t)message, 257) != -SEYRIX_ERR_INVAL) { fail(11); }
    (void)seyrix_syscall2(SEYRIX_SYS_EXIT, 0, 0);
    for (;;) { __asm__ volatile("ud2"); }
}
