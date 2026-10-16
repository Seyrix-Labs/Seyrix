#ifndef SEYRIX_BLOCK_H
#define SEYRIX_BLOCK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define BLOCK_LIMIT 64u
#define BLOCK_NAME 32u
enum block_result { BLOCK_OK, BLOCK_INVALID, BLOCK_RANGE, BLOCK_UNSUPPORTED, BLOCK_BUSY, BLOCK_IO, BLOCK_TIMEOUT, BLOCK_WRITE_UNKNOWN, BLOCK_OFFLINE };
enum block_driver { BLOCK_DRIVER_UNKNOWN, BLOCK_DRIVER_AHCI, BLOCK_DRIVER_NVME, BLOCK_DRIVER_VIRTIO, BLOCK_DRIVER_USB_BOT };
enum block_durability { BLOCK_DURABILITY_UNKNOWN, BLOCK_DURABILITY_WRITE_THROUGH, BLOCK_DURABILITY_FLUSH };
enum block_operation { BLOCK_OP_NONE, BLOCK_OP_WRITE, BLOCK_OP_FLUSH, BLOCK_OP_ATA_FLUSH_EXT, BLOCK_OP_NVME_FLUSH, BLOCK_OP_VIRTIO_FLUSH, BLOCK_OP_SCSI_SYNC_CACHE10 };
struct block_error {
    enum block_operation operation;
    enum block_result result;
    uint32_t native_code, native_aux;
    uint64_t timeout_ticks;
    const char *reason;
};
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
    enum block_driver driver;
    enum block_durability durability;
    enum block_operation flush_operation;
    uint64_t write_generation, durable_generation;
    uint32_t outstanding_writes;
    bool uncertain_write, sync_frozen;
    struct block_error error;
#ifdef SEYRIX_PHASE8A
    const void *writer_owner;
#endif
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    const void *usb_write_owner;
    uint64_t usb_write_first, usb_write_count;
    bool usb_write_outcome_unknown;
#endif
};
#ifdef SEYRIX_PHASE8A
/* Registry control, IF clear. This reserves ownership; the SXFS adapter must
 * separately verify the actual VirtIO GET_ID/topology before granting writes. */
bool block_writer_claim(struct block_device *,const void *);
bool block_writer_release(struct block_device *,const void *);
enum block_result block_write_owned(struct block_device *,const void *,uint64_t,uint32_t,const void *,size_t);
#endif
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
/* The isolated QEMU experiment leases one disposable USB root and one exact
 * interval. Generic block reads and writes remain disabled while leased. */
bool block_usb_experiment_claim(struct block_device *,const void *,uint64_t,uint64_t);
bool block_usb_experiment_owns(const struct block_device *,const void *,uint64_t,uint64_t);
bool block_usb_experiment_release(struct block_device *,const void *,bool);
#endif
/* Kernel buffers only; synchronous, exact buffer length, no partial success.
 * Registry mutations: boot/control thread, IF clear. IDs never reused.
 * Retain a device under IF clear when borrowing it across reads/yields, and
 * release it under IF clear afterwards. A bare pointer cannot outlive removal.
 * Driver callbacks serialize their DMA and may sleep; caller must have IF set. */
struct block_device *block_register(const char *, uint32_t, uint64_t, block_read_fn, void *);
struct block_device *block_partition(struct block_device *, const char *, uint64_t, uint64_t);
bool block_set_writable(struct block_device *, block_write_fn, block_flush_fn);
bool block_set_durability(struct block_device *, enum block_driver, enum block_durability, enum block_operation);
void block_error_set(struct block_device *, enum block_operation, enum block_result, uint32_t, uint32_t, uint64_t, const char *);
bool block_sync_freeze(struct block_device *);
void block_sync_thaw(struct block_device *);
bool block_is_dirty(const struct block_device *);
uint32_t block_outstanding_writes(const struct block_device *);
#ifdef SEYRIX_AUTH_DIAGNOSTIC
bool block_diagnostic_capabilities(struct block_device *,bool,bool);
#endif
void block_offline(struct block_device *);
bool block_unregister(struct block_device *);
bool block_retain(struct block_device *);
void block_release(struct block_device *);
struct block_device *block_get(uint64_t);
struct block_device *block_at(unsigned int);
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)
bool block_physical_authorize(struct block_device *);
void block_physical_disarm(void);
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
bool block_acceptance_permitted(struct block_device *,uint64_t,uint32_t,bool);
#endif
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
