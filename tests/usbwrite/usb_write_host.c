#include "usb_write_cdb.h"
#include "usb_write_txn.h"

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)

#define TEST_SCRATCH_LBA UINT64_C(2048)
#define TEST_SCRATCH_BLOCKS UINT64_C(16)
#define TEST_WRITE_LBA UINT64_C(2050)
#define TEST_WRITE_BLOCKS UINT64_C(2)
#define TEST_BLOCK_SIZE UINT32_C(512)
#define TEST_TRANSFER_BYTES UINT32_C(1024)
#define TEST_BOT_TAG UINT32_C(0x31415926)

extern int usbw_cdb_selftest(void);

static uint32_t next_run_number = 1;

/* Freestanding test DLL stubs for compiler-emitted aggregate copies. */
void *
memcpy(void *destination, const void *source, size_t count)
{
    volatile uint8_t *out = (volatile uint8_t *)destination;
    const uint8_t *in = (const uint8_t *)source;

    for (size_t i = 0; i < count; ++i)
        out[i] = in[i];
    return destination;
}

void *
memset(void *destination, int value, size_t count)
{
    volatile uint8_t *out = (volatile uint8_t *)destination;

    for (size_t i = 0; i < count; ++i)
        out[i] = (uint8_t)value;
    return destination;
}

static void
zero_bytes(void *buffer, size_t count)
{
    uint8_t *bytes = (uint8_t *)buffer;
    size_t i;

    for (i = 0; i < count; ++i)
        bytes[i] = 0;
}

static void
copy_string(char *destination, size_t capacity, const char *source)
{
    size_t i = 0;

    if (capacity == 0)
        return;
    while (i + 1 < capacity && source[i] != '\0') {
        destination[i] = source[i];
        ++i;
    }
    destination[i] = '\0';
}

static void
fill_identity(usbw_identity_t *identity)
{
    zero_bytes(identity, sizeof(*identity));
    identity->usb_vid = 0x1234;
    identity->usb_pid = 0x5678;
    identity->usb_revision = 0x0102;
    copy_string(identity->controller_id, sizeof(identity->controller_id),
                "pcie-0000:00:14.0");
    copy_string(identity->port_path, sizeof(identity->port_path),
                "xhci0/root2/hub3/port1");
    copy_string(identity->usb_serial, sizeof(identity->usb_serial),
                "bridge-serial-7");
    identity->vpd80_present = 1;
    copy_string(identity->vpd80_id, sizeof(identity->vpd80_id), "unit-80-7");
    identity->vpd83_present = 1;
    copy_string(identity->vpd83_id, sizeof(identity->vpd83_id), "naa.600123abc");
    identity->lun = 0;
    copy_string(identity->inquiry_vendor, sizeof(identity->inquiry_vendor),
                "SEYRIXLAB");
    copy_string(identity->inquiry_product, sizeof(identity->inquiry_product),
                "Disposable USB");
    copy_string(identity->inquiry_revision,
                sizeof(identity->inquiry_revision), "1.0");
    identity->logical_block_size = TEST_BLOCK_SIZE;
    identity->total_block_count = UINT64_C(1000000);
}

static void
fill_authorization(usbw_authorization_t *authorization,
                   const usbw_identity_t *identity)
{
    uint32_t run_number = next_run_number++;
    size_t i;

    zero_bytes(authorization, sizeof(*authorization));
    authorization->schema_version = USBW_AUTH_SCHEMA_VERSION;
    copy_string(authorization->build_id, sizeof(authorization->build_id),
                "phase8b1-host-only-test");
    authorization->target = *identity;
    for (i = 0; i < USBW_RUN_ID_SIZE; ++i)
        authorization->run_id[i] = (uint8_t)(run_number + (uint32_t)i + 1);
    authorization->scratch_start_lba = TEST_SCRATCH_LBA;
    authorization->scratch_block_count = TEST_SCRATCH_BLOCKS;
    for (i = 0; i < USBW_DIGEST_SIZE; ++i) {
        authorization->snapshot_digest[i] = (uint8_t)(0x30u + (uint8_t)i);
        authorization->authorization_digest[i] = (uint8_t)(0x70u + (uint8_t)i);
    }
}

static void
fill_ownership(usbw_ownership_t *ownership,
               const usbw_authorization_t *authorization)
{
    zero_bytes(ownership, sizeof(*ownership));
    ownership->owner_reservation_verified = 1;
    ownership->metadata_clear_verified = 1;
    ownership->snapshot_verified = 1;
    for (size_t i = 0; i < USBW_DIGEST_SIZE; ++i)
        ownership->snapshot_digest[i] = authorization->snapshot_digest[i];
    ownership->fresh_physical_confirmation = 1;
    for (size_t i = 0; i < USBW_RUN_ID_SIZE; ++i)
        ownership->confirmation_run_id[i] = authorization->run_id[i];
    for (size_t i = 0; i < USBW_DIGEST_SIZE; ++i)
        ownership->confirmation_authorization_digest[i] =
            authorization->authorization_digest[i];
    ownership->known_not_boot_device = 1;
    ownership->known_not_root_device = 1;
    ownership->known_not_system_device = 1;
    ownership->known_no_mounted_descendants = 1;
    ownership->known_no_open_handles = 1;
    ownership->known_no_other_retained_owners = 1;
}

static void
put_le32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

typedef struct mock_transport {
    uint32_t write_cbw_calls;
    uint32_t data_out_calls;
    uint32_t csw_in_calls;
    uint32_t flush_cbw_calls;
    uint32_t clear_halt_calls;
    uint32_t reset_calls;
} mock_transport_t;

static bool
mock_write_submit(mock_transport_t *mock,
                  usbw_txn_t *tx,
                  const usbw_identity_t *identity,
                  const uint8_t run_id[USBW_RUN_ID_SIZE],
                  uint64_t lba,
                  uint64_t blocks,
                  uint64_t bytes)
{
    if (!usbw_write_submitted(tx, identity, run_id, lba, blocks, bytes))
        return false;
    ++mock->write_cbw_calls;
    return true;
}

static bool
mock_flush_submit(mock_transport_t *mock,
                  usbw_txn_t *tx,
                  const usbw_identity_t *identity,
                  const uint8_t run_id[USBW_RUN_ID_SIZE],
                  uint64_t lba,
                  uint64_t blocks)
{
    if (!usbw_flush_submitted(tx, identity, run_id, lba, blocks))
        return false;
    ++mock->flush_cbw_calls;
    return true;
}

static bool
begin_valid(usbw_registry_t *registry,
            usbw_txn_t *tx,
            usbw_authorization_t *authorization,
            usbw_identity_t *identity,
            usbw_ownership_t *ownership)
{
    fill_identity(identity);
    fill_authorization(authorization, identity);
    fill_ownership(ownership, authorization);
    usbw_registry_init(registry);
    return usbw_begin(registry, tx, authorization, identity, 1, ownership);
}

static int
test_identity_binding(void)
{
    usbw_identity_t identity;
    usbw_identity_t changed;

    fill_identity(&identity);
    CHECK(usbw_identity_is_stable(&identity));
    CHECK(usbw_identity_equal(&identity, &identity));

    changed = identity; changed.usb_vid ^= 1;
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; changed.usb_pid ^= 1;
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; changed.usb_revision ^= 1;
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.controller_id,
                                    sizeof(changed.controller_id), "other-xhci");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.port_path,
                                    sizeof(changed.port_path), "xhci0/root2/port2");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.usb_serial,
                                    sizeof(changed.usb_serial), "other-serial");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.vpd80_id,
                                    sizeof(changed.vpd80_id), "other-unit-80");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.vpd83_id,
                                    sizeof(changed.vpd83_id), "naa.other");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; changed.lun = 1;
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.inquiry_vendor,
                                    sizeof(changed.inquiry_vendor), "OTHER");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.inquiry_product,
                                    sizeof(changed.inquiry_product), "Other disk");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; copy_string(changed.inquiry_revision,
                                    sizeof(changed.inquiry_revision), "2.0");
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; changed.logical_block_size *= 2;
    CHECK(!usbw_identity_equal(&identity, &changed));
    changed = identity; ++changed.total_block_count;
    CHECK(!usbw_identity_equal(&identity, &changed));

    changed = identity;
    changed.vpd80_present = 0;
    zero_bytes(changed.vpd80_id, sizeof(changed.vpd80_id));
    CHECK(usbw_identity_is_stable(&changed));
    changed.vpd83_present = 0;
    zero_bytes(changed.vpd83_id, sizeof(changed.vpd83_id));
    CHECK(!usbw_identity_is_stable(&changed));
    changed = identity;
    changed.usb_serial[0] = '\0';
    CHECK(!usbw_identity_is_stable(&changed));
    return 0;
}

static int
test_begin_rejections(void)
{
    usbw_registry_t registry;
    usbw_txn_t tx;
    usbw_authorization_t authorization;
    usbw_identity_t identity;
    usbw_identity_t observed;
    usbw_ownership_t ownership;

    fill_identity(&identity);
    fill_authorization(&authorization, &identity);
    fill_ownership(&ownership, &authorization);

    usbw_registry_init(&registry);
    observed = identity;
    copy_string(observed.port_path, sizeof(observed.port_path), "different-path");
    CHECK(!usbw_begin(&registry, &tx, &authorization, &observed, 1, &ownership));
    CHECK(registry.last_error == USBW_ERROR_IDENTITY_MISMATCH);

    usbw_registry_init(&registry);
    CHECK(!usbw_begin(&registry, &tx, &authorization, &identity, 0, &ownership));
    CHECK(registry.last_error == USBW_ERROR_AMBIGUOUS_TARGET);
    usbw_registry_init(&registry);
    CHECK(!usbw_begin(&registry, &tx, &authorization, &identity, 2, &ownership));
    CHECK(registry.last_error == USBW_ERROR_AMBIGUOUS_TARGET);

    authorization.scratch_start_lba = 0;
    usbw_registry_init(&registry);
    CHECK(!usbw_begin(&registry, &tx, &authorization, &identity, 1, &ownership));
    CHECK(registry.last_error == USBW_ERROR_INVALID_AUTHORIZATION);
    authorization.scratch_start_lba = UINT64_MAX - 1;
    authorization.scratch_block_count = 4;
    usbw_registry_init(&registry);
    CHECK(!usbw_begin(&registry, &tx, &authorization, &identity, 1, &ownership));
    CHECK(registry.last_error == USBW_ERROR_INVALID_AUTHORIZATION);

    fill_authorization(&authorization, &identity);
    fill_ownership(&ownership, &authorization);
    zero_bytes(authorization.run_id, sizeof(authorization.run_id));
    usbw_registry_init(&registry);
    CHECK(!usbw_begin(&registry, &tx, &authorization, &identity, 1, &ownership));
    CHECK(registry.last_error == USBW_ERROR_INVALID_AUTHORIZATION);

    return 0;
}

static int
test_ownership_assertions(void)
{
    for (unsigned test_case = 0; test_case < 10; ++test_case) {
        usbw_registry_t registry;
        usbw_txn_t tx;
        usbw_authorization_t authorization;
        usbw_identity_t identity;
        usbw_ownership_t ownership;

        fill_identity(&identity);
        fill_authorization(&authorization, &identity);
        fill_ownership(&ownership, &authorization);
        switch (test_case) {
        case 0: ownership.owner_reservation_verified = 0; break;
        case 1: ownership.metadata_clear_verified = 0; break;
        case 2: ownership.snapshot_verified = 0; break;
        case 3: ownership.snapshot_digest[0] ^= 1; break;
        case 4: ownership.fresh_physical_confirmation = 0; break;
        case 5: ownership.confirmation_run_id[0] ^= 1; break;
        case 6: ownership.confirmation_authorization_digest[0] ^= 1; break;
        case 7: ownership.known_not_boot_device = 0; break;
        case 8: ownership.known_not_root_device = 0; break;
        case 9: ownership.known_no_mounted_descendants = 0; break;
        }
        usbw_registry_init(&registry);
        CHECK(!usbw_begin(&registry, &tx, &authorization, &identity, 1,
                          &ownership));
        CHECK(registry.last_error != USBW_ERROR_NONE);
    }

    /* Also reject system/root use, open handles, and another retained owner. */
    for (unsigned test_case = 0; test_case < 3; ++test_case) {
        usbw_registry_t registry;
        usbw_txn_t tx;
        usbw_authorization_t authorization;
        usbw_identity_t identity;
        usbw_ownership_t ownership;

        fill_identity(&identity);
        fill_authorization(&authorization, &identity);
        fill_ownership(&ownership, &authorization);
        if (test_case == 0) ownership.known_not_system_device = 0;
        if (test_case == 1) ownership.known_no_open_handles = 0;
        if (test_case == 2) ownership.known_no_other_retained_owners = 0;
        usbw_registry_init(&registry);
        CHECK(!usbw_begin(&registry, &tx, &authorization, &identity, 1,
                          &ownership));
    }
    return 0;
}

static int
test_exclusive_lease_and_replay(void)
{
    usbw_registry_t registry;
    usbw_txn_t first;
    usbw_txn_t second;
    usbw_authorization_t first_auth;
    usbw_authorization_t second_auth;
    usbw_identity_t identity;
    usbw_ownership_t first_owner;
    usbw_ownership_t second_owner;
    uint8_t wrong_run_id[USBW_RUN_ID_SIZE];

    fill_identity(&identity);
    fill_authorization(&first_auth, &identity);
    fill_ownership(&first_owner, &first_auth);
    fill_authorization(&second_auth, &identity);
    fill_ownership(&second_owner, &second_auth);
    usbw_registry_init(&registry);

    CHECK(usbw_begin(&registry, &first, &first_auth, &identity, 1,
                     &first_owner));
    CHECK(!usbw_begin(&registry, &second, &second_auth, &identity, 1,
                      &second_owner));
    CHECK(registry.last_error == USBW_ERROR_LEASE_BUSY);
    CHECK(registry.active_tx == &first);

    for (size_t i = 0; i < sizeof(wrong_run_id); ++i)
        wrong_run_id[i] = (uint8_t)(first_auth.run_id[i] ^ 0x80u);
    CHECK(!usbw_preflight(&first, &identity, wrong_run_id, true));
    CHECK(first.state == USBW_STATE_REJECTED);
    CHECK(registry.active_tx == NULL);

    /* A used run ID remains rejected even after a pre-submission abort. */
    CHECK(!usbw_begin(&registry, &second, &first_auth, &identity, 1,
                      &first_owner));
    CHECK(registry.last_error == USBW_ERROR_REPLAYED_RUN_ID);
    return 0;
}

static int
test_successful_ordering(void)
{
    usbw_registry_t registry;
    usbw_txn_t tx;
    usbw_authorization_t authorization;
    usbw_identity_t identity;
    usbw_ownership_t ownership;
    mock_transport_t mock = {0};
    uint8_t write_cdb[10];
    uint8_t write_cbw[31];

    CHECK(begin_valid(&registry, &tx, &authorization, &identity, &ownership));
    CHECK(!usbw_preflight(&tx, &identity, authorization.run_id, false));
    CHECK(tx.state == USBW_STATE_REJECTED);
    CHECK(registry.active_tx == NULL);

    CHECK(begin_valid(&registry, &tx, &authorization, &identity, &ownership));
    /* Authorization alone is insufficient: no write/flush callback is reached. */
    CHECK(!mock_write_submit(&mock, &tx, &identity, authorization.run_id,
                             TEST_WRITE_LBA, TEST_WRITE_BLOCKS,
                             TEST_TRANSFER_BYTES));
    CHECK(!mock_flush_submit(&mock, &tx, &identity, authorization.run_id,
                             TEST_WRITE_LBA, TEST_WRITE_BLOCKS));
    CHECK(mock.write_cbw_calls == 0 && mock.flush_cbw_calls == 0);
    CHECK(usbw_preflight(&tx, &identity, authorization.run_id, true));
    CHECK(!mock_flush_submit(&mock, &tx, &identity, authorization.run_id,
                             TEST_WRITE_LBA, TEST_WRITE_BLOCKS));
    CHECK(mock.flush_cbw_calls == 0);
    CHECK(usbw_write_request_is_authorized(
        &tx, &identity, authorization.run_id, TEST_WRITE_LBA,
        TEST_WRITE_BLOCKS, TEST_TRANSFER_BYTES));

    CHECK(usbw_write10_cdb(write_cdb, TEST_WRITE_LBA,
                           (uint32_t)TEST_WRITE_BLOCKS));
    CHECK(usbw_build_cbw(write_cbw, TEST_BOT_TAG, 0, write_cdb,
                         sizeof(write_cdb), TEST_BLOCK_SIZE,
                         TEST_TRANSFER_BYTES));
    CHECK(usbw_validate_cbw(write_cbw, sizeof(write_cbw), TEST_BOT_TAG,
                            TEST_BLOCK_SIZE, TEST_TRANSFER_BYTES));
    CHECK(mock_write_submit(&mock, &tx, &identity, authorization.run_id,
                            TEST_WRITE_LBA, TEST_WRITE_BLOCKS,
                            TEST_TRANSFER_BYTES));
    CHECK(mock.write_cbw_calls == 1);

    /* Flush is forbidden until the write has a passed completion. */
    CHECK(!mock_flush_submit(&mock, &tx, &identity, authorization.run_id,
                             TEST_WRITE_LBA, TEST_WRITE_BLOCKS));
    CHECK(mock.flush_cbw_calls == 0);
    CHECK(!usbw_readback_completed(&tx, &identity, authorization.run_id, true));
    CHECK(!usbw_finish(&registry, &tx));
    CHECK(usbw_write_completed(&tx, true));

    /* Flush range is bound exactly to the submitted write range. */
    CHECK(!mock_flush_submit(&mock, &tx, &identity, authorization.run_id,
                             TEST_WRITE_LBA + 1, TEST_WRITE_BLOCKS));
    CHECK(tx.state == USBW_STATE_OUTCOME_UNKNOWN);
    CHECK(mock.flush_cbw_calls == 0);
    CHECK(usbw_lease_is_frozen(&registry, &tx));
    CHECK(!usbw_retry_allowed(&tx) && !usbw_restore_allowed(&tx));
    return 0;
}

static int
test_write_bounds_no_submit(void)
{
    static const struct {
        uint64_t lba;
        uint64_t blocks;
        uint64_t bytes;
    } cases[] = {
        { TEST_SCRATCH_LBA - 1, 1, TEST_BLOCK_SIZE },
        { TEST_SCRATCH_LBA + TEST_SCRATCH_BLOCKS - 1, 2,
          2 * TEST_BLOCK_SIZE },
        { UINT64_MAX, 2, 2 * TEST_BLOCK_SIZE },
        { TEST_WRITE_LBA, 0, 0 },
        { TEST_WRITE_LBA, TEST_WRITE_BLOCKS, TEST_BLOCK_SIZE },
        { TEST_SCRATCH_LBA, 9, 9 * TEST_BLOCK_SIZE }
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        usbw_registry_t registry;
        usbw_txn_t tx;
        usbw_authorization_t authorization;
        usbw_identity_t identity;
        usbw_ownership_t ownership;
        mock_transport_t mock = {0};

        CHECK(begin_valid(&registry, &tx, &authorization, &identity,
                          &ownership));
        CHECK(usbw_preflight(&tx, &identity, authorization.run_id, true));
        CHECK(!usbw_write_request_is_authorized(
            &tx, &identity, authorization.run_id, cases[i].lba,
            cases[i].blocks, cases[i].bytes));
        CHECK(!mock_write_submit(&mock, &tx, &identity,
                                 authorization.run_id, cases[i].lba,
                                 cases[i].blocks, cases[i].bytes));
        CHECK(mock.write_cbw_calls == 0);
        CHECK(tx.write_submissions == 0);
        CHECK(tx.state == USBW_STATE_REJECTED);
        CHECK(registry.active_tx == NULL);
    }
    return 0;
}

static int
test_successful_transaction(void)
{
    usbw_registry_t registry;
    usbw_txn_t tx;
    usbw_authorization_t authorization;
    usbw_identity_t identity;
    usbw_ownership_t ownership;
    mock_transport_t mock = {0};
    uint8_t write_cdb[10];
    uint8_t flush_cdb[10];
    uint8_t write_cbw[31];
    uint8_t flush_cbw[31];

    CHECK(begin_valid(&registry, &tx, &authorization, &identity, &ownership));
    CHECK(usbw_preflight(&tx, &identity, authorization.run_id, true));
    CHECK(usbw_write_request_is_authorized(
        &tx, &identity, authorization.run_id, TEST_WRITE_LBA,
        TEST_WRITE_BLOCKS, TEST_TRANSFER_BYTES));
    CHECK(usbw_write10_cdb(write_cdb, TEST_WRITE_LBA,
                           (uint32_t)TEST_WRITE_BLOCKS));
    CHECK(usbw_build_cbw(write_cbw, TEST_BOT_TAG, 0, write_cdb,
                         sizeof(write_cdb), TEST_BLOCK_SIZE,
                         TEST_TRANSFER_BYTES));
    CHECK(usbw_validate_cbw(write_cbw, sizeof(write_cbw), TEST_BOT_TAG,
                            TEST_BLOCK_SIZE, TEST_TRANSFER_BYTES));
    CHECK(mock_write_submit(&mock, &tx, &identity, authorization.run_id,
                            TEST_WRITE_LBA, TEST_WRITE_BLOCKS,
                            TEST_TRANSFER_BYTES));
    CHECK(usbw_write_completed(&tx, true));

    CHECK(usbw_sync_cache10_cdb(flush_cdb, TEST_WRITE_LBA,
                                (uint32_t)TEST_WRITE_BLOCKS));
    CHECK(usbw_build_cbw(flush_cbw, TEST_BOT_TAG + 1, 0, flush_cdb,
                         sizeof(flush_cdb), TEST_BLOCK_SIZE, 0));
    CHECK(usbw_validate_cbw(flush_cbw, sizeof(flush_cbw), TEST_BOT_TAG + 1,
                            TEST_BLOCK_SIZE, 0));
    CHECK(mock_flush_submit(&mock, &tx, &identity, authorization.run_id,
                            TEST_WRITE_LBA, TEST_WRITE_BLOCKS));
    CHECK(mock.flush_cbw_calls == 1);
    CHECK(usbw_flush_completed(&tx, true));
    CHECK(usbw_readback_completed(&tx, &identity, authorization.run_id, true));
    CHECK(usbw_finish(&registry, &tx));
    CHECK(tx.state == USBW_STATE_COMPLETE);
    CHECK(registry.active_tx == NULL);
    CHECK(!usbw_lease_is_frozen(&registry, &tx));
    CHECK(!usbw_retry_allowed(&tx) && !usbw_restore_allowed(&tx));
    CHECK(!mock_write_submit(&mock, &tx, &identity, authorization.run_id,
                             TEST_WRITE_LBA, TEST_WRITE_BLOCKS,
                             TEST_TRANSFER_BYTES));
    CHECK(mock.write_cbw_calls == 1);
    return 0;
}

typedef enum injected_fault {
    FAULT_MALFORMED_CBW,
    FAULT_SHORT_CBW,
    FAULT_SHORT_DATA_OUT,
    FAULT_SHORT_CSW,
    FAULT_MALFORMED_CSW,
    FAULT_MISMATCHED_CSW,
    FAULT_RESIDUE,
    FAULT_CSW_FAILED_STATUS,
    FAULT_CSW_PHASE_ERROR,
    FAULT_DISCONNECT,
    FAULT_TIMEOUT,
    FAULT_ENDPOINT_STALL_RESET_OK,
    FAULT_RESET_FAILURE,
    FAULT_DMA_UNCERTAIN,
    FAULT_LEASE_MISMATCH,
    FAULT_FLUSH_TIMEOUT,
    FAULT_FLUSH_ERROR,
    FAULT_READBACK_MISMATCH
} injected_fault_t;

static int
test_injected_fault(injected_fault_t fault)
{
    usbw_registry_t registry;
    usbw_txn_t tx;
    usbw_authorization_t authorization;
    usbw_identity_t identity;
    usbw_ownership_t ownership;
    mock_transport_t mock = {0};
    uint8_t cdb[10];
    uint8_t cbw[31];
    uint8_t csw[13] = {0};
    uint32_t expected_cbw_calls;

    CHECK(begin_valid(&registry, &tx, &authorization, &identity, &ownership));
    CHECK(usbw_preflight(&tx, &identity, authorization.run_id, true));
    CHECK(usbw_write_request_is_authorized(
        &tx, &identity, authorization.run_id, TEST_WRITE_LBA,
        TEST_WRITE_BLOCKS, TEST_TRANSFER_BYTES));
    CHECK(usbw_write10_cdb(cdb, TEST_WRITE_LBA,
                           (uint32_t)TEST_WRITE_BLOCKS));
    CHECK(usbw_build_cbw(cbw, TEST_BOT_TAG, 0, cdb, sizeof(cdb),
                         TEST_BLOCK_SIZE, TEST_TRANSFER_BYTES));
    CHECK(usbw_validate_cbw(cbw, sizeof(cbw), TEST_BOT_TAG,
                            TEST_BLOCK_SIZE, TEST_TRANSFER_BYTES));

    if (fault == FAULT_MALFORMED_CBW) {
        cbw[0] ^= 0xff;
        CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), TEST_BOT_TAG,
                                 TEST_BLOCK_SIZE, TEST_TRANSFER_BYTES));
        CHECK(mock.write_cbw_calls == 0 && mock.data_out_calls == 0 &&
              mock.csw_in_calls == 0);
        CHECK(tx.write_submissions == 0);
        CHECK(tx.state == USBW_STATE_PREFLIGHT_VERIFIED);
        return 0;
    }

    CHECK(mock_write_submit(&mock, &tx, &identity, authorization.run_id,
                            TEST_WRITE_LBA, TEST_WRITE_BLOCKS,
                            TEST_TRANSFER_BYTES));
    CHECK(mock.write_cbw_calls == 1);

    if (fault == FAULT_FLUSH_TIMEOUT || fault == FAULT_FLUSH_ERROR) {
        CHECK(usbw_write_completed(&tx, true));
        CHECK(mock_flush_submit(&mock, &tx, &identity, authorization.run_id,
                                TEST_WRITE_LBA, TEST_WRITE_BLOCKS));
        if (fault == FAULT_FLUSH_TIMEOUT)
            CHECK(usbw_mark_uncertain(&registry, &tx, false));
        else
            CHECK(!usbw_flush_completed(&tx, false));
        goto assert_unknown;
    }
    if (fault == FAULT_READBACK_MISMATCH) {
        CHECK(usbw_write_completed(&tx, true));
        CHECK(mock_flush_submit(&mock, &tx, &identity, authorization.run_id,
                                TEST_WRITE_LBA, TEST_WRITE_BLOCKS));
        CHECK(usbw_flush_completed(&tx, true));
        CHECK(!usbw_readback_completed(&tx, &identity, authorization.run_id,
                                       false));
        CHECK(tx.state == USBW_STATE_OUTCOME_UNKNOWN);
        CHECK(tx.last_error == USBW_ERROR_READBACK_FAILED);
        CHECK(tx.write_submissions == 1 && tx.flush_submissions == 1);
        CHECK(tx.outcome_unknown == 1 && tx.dma_quarantined == 0);
        CHECK(registry.lease_frozen == 1 && usbw_lease_is_frozen(&registry, &tx));
        CHECK(!usbw_retry_allowed(&tx) && !usbw_restore_allowed(&tx));
        CHECK(!usbw_finish(&registry, &tx));
        expected_cbw_calls = mock.write_cbw_calls;
        CHECK(!mock_write_submit(&mock, &tx, &identity, authorization.run_id,
                                 TEST_WRITE_LBA, TEST_WRITE_BLOCKS,
                                 TEST_TRANSFER_BYTES));
        CHECK(mock.write_cbw_calls == expected_cbw_calls);
        return 0;
    }
    if (fault == FAULT_LEASE_MISMATCH) {
        ++registry.active_lease_token;
        CHECK(!usbw_write_completed(&tx, true));
        goto assert_unknown;
    }

    switch (fault) {
    case FAULT_SHORT_CBW:
    case FAULT_DISCONNECT:
    case FAULT_TIMEOUT:
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_SHORT_DATA_OUT:
        ++mock.data_out_calls;
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_SHORT_CSW:
        ++mock.data_out_calls;
        ++mock.csw_in_calls;
        put_le32(csw, UINT32_C(0x53425355));
        put_le32(csw + 4, TEST_BOT_TAG);
        CHECK(!usbw_validate_csw(csw, sizeof(csw) - 1, TEST_BOT_TAG,
                                 TEST_TRANSFER_BYTES, TEST_TRANSFER_BYTES));
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_MALFORMED_CSW:
        ++mock.data_out_calls;
        ++mock.csw_in_calls;
        put_le32(csw, UINT32_C(0x53425355));
        put_le32(csw + 4, TEST_BOT_TAG);
        csw[0] ^= 0x80;
        CHECK(!usbw_validate_csw(csw, sizeof(csw), TEST_BOT_TAG,
                                 TEST_TRANSFER_BYTES, TEST_TRANSFER_BYTES));
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_MISMATCHED_CSW:
        ++mock.data_out_calls;
        ++mock.csw_in_calls;
        put_le32(csw, UINT32_C(0x53425355));
        put_le32(csw + 4, TEST_BOT_TAG + 1);
        CHECK(!usbw_validate_csw(csw, sizeof(csw), TEST_BOT_TAG,
                                 TEST_TRANSFER_BYTES, TEST_TRANSFER_BYTES));
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_RESIDUE:
        ++mock.data_out_calls;
        ++mock.csw_in_calls;
        put_le32(csw, UINT32_C(0x53425355));
        put_le32(csw + 4, TEST_BOT_TAG);
        put_le32(csw + 8, 1);
        CHECK(!usbw_validate_csw(csw, sizeof(csw), TEST_BOT_TAG,
                                 TEST_TRANSFER_BYTES,
                                 TEST_TRANSFER_BYTES - 1));
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_CSW_FAILED_STATUS:
    case FAULT_CSW_PHASE_ERROR:
        ++mock.data_out_calls;
        ++mock.csw_in_calls;
        put_le32(csw, UINT32_C(0x53425355));
        put_le32(csw + 4, TEST_BOT_TAG);
        csw[12] = fault == FAULT_CSW_PHASE_ERROR ? 2 : 1;
        CHECK(!usbw_validate_csw(csw, sizeof(csw), TEST_BOT_TAG,
                                 TEST_TRANSFER_BYTES, TEST_TRANSFER_BYTES));
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_ENDPOINT_STALL_RESET_OK:
        ++mock.clear_halt_calls;
        ++mock.reset_calls;
        CHECK(mock.clear_halt_calls == 1 && mock.reset_calls == 1);
        /* BOT recovery alone does not prove the controller released DMA. */
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_RESET_FAILURE:
        ++mock.clear_halt_calls;
        ++mock.reset_calls;
        CHECK(mock.clear_halt_calls == 1 && mock.reset_calls == 1);
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_DMA_UNCERTAIN:
        CHECK(usbw_mark_uncertain(&registry, &tx, false));
        break;
    case FAULT_LEASE_MISMATCH:
    case FAULT_MALFORMED_CBW:
    case FAULT_FLUSH_TIMEOUT:
    case FAULT_FLUSH_ERROR:
    case FAULT_READBACK_MISMATCH:
        return __LINE__;
    }

assert_unknown:
    CHECK(tx.state == USBW_STATE_OUTCOME_UNKNOWN);
    CHECK(tx.outcome_unknown == 1);
    CHECK(tx.write_submissions == 1);
    CHECK(registry.lease_frozen == 1);
    CHECK(usbw_lease_is_frozen(&registry, &tx));
    CHECK(!usbw_retry_allowed(&tx));
    CHECK(!usbw_restore_allowed(&tx));
    CHECK(!usbw_finish(&registry, &tx));
    CHECK(registry.active_tx == &tx);

    CHECK(tx.dma_quarantined == 1);

    /* A later proof of DMA quiescence only clears quarantine. */
    if (tx.dma_quarantined != 0 && fault != FAULT_LEASE_MISMATCH) {
        CHECK(usbw_mark_uncertain(&registry, &tx, true));
        CHECK(tx.dma_quarantined == 0);
        CHECK(tx.state == USBW_STATE_OUTCOME_UNKNOWN);
        CHECK(usbw_lease_is_frozen(&registry, &tx));
        CHECK(!usbw_retry_allowed(&tx) && !usbw_restore_allowed(&tx));
    }

    expected_cbw_calls = mock.write_cbw_calls;
    CHECK(!mock_write_submit(&mock, &tx, &identity, authorization.run_id,
                             TEST_WRITE_LBA, TEST_WRITE_BLOCKS,
                             TEST_TRANSFER_BYTES));
    CHECK(mock.write_cbw_calls == expected_cbw_calls);
    return 0;
}

__declspec(dllexport) int
validate_usb_write_host(void)
{
    CHECK(usbw_cdb_selftest() == 0);
    CHECK(test_identity_binding() == 0);
    CHECK(test_begin_rejections() == 0);
    CHECK(test_ownership_assertions() == 0);
    CHECK(test_exclusive_lease_and_replay() == 0);
    CHECK(test_successful_ordering() == 0);
    CHECK(test_write_bounds_no_submit() == 0);
    CHECK(test_successful_transaction() == 0);

    for (injected_fault_t fault = FAULT_MALFORMED_CBW;
         fault <= FAULT_FLUSH_ERROR; ++fault)
        CHECK(test_injected_fault(fault) == 0);
    return 0;
}
