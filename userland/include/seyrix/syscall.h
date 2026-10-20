#ifndef SEYRIX_USER_SYSCALL_H
#define SEYRIX_USER_SYSCALL_H
#include <stdint.h>
#include <seyrix/abi.h>
#ifdef __cplusplus
extern "C" {
#endif
int64_t seyrix_syscall0(uint64_t number);
int64_t seyrix_syscall2(uint64_t number, uint64_t arg0, uint64_t arg1);
int64_t seyrix_syscall6(uint64_t number, uint64_t arg0, uint64_t arg1, uint64_t arg2,
                        uint64_t arg3, uint64_t arg4, uint64_t arg5);
#ifdef __cplusplus
}
#endif
#endif
