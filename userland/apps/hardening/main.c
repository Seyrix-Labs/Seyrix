#include <seyrix/abi.h>
#include <seyrix/graphics_abi.h>
#include <seyrix/libc.h>
#include <stdint.h>
static int64_t call(uint64_t n,uint64_t op)
{
    uint64_t result;
    __asm__ volatile("syscall":"=a"(result):"a"(n),"D"(op),"S"(0),"d"(0):"rcx","r11","cc","memory");
    return (int64_t)result;
}
int main(void)
{
    uint64_t pid, flags;
    __asm__ volatile("stc; movq $2,%%rax; syscall; pushfq; popq %1":"=a"(pid),"=d"(flags)::"rcx","r11","cc","memory");
    if (!pid || !(flags&1)) { return 1; }
    __asm__ volatile("std; movq $2,%%rax; syscall; pushfq; popq %1; cld":"=a"(pid),"=d"(flags)::"rcx","r11","cc","memory");
    if (!pid || !(flags&1024)) { return 2; }
    __asm__ volatile("clc; movq $2,%%rax; syscall":"=a"(pid)::"rcx","r11","cc","memory");
    if (!pid) { return 3; }
    /* Set AC immediately before entry and clear it before returning to C. */
    __asm__ volatile("pushfq; popq %%rax; orq $0x40000,%%rax; pushq %%rax; popfq; "
        "movq $2,%%rax; syscall; pushfq; popq %1; "
        "pushfq; andq $-262145,(%%rsp); popfq"
        :"=a"(pid),"=d"(flags)::"rcx","r11","cc","memory");
    if (!pid || !(flags&UINT64_C(0x40000)) || !(flags&512)) { return 4; }
    const uint64_t denied[]={SEYRIX_SYS_STORAGE_INFO,SEYRIX_SYS_MOUNT,SEYRIX_SYS_CONSOLE_BENCH,SEYRIX_SYS_POWER,SEYRIX_SYS_FS_CONTROL};
    for (unsigned int i=0;i<sizeof(denied)/sizeof(denied[0]);++i) {
        if (call(denied[i],1)!=-SEYRIX_ERR_ACCESS) { return 10+(int)i; }
    }
    (void)puts("PASS: hardening native CF/DF/SYSRET and unprivileged admin denial.");
    return 0;
}
