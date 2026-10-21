#ifndef SEYRIX_NATIVE_IPC_H
#define SEYRIX_NATIVE_IPC_H
#include <seyrix/ipc_abi.h>
#include <seyrix/syscall.h>
static inline int64_t ipc_pair_create(struct ipc_pair *pair)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_PAIR,0,(uint64_t)pair,0,0,0); }
static inline int64_t ipc_inherited(void)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_INHERITED,0,0,0,0,0); }
static inline int64_t ipc_close(uint64_t handle)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_CLOSE,handle,0,0,0,0); }
static inline int64_t ipc_send(uint64_t handle,const struct ipc_message *message,unsigned int flags)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_SEND,handle,(uint64_t)message,flags,0,0); }
static inline int64_t ipc_receive(uint64_t handle,struct ipc_message *message,unsigned int flags)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_RECEIVE,handle,(uint64_t)message,flags,0,0); }
/* Bounded all-or-nothing queue batches; legacy single-message calls are unchanged. */
static inline int64_t ipc_send_batch(uint64_t handle,const struct ipc_message *messages,
                                     unsigned int count,unsigned int flags)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_SEND_BATCH,handle,(uint64_t)messages,flags,count,0); }
static inline int64_t ipc_receive_batch(uint64_t handle,struct ipc_message *messages,
                                        unsigned int capacity,unsigned int flags)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_RECEIVE_BATCH,handle,(uint64_t)messages,flags,capacity,0); }
static inline int64_t ipc_get_stats(struct ipc_stats *stats)
{ return seyrix_syscall6(SEYRIX_SYS_IPC,IPC_STATS,0,(uint64_t)stats,0,0,0); }
/* Move this owned side only on successful spawn. Ordinary spawn inherits none. */
static inline int64_t spawn_ipc(const char *path,unsigned int argc,const char *const argv[],uint64_t handle)
{ return seyrix_syscall6(SEYRIX_SYS_SPAWN_IPC,(uint64_t)path,argc,(uint64_t)argv,handle,0,0); }
#endif
