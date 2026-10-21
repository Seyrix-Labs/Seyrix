#ifndef SEYRIX_ABI_H
#define SEYRIX_ABI_H
#include <stdint.h>
#define SEYRIX_ABI_VERSION 1u
#define SEYRIX_USER_MIN UINT64_C(0x400000)
#define SEYRIX_USER_END UINT64_C(0x80000000)
#define SEYRIX_SYS_EXIT 0u
#define SEYRIX_SYS_WRITE_DEBUG 1u
#define SEYRIX_SYS_GETPID 2u
#define SEYRIX_SYS_OPEN 3u
#define SEYRIX_SYS_CLOSE 4u
#define SEYRIX_SYS_READ 5u
#define SEYRIX_SYS_SEEK 6u
#define SEYRIX_SYS_WRITE 7u
#define SEYRIX_SYS_TTY_CLEAR 8u
#define SEYRIX_SYS_OPENDIR 9u
#define SEYRIX_SYS_READDIR 10u
#define SEYRIX_SYS_SPAWN 11u
#define SEYRIX_ARG_MAX 16u
#define SEYRIX_ARG_BYTES 1024u
#define SEYRIX_ERR_2BIG 7
#define SEYRIX_SYS_WAIT 12u
#define SEYRIX_SYS_STORAGE_INFO 13u
#define SEYRIX_SYS_MOUNT 14u
#define SEYRIX_SYS_CONSOLE_BENCH 15u
#define SEYRIX_SYS_POWER 16u
#define SEYRIX_SYS_FS_CONTROL 17u
#define SEYRIX_SYS_CREATE 18u
#define SEYRIX_SYS_MKDIR 19u
#define SEYRIX_SYS_REMOVE 20u
#define SEYRIX_SYS_TRUNCATE 21u
#define SEYRIX_SYS_IPC 23u
#define SEYRIX_SYS_SPAWN_IPC 24u
#define SEYRIX_SYS_MEMORY 25u
#define SEYRIX_MEMORY_ALLOC 1u
#define SEYRIX_MEMORY_FREE 2u
#define SEYRIX_ERR_NOSPC 28
#define SEYRIX_ERR_EXIST 17
#define SEYRIX_ERR_IO 5
#define SEYRIX_ERR_BUSY 16
#define SEYRIX_ERR_CHILD 10
#define SEYRIX_WAIT_NOHANG 1u
#define SEYRIX_ERR_NOEXEC 8
struct seyrix_dirent { uint64_t size; uint32_t type; uint32_t reserved; char name[128]; };
#ifdef __cplusplus
static_assert(sizeof(struct seyrix_dirent) == 144, "Directory ABI layout");
#else
_Static_assert(sizeof(struct seyrix_dirent) == 144, "Directory ABI layout");
#endif
#define SEYRIX_ERR_NOENT 2
#define SEYRIX_ERR_ACCESS 13
#define SEYRIX_ERR_BADF 9
#define SEYRIX_ERR_NAMETOOLONG 36
#define SEYRIX_ERR_MFILE 24
#define SEYRIX_ERR_ISDIR 21
#define SEYRIX_ERR_NOTDIR 20
#define SEYRIX_ERR_ROFS 30
#define SEYRIX_ERR_OVERFLOW 75
#define SEYRIX_FD_LIMIT 32u
#define SEYRIX_ERR_NOSYS 38
#define SEYRIX_ERR_FAULT 14
#define SEYRIX_ERR_INVAL 22
#define SEYRIX_ERR_NOMEM 12
#endif
