#include "usb_write_txn.h"
#include "usb_write_cdb.h"

#define USBW_REGISTRY_COOKIE UINT32_C(0x38574255)

static bool
bytes_nonzero(const uint8_t *bytes, size_t count)
{
    size_t i;

    if (bytes == NULL)
        return false;
    for (i = 0; i < count; ++i) {
        if (bytes[i] != 0)
            return true;
    }
    return false;
}

static bool
bytes_equal(const uint8_t *left, const uint8_t *right, size_t count)
{
    size_t i;

    if (left == NULL || right == NULL)
        return false;
    for (i = 0; i < count; ++i) {
        if (left[i] != right[i])
            return false;
    }
    return true;
}

static void
bytes_copy(uint8_t *destination, const uint8_t *source, size_t count)
{
    size_t i;
    volatile uint8_t *output = destination;

    for (i = 0; i < count; ++i)
        output[i] = source[i];
}

static void
bytes_clear(void *destination, size_t count)
{
    size_t i;
    volatile uint8_t *output = (volatile uint8_t *)destination;

    for (i = 0; i < count; ++i)
        output[i] = 0;
}

static bool
bounded_nonempty_string(const char *value, size_t capacity)
{
    size_t i;

    if (value == NULL || capacity == 0)
        return false;
    for (i = 0; i < capacity; ++i) {
        if (value[i] == '\0')
            return i != 0;
    }
    return false;
}

static bool
optional_string_is_empty(const char *value, size_t capacity)
{
    size_t i;

    if (value == NULL || capacity == 0)
        return false;
    for (i = 0; i < capacity; ++i) {
        if (value[i] != '\0')
            return false;
    }
    return true;
}

static bool
same_string(const char *left, const char *right, size_t capacity)
{
    size_t i;

    if (left == NULL || right == NULL)
        return false;
    for (i = 0; i < capacity; ++i) {
        if (left[i] != right[i])
            return false;
        if (left[i] == '\0')
            return true;
    }
    return false;
}

static bool
identity_fields_equal(const usbw_identity_t *left,
                      const usbw_identity_t *right)
{
    return left->usb_vid == right->usb_vid &&
           left->usb_pid == right->usb_pid &&
           left->usb_revision == right->usb_revision &&
           same_string(left->controller_id, right->controller_id,
                       sizeof(left->controller_id)) &&
           same_string(left->port_path, right->port_path,
                       sizeof(left->port_path)) &&
           same_string(left->usb_serial, right->usb_serial,
                       sizeof(left->usb_serial)) &&
           left->vpd80_present == right->vpd80_present &&
           same_string(left->vpd80_id, right->vpd80_id,
                       sizeof(left->vpd80_id)) &&
           left->vpd83_present == right->vpd83_present &&
           same_string(left->vpd83_id, right->vpd83_id,
                       sizeof(left->vpd83_id)) &&
           left->lun == right->lun &&
           same_string(left->inquiry_vendor, right->inquiry_vendor,
                       sizeof(left->inquiry_vendor)) &&
           same_string(left->inquiry_product, right->inquiry_product,
                       sizeof(left->inquiry_product)) &&
           same_string(left->inquiry_revision, right->inquiry_revision,
                       sizeof(left->inquiry_revision)) &&
           left->logical_block_size == right->logical_block_size &&
           left->total_block_count == right->total_block_count;
}

static void
set_registry_error(usbw_registry_t *registry, usbw_error_t error)
{
    if (registry != NULL)
        registry->last_error = error;
}

static void
set_tx_error(usbw_txn_t *tx, usbw_error_t error)
{
    if (tx != NULL)
        tx->last_error = error;
    if (tx != NULL && tx->registry != NULL)
        set_registry_error(tx->registry, error);
}

static bool
registry_is_initialized(const usbw_registry_t *registry)
{
    return registry != NULL &&
           registry->initialized_cookie == USBW_REGISTRY_COOKIE;
}

static bool
run_id_equal(const uint8_t left[USBW_RUN_ID_SIZE],
             const uint8_t right[USBW_RUN_ID_SIZE])
{
    return bytes_equal(left, right, USBW_RUN_ID_SIZE);
}

static bool
registry_has_run_id(const usbw_registry_t *registry,
                    const uint8_t run_id[USBW_RUN_ID_SIZE])
{
    size_t i;

    for (i = 0; i < registry->replayed_count; ++i) {
        if (run_id_equal(registry->replayed_run_ids[i], run_id))
            return true;
    }
    return false;
}

static bool
authorization_range_is_valid(const usbw_authorization_t *authorization)
{
    const usbw_identity_t *target;

    if (authorization == NULL)
        return false;
    target = &authorization->target;
    if (authorization->scratch_block_count == 0 ||
        authorization->scratch_start_lba == 0 ||
        authorization->scratch_start_lba >= target->total_block_count)
        return false;

    /* Subtraction-based bound check avoids start + count overflow. */
    return authorization->scratch_block_count <=
           target->total_block_count - authorization->scratch_start_lba;
}

static bool
authorization_is_valid(const usbw_authorization_t *authorization)
{
    if (authorization == NULL ||
        authorization->schema_version != USBW_AUTH_SCHEMA_VERSION ||
        !bounded_nonempty_string(authorization->build_id,
                                 sizeof(authorization->build_id)) ||
        !usbw_identity_is_stable(&authorization->target) ||
        !usbw_run_id_is_nonzero(authorization->run_id) ||
        !authorization_range_is_valid(authorization) ||
        !bytes_nonzero(authorization->snapshot_digest,
                       sizeof(authorization->snapshot_digest)) ||
        !bytes_nonzero(authorization->authorization_digest,
                       sizeof(authorization->authorization_digest)))
        return false;
    return true;
}

static bool
ownership_is_valid(const usbw_authorization_t *authorization,
                   const usbw_ownership_t *ownership)
{
    if (authorization == NULL || ownership == NULL)
        return false;
    if (ownership->owner_reservation_verified != 1)
        return false;
    if (ownership->metadata_clear_verified != 1)
        return false;
    if (ownership->snapshot_verified != 1 ||
        !bytes_equal(ownership->snapshot_digest,
                     authorization->snapshot_digest,
                     USBW_DIGEST_SIZE))
        return false;
    if (ownership->fresh_physical_confirmation != 1 ||
        !run_id_equal(ownership->confirmation_run_id,
                      authorization->run_id) ||
        !bytes_equal(ownership->confirmation_authorization_digest,
                     authorization->authorization_digest,
                     USBW_DIGEST_SIZE))
        return false;
    if (ownership->known_not_boot_device != 1 ||
        ownership->known_not_root_device != 1 ||
        ownership->known_not_system_device != 1)
        return false;
    if (ownership->known_no_mounted_descendants != 1 ||
        ownership->known_no_open_handles != 1 ||
        ownership->known_no_other_retained_owners != 1)
        return false;
    return true;
}

static bool
lease_matches(const usbw_registry_t *registry, const usbw_txn_t *tx)
{
    if (!registry_is_initialized(registry) || tx == NULL ||
        registry->active_tx != tx || tx->registry != registry ||
        tx->lease_token == 0 ||
        registry->active_lease_token != tx->lease_token)
        return false;

    return registry->lease_scratch_start_lba ==
               tx->authorization.scratch_start_lba &&
           registry->lease_scratch_block_count ==
               tx->authorization.scratch_block_count &&
           run_id_equal(registry->lease_run_id,
                        tx->authorization.run_id) &&
           usbw_identity_equal(&registry->lease_target,
                               &tx->authorization.target);
}

static void
clear_lease(usbw_registry_t *registry, usbw_txn_t *tx)
{
    if (registry == NULL || tx == NULL || registry->active_tx != tx ||
        registry->active_lease_token != tx->lease_token)
        return;

    registry->active_tx = NULL;
    registry->active_lease_token = 0;
    registry->lease_scratch_start_lba = 0;
    registry->lease_scratch_block_count = 0;
    bytes_clear(registry->lease_run_id, sizeof(registry->lease_run_id));
    bytes_clear(&registry->lease_target, sizeof(registry->lease_target));
    registry->lease_frozen = 0;
    tx->lease_token = 0;
}

static bool
reject_before_write(usbw_txn_t *tx, usbw_error_t error)
{
    if (tx == NULL)
        return false;
    if (tx->write_submissions == 0 && tx->registry != NULL)
        clear_lease(tx->registry, tx);
    tx->state = USBW_STATE_REJECTED;
    tx->outcome_unknown = 0;
    tx->dma_quarantined = 0;
    set_tx_error(tx, error);
    return false;
}

static bool
mark_unknown_internal(usbw_registry_t *registry,
                      usbw_txn_t *tx,
                      bool dma_quiescent)
{
    if (registry == NULL || tx == NULL || !lease_matches(registry, tx)) {
        set_registry_error(registry, USBW_ERROR_LEASE_MISMATCH);
        return false;
    }
    if (tx->write_submissions == 0 || tx->state == USBW_STATE_COMPLETE ||
        tx->state == USBW_STATE_REJECTED) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }

    tx->state = USBW_STATE_OUTCOME_UNKNOWN;
    tx->outcome_unknown = 1;
    tx->dma_quarantined = dma_quiescent ? 0 : 1;
    registry->lease_frozen = 1;
    set_tx_error(tx, USBW_ERROR_OUTCOME_UNKNOWN);
    return true;
}

static void
mark_lease_mismatch_unknown(usbw_txn_t *tx)
{
    if (tx == NULL)
        return;

    tx->state = USBW_STATE_OUTCOME_UNKNOWN;
    tx->outcome_unknown = 1;
    tx->dma_quarantined = 1;
    if (registry_is_initialized(tx->registry))
        tx->registry->lease_frozen = 1;
    set_tx_error(tx, USBW_ERROR_LEASE_MISMATCH);
}

void
usbw_registry_init(usbw_registry_t *registry)
{
    if (registry == NULL)
        return;
    bytes_clear(registry, sizeof(*registry));
    registry->initialized_cookie = USBW_REGISTRY_COOKIE;
    registry->next_lease_token = 1;
    registry->last_error = USBW_ERROR_NONE;
}

bool
usbw_run_id_is_nonzero(const uint8_t run_id[USBW_RUN_ID_SIZE])
{
    return bytes_nonzero(run_id, USBW_RUN_ID_SIZE);
}

bool
usbw_identity_is_stable(const usbw_identity_t *identity)
{
    if (identity == NULL || identity->lun != 0 ||
        identity->logical_block_size == 0 ||
        identity->total_block_count == 0 ||
        !bounded_nonempty_string(identity->controller_id,
                                 sizeof(identity->controller_id)) ||
        !bounded_nonempty_string(identity->port_path,
                                 sizeof(identity->port_path)) ||
        !bounded_nonempty_string(identity->usb_serial,
                                 sizeof(identity->usb_serial)) ||
        !bounded_nonempty_string(identity->inquiry_vendor,
                                 sizeof(identity->inquiry_vendor)) ||
        !bounded_nonempty_string(identity->inquiry_product,
                                 sizeof(identity->inquiry_product)) ||
        !bounded_nonempty_string(identity->inquiry_revision,
                                 sizeof(identity->inquiry_revision)))
        return false;

    if (identity->vpd80_present > 1 || identity->vpd83_present > 1 ||
        (identity->vpd80_present == 0 && identity->vpd83_present == 0))
        return false;
    if (identity->vpd80_present != 0) {
        if (!bounded_nonempty_string(identity->vpd80_id,
                                     sizeof(identity->vpd80_id)))
            return false;
    } else if (!optional_string_is_empty(identity->vpd80_id,
                                         sizeof(identity->vpd80_id))) {
        return false;
    }
    if (identity->vpd83_present != 0) {
        if (!bounded_nonempty_string(identity->vpd83_id,
                                     sizeof(identity->vpd83_id)))
            return false;
    } else if (!optional_string_is_empty(identity->vpd83_id,
                                         sizeof(identity->vpd83_id))) {
        return false;
    }
    return true;
}

bool
usbw_identity_equal(const usbw_identity_t *left,
                    const usbw_identity_t *right)
{
    if (!usbw_identity_is_stable(left) || !usbw_identity_is_stable(right))
        return false;
    return identity_fields_equal(left, right);
}

bool
usbw_begin(usbw_registry_t *registry,
           usbw_txn_t *tx,
           const usbw_authorization_t *authorization,
           const usbw_identity_t *observed_identity,
           size_t match_count,
           const usbw_ownership_t *ownership)
{
    uint64_t token;

    if (registry == NULL || tx == NULL || authorization == NULL ||
        observed_identity == NULL || ownership == NULL) {
        set_registry_error(registry, USBW_ERROR_INVALID_ARGUMENT);
        return false;
    }
    if (!registry_is_initialized(registry)) {
        set_registry_error(registry, USBW_ERROR_REGISTRY_UNINITIALIZED);
        return false;
    }
    if (registry->active_tx != NULL) {
        set_registry_error(registry, USBW_ERROR_LEASE_BUSY);
        return false;
    }
    if (registry->lease_frozen != 0) {
        set_registry_error(registry, USBW_ERROR_LEASE_BUSY);
        return false;
    }
    if (match_count != 1) {
        set_registry_error(registry, USBW_ERROR_AMBIGUOUS_TARGET);
        return false;
    }
    if (!authorization_is_valid(authorization)) {
        set_registry_error(registry, USBW_ERROR_INVALID_AUTHORIZATION);
        return false;
    }
    if (!usbw_identity_is_stable(observed_identity)) {
        set_registry_error(registry, USBW_ERROR_UNSTABLE_IDENTITY);
        return false;
    }
    if (!usbw_identity_equal(&authorization->target, observed_identity)) {
        set_registry_error(registry, USBW_ERROR_IDENTITY_MISMATCH);
        return false;
    }
    if (!ownership_is_valid(authorization, ownership)) {
        if (ownership->owner_reservation_verified != 1)
            set_registry_error(registry,
                               USBW_ERROR_MISSING_OWNER_RESERVATION);
        else if (ownership->metadata_clear_verified != 1)
            set_registry_error(registry, USBW_ERROR_METADATA_NOT_CLEAR);
        else if (ownership->snapshot_verified != 1 ||
                 !bytes_equal(ownership->snapshot_digest,
                              authorization->snapshot_digest,
                              USBW_DIGEST_SIZE))
            set_registry_error(registry, USBW_ERROR_INVALID_SNAPSHOT);
        else if (ownership->fresh_physical_confirmation != 1 ||
                 !run_id_equal(ownership->confirmation_run_id,
                               authorization->run_id) ||
                 !bytes_equal(ownership->confirmation_authorization_digest,
                              authorization->authorization_digest,
                              USBW_DIGEST_SIZE))
            set_registry_error(registry, USBW_ERROR_STALE_CONFIRMATION);
        else if (ownership->known_not_boot_device != 1 ||
                 ownership->known_not_root_device != 1 ||
                 ownership->known_not_system_device != 1)
            set_registry_error(registry, USBW_ERROR_PROTECTED_TARGET);
        else
            set_registry_error(registry, USBW_ERROR_TARGET_IN_USE);
        return false;
    }
    if (registry_has_run_id(registry, authorization->run_id)) {
        set_registry_error(registry, USBW_ERROR_REPLAYED_RUN_ID);
        return false;
    }
    if (registry->replayed_count >= USBW_REPLAY_CAPACITY) {
        set_registry_error(registry, USBW_ERROR_REPLAY_LEDGER_FULL);
        return false;
    }
    if (registry->next_lease_token == 0 ||
        registry->next_lease_token == UINT64_MAX) {
        set_registry_error(registry, USBW_ERROR_LEASE_BUSY);
        return false;
    }

    token = registry->next_lease_token++;
    bytes_copy(registry->replayed_run_ids[registry->replayed_count],
               authorization->run_id, USBW_RUN_ID_SIZE);
    ++registry->replayed_count;

    bytes_clear(tx, sizeof(*tx));
    tx->state = USBW_STATE_AUTHORIZED;
    tx->last_error = USBW_ERROR_NONE;
    tx->registry = registry;
    tx->lease_token = token;
    bytes_copy((uint8_t *)&tx->authorization,
               (const uint8_t *)authorization,
               sizeof(tx->authorization));

    registry->active_tx = tx;
    registry->active_lease_token = token;
    registry->lease_scratch_start_lba = authorization->scratch_start_lba;
    registry->lease_scratch_block_count = authorization->scratch_block_count;
    bytes_copy(registry->lease_run_id, authorization->run_id,
               USBW_RUN_ID_SIZE);
    bytes_copy((uint8_t *)&registry->lease_target,
               (const uint8_t *)&authorization->target,
               sizeof(registry->lease_target));
    registry->lease_frozen = 0;
    registry->last_error = USBW_ERROR_NONE;
    return true;
}

bool
usbw_preflight(usbw_txn_t *tx,
               const usbw_identity_t *observed_identity,
               const uint8_t run_id[USBW_RUN_ID_SIZE],
               bool original_snapshot_equal)
{
    if (tx == NULL || observed_identity == NULL || run_id == NULL) {
        set_tx_error(tx, USBW_ERROR_INVALID_ARGUMENT);
        return false;
    }
    if (tx->state != USBW_STATE_AUTHORIZED) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }
    if (!lease_matches(tx->registry, tx))
        return reject_before_write(tx, USBW_ERROR_LEASE_MISMATCH);
    if (!usbw_identity_is_stable(observed_identity))
        return reject_before_write(tx, USBW_ERROR_UNSTABLE_IDENTITY);
    if (!usbw_identity_equal(&tx->authorization.target, observed_identity))
        return reject_before_write(tx, USBW_ERROR_IDENTITY_MISMATCH);
    if (!run_id_equal(tx->authorization.run_id, run_id))
        return reject_before_write(tx, USBW_ERROR_INVALID_RUN_ID);
    if (!original_snapshot_equal)
        return reject_before_write(tx, USBW_ERROR_INVALID_SNAPSHOT);

    tx->state = USBW_STATE_PREFLIGHT_VERIFIED;
    set_tx_error(tx, USBW_ERROR_NONE);
    return true;
}

static usbw_error_t
write_request_error(const usbw_txn_t *tx,
                    const usbw_identity_t *observed_identity,
                    const uint8_t run_id[USBW_RUN_ID_SIZE],
                    uint64_t lba,
                    uint64_t blocks,
                    uint64_t transfer_bytes)
{
    uint64_t offset;
    uint64_t expected_bytes;

    if (tx == NULL || observed_identity == NULL || run_id == NULL)
        return USBW_ERROR_INVALID_ARGUMENT;
    if (tx->state != USBW_STATE_PREFLIGHT_VERIFIED ||
        tx->write_submissions != 0)
        return USBW_ERROR_BAD_STATE;
    if (!lease_matches(tx->registry, tx) || tx->registry->lease_frozen != 0)
        return USBW_ERROR_LEASE_MISMATCH;
    if (!usbw_identity_is_stable(observed_identity))
        return USBW_ERROR_UNSTABLE_IDENTITY;
    if (!usbw_identity_equal(&tx->authorization.target, observed_identity))
        return USBW_ERROR_IDENTITY_MISMATCH;
    if (!run_id_equal(tx->authorization.run_id, run_id))
        return USBW_ERROR_INVALID_RUN_ID;
    if (blocks == 0 || lba < tx->authorization.scratch_start_lba)
        return USBW_ERROR_TRANSFER_BOUNDS;

    offset = lba - tx->authorization.scratch_start_lba;
    if (offset >= tx->authorization.scratch_block_count ||
        blocks > tx->authorization.scratch_block_count - offset ||
        lba >= tx->authorization.target.total_block_count ||
        blocks > tx->authorization.target.total_block_count - lba)
        return USBW_ERROR_TRANSFER_BOUNDS;

    if (blocks > UINT64_MAX /
                     tx->authorization.target.logical_block_size)
        return USBW_ERROR_TRANSFER_BOUNDS;
    expected_bytes = blocks * tx->authorization.target.logical_block_size;
    if (expected_bytes != transfer_bytes ||
        transfer_bytes > USBW_MAX_TRANSFER_BYTES)
        return USBW_ERROR_TRANSFER_BOUNDS;
    return USBW_ERROR_NONE;
}

bool
usbw_write_request_is_authorized(
    const usbw_txn_t *tx,
    const usbw_identity_t *observed_identity,
    const uint8_t run_id[USBW_RUN_ID_SIZE],
    uint64_t lba,
    uint64_t blocks,
    uint64_t transfer_bytes)
{
    return write_request_error(tx, observed_identity, run_id, lba, blocks,
                               transfer_bytes) == USBW_ERROR_NONE;
}

bool
usbw_write_submitted(usbw_txn_t *tx,
                     const usbw_identity_t *observed_identity,
                     const uint8_t run_id[USBW_RUN_ID_SIZE],
                     uint64_t lba,
                     uint64_t blocks,
                     uint64_t transfer_bytes)
{
    usbw_error_t error = write_request_error(tx, observed_identity, run_id,
                                             lba, blocks, transfer_bytes);

    if (error != USBW_ERROR_NONE) {
        if (error == USBW_ERROR_INVALID_ARGUMENT ||
            error == USBW_ERROR_BAD_STATE) {
            set_tx_error(tx, error);
            return false;
        }
        return reject_before_write(tx, error);
    }

    tx->state = USBW_STATE_WRITE_SUBMITTED;
    tx->write_submissions = 1;
    tx->submitted_lba = lba;
    tx->submitted_blocks = blocks;
    tx->submitted_bytes = transfer_bytes;
    set_tx_error(tx, USBW_ERROR_NONE);
    return true;
}

bool
usbw_write_completed(usbw_txn_t *tx, bool passed)
{
    if (tx == NULL) {
        return false;
    }
    if (tx->state != USBW_STATE_WRITE_SUBMITTED ||
        tx->write_submissions != 1) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }
    if (!lease_matches(tx->registry, tx)) {
        mark_lease_mismatch_unknown(tx);
        return false;
    }
    if (!passed) {
        (void)mark_unknown_internal(tx->registry, tx, false);
        set_tx_error(tx, USBW_ERROR_WRITE_FAILED);
        return false;
    }
    tx->state = USBW_STATE_WRITE_PASSED;
    set_tx_error(tx, USBW_ERROR_NONE);
    return true;
}

bool
usbw_flush_submitted(usbw_txn_t *tx,
                     const usbw_identity_t *observed_identity,
                     const uint8_t run_id[USBW_RUN_ID_SIZE],
                     uint64_t lba,
                     uint64_t blocks)
{
    if (tx == NULL || observed_identity == NULL || run_id == NULL) {
        set_tx_error(tx, USBW_ERROR_INVALID_ARGUMENT);
        return false;
    }
    if (tx->state != USBW_STATE_WRITE_PASSED ||
        tx->flush_submissions != 0) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }
    if (!lease_matches(tx->registry, tx)) {
        mark_lease_mismatch_unknown(tx);
        return false;
    }
    if (!usbw_identity_is_stable(observed_identity) ||
        !usbw_identity_equal(&tx->authorization.target, observed_identity)) {
        (void)mark_unknown_internal(tx->registry, tx, true);
        set_tx_error(tx, USBW_ERROR_IDENTITY_MISMATCH);
        return false;
    }
    if (!run_id_equal(tx->authorization.run_id, run_id)) {
        (void)mark_unknown_internal(tx->registry, tx, true);
        set_tx_error(tx, USBW_ERROR_INVALID_RUN_ID);
        return false;
    }
    if (blocks == 0 || lba != tx->submitted_lba ||
        blocks != tx->submitted_blocks) {
        (void)mark_unknown_internal(tx->registry, tx, true);
        set_tx_error(tx, USBW_ERROR_TRANSFER_BOUNDS);
        return false;
    }

    tx->state = USBW_STATE_FLUSH_SUBMITTED;
    tx->flush_submissions = 1;
    set_tx_error(tx, USBW_ERROR_NONE);
    return true;
}

bool
usbw_flush_completed(usbw_txn_t *tx, bool passed)
{
    if (tx == NULL) {
        return false;
    }
    if (tx->state != USBW_STATE_FLUSH_SUBMITTED ||
        tx->flush_submissions != 1) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }
    if (!lease_matches(tx->registry, tx)) {
        mark_lease_mismatch_unknown(tx);
        return false;
    }
    if (!passed) {
        (void)mark_unknown_internal(tx->registry, tx, false);
        set_tx_error(tx, USBW_ERROR_FLUSH_FAILED);
        return false;
    }
    tx->state = USBW_STATE_FLUSH_PASSED;
    set_tx_error(tx, USBW_ERROR_NONE);
    return true;
}

bool
usbw_readback_completed(usbw_txn_t *tx,
                        const usbw_identity_t *observed_identity,
                        const uint8_t run_id[USBW_RUN_ID_SIZE],
                        bool matches_pattern)
{
    if (tx == NULL || observed_identity == NULL || run_id == NULL) {
        set_tx_error(tx, USBW_ERROR_INVALID_ARGUMENT);
        return false;
    }
    if (tx->state != USBW_STATE_FLUSH_PASSED ||
        tx->flush_submissions != 1) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }
    if (!lease_matches(tx->registry, tx)) {
        mark_lease_mismatch_unknown(tx);
        return false;
    }
    if (!usbw_identity_is_stable(observed_identity) ||
        !usbw_identity_equal(&tx->authorization.target, observed_identity)) {
        (void)mark_unknown_internal(tx->registry, tx, true);
        set_tx_error(tx, USBW_ERROR_IDENTITY_MISMATCH);
        return false;
    }
    if (!run_id_equal(tx->authorization.run_id, run_id)) {
        (void)mark_unknown_internal(tx->registry, tx, true);
        set_tx_error(tx, USBW_ERROR_INVALID_RUN_ID);
        return false;
    }
    if (!matches_pattern) {
        (void)mark_unknown_internal(tx->registry, tx, true);
        set_tx_error(tx, USBW_ERROR_READBACK_FAILED);
        return false;
    }

    tx->state = USBW_STATE_READBACK_VERIFIED;
    set_tx_error(tx, USBW_ERROR_NONE);
    return true;
}

bool
usbw_finish(usbw_registry_t *registry, usbw_txn_t *tx)
{
    if (registry == NULL || tx == NULL ||
        !registry_is_initialized(registry)) {
        set_registry_error(registry, USBW_ERROR_INVALID_ARGUMENT);
        return false;
    }
    if (tx->state != USBW_STATE_READBACK_VERIFIED) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }
    if (tx->registry != registry || !lease_matches(registry, tx)) {
        mark_lease_mismatch_unknown(tx);
        return false;
    }
    if (registry->lease_frozen != 0 || tx->outcome_unknown != 0 ||
        tx->dma_quarantined != 0) {
        set_tx_error(tx, USBW_ERROR_BAD_STATE);
        return false;
    }

    tx->state = USBW_STATE_COMPLETE;
    clear_lease(registry, tx);
    set_tx_error(tx, USBW_ERROR_NONE);
    return true;
}

bool
usbw_mark_uncertain(usbw_registry_t *registry,
                    usbw_txn_t *tx,
                    bool dma_quiescent)
{
    return mark_unknown_internal(registry, tx, dma_quiescent);
}

bool
usbw_retry_allowed(const usbw_txn_t *tx)
{
    (void)tx;
    /* Each transaction authorizes at most one write submission. */
    return false;
}

bool
usbw_restore_allowed(const usbw_txn_t *tx)
{
    (void)tx;
    /* Restoration is a later, separately authorized milestone. */
    return false;
}

bool
usbw_lease_is_frozen(const usbw_registry_t *registry,
                     const usbw_txn_t *tx)
{
    return registry_is_initialized(registry) && tx != NULL &&
           tx->registry == registry && registry->lease_frozen != 0 &&
           tx->outcome_unknown != 0;
}
