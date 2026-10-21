#ifndef SEYRIX_IPC_ABI_H
#define SEYRIX_IPC_ABI_H
#include <stdint.h>
#include <seyrix/abi.h>
#define IPC_PAIR 0u
#define IPC_INHERITED 1u
#define IPC_CLOSE 2u
#define IPC_SEND 3u
#define IPC_RECEIVE 4u
#define IPC_STATS 5u
#define IPC_SEND_BATCH 6u
#define IPC_RECEIVE_BATCH 7u
#define IPC_NONBLOCK 1u
#define IPC_VERSION 1u
#define IPC_ENDPOINTS 16u
#define IPC_HANDLES 8u
#define IPC_DEPTH 8u
#define IPC_PAYLOAD 256u
#define SEYRIX_ERR_AGAIN 11
#define SEYRIX_ERR_PIPE 32
struct ipc_pair { uint64_t side[2]; };
struct ipc_message { uint32_t version, type, length, reserved; uint8_t data[IPC_PAYLOAD]; };
struct ipc_stats { uint32_t endpoints, handles, messages, waiters; uint64_t sends, receives, send_blocks, receive_blocks; };
#ifdef __cplusplus
#define SEYRIX_IPC_STATIC_ASSERT static_assert
#else
#define SEYRIX_IPC_STATIC_ASSERT _Static_assert
#endif
SEYRIX_IPC_STATIC_ASSERT(sizeof(struct ipc_message)==272, "IPC message ABI");
SEYRIX_IPC_STATIC_ASSERT(sizeof(struct ipc_pair)==16, "IPC pair ABI");
SEYRIX_IPC_STATIC_ASSERT(sizeof(struct ipc_stats)==48, "IPC stats ABI");
#undef SEYRIX_IPC_STATIC_ASSERT
#endif
