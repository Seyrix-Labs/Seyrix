#ifndef SEYRIX_BLOCK_H
#define SEYRIX_BLOCK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define BLOCK_LIMIT 64u
#define BLOCK_NAME 32u
enum block_result { BLOCK_OK, BLOCK_INVALID, BLOCK_RANGE, BLOCK_UNSUPPORTED, BLOCK_BUSY, BLOCK_IO, BLOCK_TIMEOUT, BLOCK_WRITE_UNKNOWN, BLOCK_OFFLINE };
struct block_device;
typedef enum block_result (*block_read_fn)(void *, uint64_t, uint32_t, void *, size_t);
typedef enum block_result (*block_write_fn)(void *, uint64_t, uint32_t, const void *, size_t);
typedef enum block_result (*block_flush_fn)(void *);
struct block_device {
    uint64_t id, blocks, bytes;
    uint32_t sector_size;
    char name[BLOCK_NAME];
    bool readable, writable, flushable, offline;
    block_read_fn read;
    block_write_fn write;
    block_flush_fn flush;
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
bool block_set_writable(struct block_device *, block_write_fn, block_flush_fn);
#ifdef SEYRIX_AUTH_DIAGNOSTIC
bool block_diagnostic_capabilities(struct block_device *,bool,bool);
#endif
void block_offline(struct block_device *);
bool block_unregister(struct block_device *);
bool block_retain(struct block_device *);
void block_release(struct block_device *);
struct block_device *block_get(uint64_t);
struct block_device *block_at(unsigned int);
#ifdef SEYRIX_PHYSICAL_WRITE
bool block_physical_authorize(struct block_device *);
void block_physical_disarm(void);
#endif
enum block_result block_validate(const struct block_device *, uint64_t, uint32_t, const void *, size_t);
enum block_result block_read(struct block_device *, uint64_t, uint32_t, void *, size_t);
/* WRITE success means accepted data, not power-loss durability. A submitted
 * command that fails ambiguously returns BLOCK_WRITE_UNKNOWN: never replay
 * automatically. Flush success guarantees only the advertised device semantics;
 * unsupported flush returns BLOCK_UNSUPPORTED, never synthetic success. */
enum block_result block_write(struct block_device *, uint64_t, uint32_t, const void *, size_t);
enum block_result block_flush(struct block_device *);
uint32_t block_sector_size(const struct block_device *);
uint64_t block_sector_count(const struct block_device *);
#endif
