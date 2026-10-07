#ifndef SEYRIX_BLOCK_H
#define SEYRIX_BLOCK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define BLOCK_LIMIT 64u
#define BLOCK_NAME 32u
enum block_result { BLOCK_OK, BLOCK_INVALID, BLOCK_RANGE, BLOCK_UNSUPPORTED, BLOCK_BUSY, BLOCK_IO, BLOCK_TIMEOUT };
struct block_device;
typedef enum block_result (*block_read_fn)(void *, uint64_t, uint32_t, void *, size_t);
struct block_device {
    uint64_t id, blocks, bytes;
    uint32_t sector_size;
    char name[BLOCK_NAME];
    bool readable, writable, flushable;
    block_read_fn read;
    void *context;
    struct block_device *parent;
    uint64_t first;
    uint32_t references;
};
/* Kernel buffers only; synchronous, exact buffer length, no partial success.
 * Registry mutations: boot/control thread, IF clear. IDs never reused.
 * Retain a device under IF clear when borrowing it across reads/yields, and
 * release it under IF clear afterwards. A bare pointer cannot outlive removal.
 * Driver callbacks serialize their DMA and may sleep; caller must have IF set. */
struct block_device *block_register(const char *, uint32_t, uint64_t, block_read_fn, void *);
struct block_device *block_partition(struct block_device *, const char *, uint64_t, uint64_t);
bool block_unregister(struct block_device *);
bool block_retain(struct block_device *);
void block_release(struct block_device *);
struct block_device *block_get(uint64_t);
struct block_device *block_at(unsigned int);
enum block_result block_validate(const struct block_device *, uint64_t, uint32_t, const void *, size_t);
enum block_result block_read(struct block_device *, uint64_t, uint32_t, void *, size_t);
enum block_result block_write(struct block_device *, uint64_t, uint32_t, const void *, size_t);
enum block_result block_flush(struct block_device *);
uint32_t block_sector_size(const struct block_device *);
uint64_t block_sector_count(const struct block_device *);
#endif
