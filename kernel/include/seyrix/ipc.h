#ifndef SEYRIX_IPC_H
#define SEYRIX_IPC_H
#include <seyrix/ipc_abi.h>
#include <stdbool.h>
struct process;
struct syscall_frame;
/* Callers serialize with IF clear. Tokens never authorize outside owner table. */
struct ipc_handle { uint64_t token; uint32_t endpoint, side; };
bool ipc_owned(struct process *, uint64_t);
/* Combined graphics wait helpers. Callers hold IF clear across probe,
 * registration and the scheduler's atomic block. Probe returns 1 when a
 * message is queued, 0 when it would block, or a negative Seyrix error. */
int64_t ipc_wait_probe(struct process *, uint64_t);
int64_t ipc_wait_register(struct process *, uint64_t, uint64_t thread_id);
void ipc_wait_unregister(uint64_t thread_id);
bool ipc_move(struct process *parent, struct process *child, uint64_t);
void ipc_cleanup(struct process *);
void ipc_snapshot(struct ipc_stats *);
void ipc_report(void);
void ipc_lifecycle_test(void);
int64_t ipc_syscall(struct syscall_frame *, struct process *);
#endif
