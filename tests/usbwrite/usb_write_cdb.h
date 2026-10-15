#ifndef SEYRIX_TESTS_USBWRITE_USB_WRITE_CDB_H
#define SEYRIX_TESTS_USBWRITE_USB_WRITE_CDB_H

/*
 * Host-only Phase 8B.1 SCSI/BOT builders. This module creates byte buffers
 * for validation and tests; it has no USB transport, DMA, kernel, or device
 * access path. Keep it under tests/usbwrite and out of product build targets.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USBW_MAX_TRANSFER_BYTES UINT32_C(4096)

/* Build only the explicitly supported, zero-flags CDBs with bounded ranges.
 * Counts must be nonzero and the complete range must fit the CDB's LBA width.
 * WRITE(10) and SYNCHRONIZE CACHE(10) are limited to 65535 blocks.
 */
bool usbw_write10_cdb(uint8_t out[10], uint64_t lba, uint32_t blocks);
bool usbw_write16_cdb(uint8_t out[16], uint64_t lba, uint32_t blocks);
bool usbw_sync_cache10_cdb(uint8_t out[10], uint64_t lba, uint32_t blocks);

/* Build one strict Bulk-Only Transport CBW for a supported WRITE or
 * SYNCHRONIZE CACHE CDB. The only supported data phase is a complete DATA-OUT
 * WRITE whose byte count equals blocks * block_size exactly, capped at the
 * 4096-byte owned BOT bounce buffer. Flush has no data phase and requires
 * data_bytes == 0. Tag is nonzero; only LUN 0 is accepted, matching the
 * Phase 8B target authorization design.
 * Call usbw_write_request_is_authorized before constructing a WRITE CBW, then
 * usbw_write_submitted immediately before handing that CBW to a transport.
 * These builders validate encoding and never authorize a target.
 */
bool usbw_build_cbw(uint8_t out[31], uint32_t tag, uint8_t lun,
                    const uint8_t *cdb, uint8_t cdb_len,
                    uint32_t block_size, uint32_t data_bytes);

/* Validate an exact BOT CBW against its expected nonzero tag, block size and
 * transfer byte count. Only LUN 0, zero flags, the strict supported CDBs,
 * zero CDB padding and transfers up to USBW_MAX_TRANSFER_BYTES are accepted.
 */
bool usbw_validate_cbw(const uint8_t *cbw, size_t length, uint32_t tag,
                       uint32_t block_size, uint32_t expected_data_bytes);

/* Return true only for an exact, passed CSW for this nonzero tag and a
 * complete transfer (actual_bytes == expected_bytes, zero residue). This
 * deliberately treats short/uncertain transfers and all non-passed statuses
 * as failure, including an otherwise well-formed failed-command CSW.
 */
bool usbw_validate_csw(const uint8_t *csw, size_t length, uint32_t tag,
                       uint32_t expected_bytes, uint32_t actual_bytes);

#endif
