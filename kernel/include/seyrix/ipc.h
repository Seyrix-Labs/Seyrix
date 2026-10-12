#ifndef SEYRIX_IPC_H
#define SEYRIX_IPC_H
#include <seyrix/ipc_abi.h>
#include <stdbool.h>
struct process;
struct syscall_frame;
/* Callers serialize with IF clear. Tokens never authorize outside owner table. */
struct ipc_handle { uint64_t token; uint32_t endpoint, side; };
bool ipc_owned(struct process *, uint64_t);
bool ipc_move(struct process *parent, struct process *child, uint64_t);
void ipc_cleanup(struct process *);
void ipc_snapshot(struct ipc_stats *);
void ipc_report(void);
void ipc_lifecycle_test(void);
int64_t ipc_syscall(struct syscall_frame *, struct process *);
#endif
