#ifndef SEYRIX_SNAPSHOTFS_H
#define SEYRIX_SNAPSHOTFS_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdatomic.h>
/* Experimental bounded filesystem. The ordinary production build excludes it;
 * fixtures and the isolated Phase8A/Phase8B kernels provide authorized adapters.
 * Call init once before use; do not reinitialize an active object. Callbacks must
 * perform exact transfers, never reenter, and report uncertain writes as errors.
 * Caller owns the backend exclusively for the entire mounted lifetime. Requests
 * and callback buffers must remain valid and must not alias volume storage. */
#if defined(SEYRIX_PHASE8C)
#define SX_SECTORS 524288u
#define SX_PAYLOAD (8192u*64u)
#define SX_NODES 8192u
#define SX_DATA_START 2u
#define SX_MAX_FILE 67108864u
#elif defined(SEYRIX_PHASE8B)
#define SX_SECTORS 32768u
#define SX_PAYLOAD 229376u
#define SX_NODES 512u
#define SX_BANK_SECTORS 449u
#define SX_DATA_START 898u
#define SX_MAX_FILE 1048576u
#else
#define SX_SECTORS 38u
#define SX_PAYLOAD 9216u
#define SX_NODES 16u
#define SX_MAX_FILE 512u
#endif
enum sx_result { SX_OK=0, SX_INVALID=-1, SX_DENIED=-2, SX_IO=-3,
    SX_CORRUPT=-4, SX_FULL=-5, SX_NOENT=-6, SX_EXISTS=-7,
    SX_BUSY=-8, SX_UNSUPPORTED=-9 };
enum sx_op { SX_FORMAT, SX_MOUNT, SX_CREATE, SX_MKDIR, SX_LOOKUP,
    SX_READ, SX_WRITE, SX_TRUNCATE, SX_REMOVE, SX_SYNC, SX_UNMOUNT };
struct sx_backend {
    void *context;
    bool fixture_authorized; /* Explicit adapter grant, never a disk capability. */
    uint32_t sectors;
    int (*read)(void *,uint32_t,uint32_t,void *);
    int (*write)(void *,uint32_t,uint32_t,const void *);
    int (*flush)(void *);
};
struct sx_request {
    enum sx_op op;
    unsigned int node, parent;
    const char *name;
    void *buffer;
    size_t offset, size, transferred;
};
#ifdef SEYRIX_PHASE8C
struct sx_ref { uint32_t sector, checksum; };
struct sx_page { uint32_t old, sector; bool metadata; unsigned char bytes[512]; };
struct sx_cache { struct sx_ref ref; unsigned char bytes[512]; };
#endif
struct sx_volume {
    struct sx_backend backend;
    atomic_flag busy;
    bool mounted, poisoned;
    unsigned int bank;
    uint64_t generation;
    unsigned char image[SX_PAYLOAD], work[SX_PAYLOAD], header[512];
#ifdef SEYRIX_PHASE8C
    unsigned char owners[2][SX_SECTORS/8], seen[SX_SECTORS/8];
    unsigned char changed_flags[SX_SECTORS/64];
    uint16_t changed[SX_SECTORS/8], previous[SX_SECTORS/8];
    unsigned int changed_count, previous_count;
    struct sx_ref roots[2];
    struct sx_page pages[32];
    struct sx_cache cache[32];
    unsigned int staged, cursor;
#elif defined(SEYRIX_PHASE8B)
    unsigned char seen[SX_SECTORS/8], reserved[SX_SECTORS/8], sector[512];
#endif
};
static inline unsigned int sx_parent(const unsigned char *e) {
#ifdef SEYRIX_PHASE8C
    return (unsigned int)e[4]|((unsigned int)e[5]<<8)|((unsigned int)e[6]<<16)|((unsigned int)e[7]<<24);
#elif defined(SEYRIX_PHASE8B)
    return (unsigned int)e[2]|((unsigned int)e[3]<<8);
#else
    return e[1];
#endif
}
static inline const unsigned char *sx_name(const unsigned char *e) {
#ifdef SEYRIX_PHASE8C
    return e+8;
#elif defined(SEYRIX_PHASE8B)
    return e+4;
#else
    return e+2;
#endif
}
static inline uint64_t sx_size(const unsigned char *e) {
#ifdef SEYRIX_PHASE8C
    uint64_t n=0; for (unsigned int i=0;i<8;++i) { n|=(uint64_t)e[40+i]<<(i*8); } return n;
#elif defined(SEYRIX_PHASE8B)
    return (uint64_t)e[36]|((uint64_t)e[37]<<8)|((uint64_t)e[38]<<16)|((uint64_t)e[39]<<24);
#else
    return (uint64_t)e[34]|((uint64_t)e[35]<<8);
#endif
}
void sx_init(struct sx_volume *,const struct sx_backend *);
int sx_exec(struct sx_volume *,struct sx_request *);
#endif
