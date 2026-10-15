#ifndef SEYRIX_TESTS_USBWRITE_USB_WRITE_TXN_H
#define SEYRIX_TESTS_USBWRITE_USB_WRITE_TXN_H

/*
 * Host-only model of the Phase 8B.1 USB scratch-write authorization and
 * transaction state machine.  This file deliberately has no kernel, USB
 * transport, or storage-I/O dependencies.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define USBW_RUN_ID_SIZE 16u
#define USBW_DIGEST_SIZE 32u
#define USBW_REPLAY_CAPACITY 64u
#define USBW_AUTH_SCHEMA_VERSION 1u

#define USBW_CONTROLLER_ID_SIZE 96u
#define USBW_PORT_PATH_SIZE 96u
#define USBW_USB_SERIAL_SIZE 96u
#define USBW_VPD80_ID_SIZE 96u
#define USBW_VPD83_ID_SIZE 160u
#define USBW_INQUIRY_VENDOR_SIZE 9u
#define USBW_INQUIRY_PRODUCT_SIZE 17u
#define USBW_INQUIRY_REVISION_SIZE 5u
#define USBW_BUILD_ID_SIZE 64u

typedef enum usbw_state {
    USBW_STATE_EMPTY = 0,
    USBW_STATE_AUTHORIZED,
    USBW_STATE_PREFLIGHT_VERIFIED,
    USBW_STATE_WRITE_SUBMITTED,
    USBW_STATE_WRITE_PASSED,
    USBW_STATE_FLUSH_SUBMITTED,
    USBW_STATE_FLUSH_PASSED,
    USBW_STATE_READBACK_VERIFIED,
    USBW_STATE_COMPLETE,
    USBW_STATE_REJECTED,
    USBW_STATE_OUTCOME_UNKNOWN
} usbw_state_t;

typedef enum usbw_error {
    USBW_ERROR_NONE = 0,
    USBW_ERROR_INVALID_ARGUMENT,
    USBW_ERROR_REGISTRY_UNINITIALIZED,
    USBW_ERROR_UNSTABLE_IDENTITY,
    USBW_ERROR_IDENTITY_MISMATCH,
    USBW_ERROR_AMBIGUOUS_TARGET,
    USBW_ERROR_INVALID_RUN_ID,
    USBW_ERROR_REPLAYED_RUN_ID,
    USBW_ERROR_REPLAY_LEDGER_FULL,
    USBW_ERROR_INVALID_RANGE,
    USBW_ERROR_INVALID_AUTHORIZATION,
    USBW_ERROR_INVALID_SNAPSHOT,
    USBW_ERROR_MISSING_OWNER_RESERVATION,
    USBW_ERROR_METADATA_NOT_CLEAR,
    USBW_ERROR_STALE_CONFIRMATION,
    USBW_ERROR_PROTECTED_TARGET,
    USBW_ERROR_TARGET_IN_USE,
    USBW_ERROR_LEASE_BUSY,
    USBW_ERROR_LEASE_MISMATCH,
    USBW_ERROR_BAD_STATE,
    USBW_ERROR_TRANSFER_BOUNDS,
    USBW_ERROR_WRITE_FAILED,
    USBW_ERROR_FLUSH_FAILED,
    USBW_ERROR_READBACK_FAILED,
    USBW_ERROR_OUTCOME_UNKNOWN
} usbw_error_t;

/*
 * Stable target identity.  port_path must describe the complete controller,
 * root-port, and downstream hub-port chain.  VPD values are bridge-reported
 * identifiers; at least one of VPD 0x80 or 0x83 must be present.  The USB
 * serial and all inquiry fields are required.  LUN 0 is the only supported
 * LUN in Phase 8B.1.
 */
typedef struct usbw_identity {
    uint16_t usb_vid;
    uint16_t usb_pid;
    uint16_t usb_revision;
    char controller_id[USBW_CONTROLLER_ID_SIZE];
    char port_path[USBW_PORT_PATH_SIZE];
    char usb_serial[USBW_USB_SERIAL_SIZE];
    uint8_t vpd80_present;
    char vpd80_id[USBW_VPD80_ID_SIZE];
    uint8_t vpd83_present;
    char vpd83_id[USBW_VPD83_ID_SIZE];
    uint8_t lun;
    char inquiry_vendor[USBW_INQUIRY_VENDOR_SIZE];
    char inquiry_product[USBW_INQUIRY_PRODUCT_SIZE];
    char inquiry_revision[USBW_INQUIRY_REVISION_SIZE];
    uint32_t logical_block_size;
    uint64_t total_block_count;
} usbw_identity_t;

typedef struct usbw_authorization {
    uint32_t schema_version;
    char build_id[USBW_BUILD_ID_SIZE];
    usbw_identity_t target;
    uint8_t run_id[USBW_RUN_ID_SIZE];
    uint64_t scratch_start_lba;
    uint64_t scratch_block_count;
    uint8_t snapshot_digest[USBW_DIGEST_SIZE];
    uint8_t authorization_digest[USBW_DIGEST_SIZE];
} usbw_authorization_t;

/* Explicit, run-bound evidence collected by the host preflight. */
typedef struct usbw_ownership {
    uint8_t owner_reservation_verified;
    uint8_t metadata_clear_verified;
    uint8_t snapshot_verified;
    uint8_t snapshot_digest[USBW_DIGEST_SIZE];

    uint8_t fresh_physical_confirmation;
    uint8_t confirmation_run_id[USBW_RUN_ID_SIZE];
    uint8_t confirmation_authorization_digest[USBW_DIGEST_SIZE];

    uint8_t known_not_boot_device;
    uint8_t known_not_root_device;
    uint8_t known_not_system_device;
    uint8_t known_no_mounted_descendants;
    uint8_t known_no_open_handles;
    uint8_t known_no_other_retained_owners;
} usbw_ownership_t;

typedef struct usbw_txn usbw_txn_t;

/*
 * A caller-owned registry provides a single exclusive lease and a process-
 * lifetime replay ledger.  Keep one registry for the lifetime of the host
 * authorization manager.  It is intentionally bounded and fails closed when
 * its replay ledger fills.
 */
typedef struct usbw_registry {
    uint32_t initialized_cookie;
    usbw_txn_t *active_tx;
    uint8_t replayed_run_ids[USBW_REPLAY_CAPACITY][USBW_RUN_ID_SIZE];
    size_t replayed_count;
    uint64_t next_lease_token;
    uint64_t active_lease_token;
    uint64_t lease_scratch_start_lba;
    uint64_t lease_scratch_block_count;
    uint8_t lease_run_id[USBW_RUN_ID_SIZE];
    usbw_identity_t lease_target;
    uint8_t lease_frozen;
    usbw_error_t last_error;
} usbw_registry_t;

struct usbw_txn {
    usbw_state_t state;
    usbw_error_t last_error;
    usbw_registry_t *registry;
    uint64_t lease_token;
    usbw_authorization_t authorization;
    uint8_t write_submissions;
    uint8_t flush_submissions;
    uint8_t dma_quarantined;
    uint8_t outcome_unknown;
    uint64_t submitted_lba;
    uint64_t submitted_blocks;
    uint64_t submitted_bytes;
};

void usbw_registry_init(usbw_registry_t *registry);

/* Exact, bounded identity comparison; invalid identities never compare equal. */
bool usbw_identity_is_stable(const usbw_identity_t *identity);
bool usbw_identity_equal(const usbw_identity_t *left,
                         const usbw_identity_t *right);
bool usbw_run_id_is_nonzero(const uint8_t run_id[USBW_RUN_ID_SIZE]);

/*
 * Validate and reserve one exact target/range/run.  match_count must be 1.
 * ownership must include the external owner reservation, metadata and snapshot
 * assertions, a fresh run-bound confirmation, and explicit negative checks for
 * protected/in-use targets.  This host-only lease is not an OS or kernel lock.
 */
bool usbw_begin(usbw_registry_t *registry,
                usbw_txn_t *tx,
                const usbw_authorization_t *authorization,
                const usbw_identity_t *observed_identity,
                size_t match_count,
                const usbw_ownership_t *ownership);

/* Revalidate identity/run and require a byte-equal read of the full snapshot. */
bool usbw_preflight(usbw_txn_t *tx,
                    const usbw_identity_t *observed_identity,
                    const uint8_t run_id[USBW_RUN_ID_SIZE],
                    bool original_snapshot_equal);

/* Pure pre-CBW range/identity gate.  Builders have no transport dependency;
 * callers use this check before constructing a write CBW, then call
 * usbw_write_submitted immediately before handing it to the transport. */
bool usbw_write_request_is_authorized(
    const usbw_txn_t *tx,
    const usbw_identity_t *observed_identity,
    const uint8_t run_id[USBW_RUN_ID_SIZE],
    uint64_t lba,
    uint64_t blocks,
    uint64_t transfer_bytes);

/* Called immediately before submitting the one authorized bounded WRITE. */
bool usbw_write_submitted(usbw_txn_t *tx,
                          const usbw_identity_t *observed_identity,
                          const uint8_t run_id[USBW_RUN_ID_SIZE],
                          uint64_t lba,
                          uint64_t blocks,
                          uint64_t transfer_bytes);
bool usbw_write_completed(usbw_txn_t *tx, bool passed);

/* Flush is allowed only after the authorized write has a passed completion. */
bool usbw_flush_submitted(usbw_txn_t *tx,
                          const usbw_identity_t *observed_identity,
                          const uint8_t run_id[USBW_RUN_ID_SIZE],
                          uint64_t lba,
                          uint64_t blocks);
bool usbw_flush_completed(usbw_txn_t *tx, bool passed);

/* Readback must cover the authorized pattern and match it exactly. */
bool usbw_readback_completed(usbw_txn_t *tx,
                             const usbw_identity_t *observed_identity,
                             const uint8_t run_id[USBW_RUN_ID_SIZE],
                             bool matches_pattern);

/* Only a verified readback can complete and release the host lease. */
bool usbw_finish(usbw_registry_t *registry, usbw_txn_t *tx);

/*
 * Any post-submission fault makes the outcome terminally unknown and freezes
 * the lease. dma_quiescent must mean ownership is proven safe, not merely that
 * a BOT reset returned success.  Later proof can clear DMA quarantine only;
 * it cannot clear unknown outcome or unfreeze the target.
 */
bool usbw_mark_uncertain(usbw_registry_t *registry,
                         usbw_txn_t *tx,
                         bool dma_quiescent);

/* Phase 8B.1 never retries a submitted write and never implements restoration. */
bool usbw_retry_allowed(const usbw_txn_t *tx);
bool usbw_restore_allowed(const usbw_txn_t *tx);
bool usbw_lease_is_frozen(const usbw_registry_t *registry,
                          const usbw_txn_t *tx);

#ifdef __cplusplus
}
#endif

#endif
