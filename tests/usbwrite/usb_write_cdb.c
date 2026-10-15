#include "usb_write_cdb.h"

#define USBW_CBW_SIGNATURE UINT32_C(0x43425355)
#define USBW_CSW_SIGNATURE UINT32_C(0x53425355)

enum usbw_command_kind {
    USBW_COMMAND_WRITE,
    USBW_COMMAND_FLUSH
};

static void put_be(uint8_t *out, uint64_t value, size_t bytes)
{
    while (bytes != 0) {
        out[--bytes] = (uint8_t)value;
        value >>= 8;
    }
}

static uint64_t get_be(const uint8_t *in, size_t bytes)
{
    uint64_t value = 0;
    for (size_t i = 0; i < bytes; ++i) {
        value = (value << 8) | in[i];
    }
    return value;
}

static void put_le32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

static uint32_t get_le32(const uint8_t *in)
{
    return (uint32_t)in[0] |
           ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) |
           ((uint32_t)in[3] << 24);
}

static void copy_bytes(uint8_t *out, const uint8_t *in, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        out[i] = in[i];
    }
}

static bool range_fits(uint64_t lba, uint32_t blocks, uint64_t max_lba)
{
    return blocks != 0 && lba <= max_lba &&
           (uint64_t)(blocks - 1) <= max_lba - lba;
}

bool usbw_write10_cdb(uint8_t out[10], uint64_t lba, uint32_t blocks)
{
    if (!out || blocks > UINT16_MAX || !range_fits(lba, blocks, UINT32_MAX)) {
        return false;
    }

    uint8_t cdb[10] = {0};
    cdb[0] = 0x2a;
    put_be(cdb + 2, lba, 4);
    put_be(cdb + 7, blocks, 2);
    copy_bytes(out, cdb, sizeof(cdb));
    return true;
}

bool usbw_write16_cdb(uint8_t out[16], uint64_t lba, uint32_t blocks)
{
    if (!out || !range_fits(lba, blocks, UINT64_MAX)) {
        return false;
    }

    uint8_t cdb[16] = {0};
    cdb[0] = 0x8a;
    put_be(cdb + 2, lba, 8);
    put_be(cdb + 10, blocks, 4);
    copy_bytes(out, cdb, sizeof(cdb));
    return true;
}

bool usbw_sync_cache10_cdb(uint8_t out[10], uint64_t lba, uint32_t blocks)
{
    if (!out || blocks > UINT16_MAX || !range_fits(lba, blocks, UINT32_MAX)) {
        return false;
    }

    uint8_t cdb[10] = {0};
    cdb[0] = 0x35;
    put_be(cdb + 2, lba, 4);
    put_be(cdb + 7, blocks, 2);
    copy_bytes(out, cdb, sizeof(cdb));
    return true;
}

static bool decode_supported_cdb(const uint8_t *cdb, uint8_t cdb_len,
                                 enum usbw_command_kind *kind,
                                 uint32_t *blocks)
{
    if (!cdb || !kind || !blocks) {
        return false;
    }

    uint64_t lba;
    uint64_t count;
    switch (cdb[0]) {
    case 0x2a:
        if (cdb_len != 10 || cdb[1] != 0 || cdb[6] != 0 || cdb[9] != 0) {
            return false;
        }
        lba = get_be(cdb + 2, 4);
        count = get_be(cdb + 7, 2);
        if (count == 0 || !range_fits(lba, (uint32_t)count, UINT32_MAX)) {
            return false;
        }
        *kind = USBW_COMMAND_WRITE;
        *blocks = (uint32_t)count;
        return true;
    case 0x8a:
        if (cdb_len != 16 || cdb[1] != 0 || cdb[14] != 0 || cdb[15] != 0) {
            return false;
        }
        lba = get_be(cdb + 2, 8);
        count = get_be(cdb + 10, 4);
        if (count == 0 || !range_fits(lba, (uint32_t)count, UINT64_MAX)) {
            return false;
        }
        *kind = USBW_COMMAND_WRITE;
        *blocks = (uint32_t)count;
        return true;
    case 0x35:
        if (cdb_len != 10 || cdb[1] != 0 || cdb[6] != 0 || cdb[9] != 0) {
            return false;
        }
        lba = get_be(cdb + 2, 4);
        count = get_be(cdb + 7, 2);
        if (count == 0 || !range_fits(lba, (uint32_t)count, UINT32_MAX)) {
            return false;
        }
        *kind = USBW_COMMAND_FLUSH;
        *blocks = (uint32_t)count;
        return true;
    default:
        return false;
    }
}

bool usbw_build_cbw(uint8_t out[31], uint32_t tag, uint8_t lun,
                    const uint8_t *cdb, uint8_t cdb_len,
                    uint32_t block_size, uint32_t data_bytes)
{
    enum usbw_command_kind kind;
    uint32_t blocks;
    if (!out || tag == 0 || lun != 0 || block_size == 0 ||
        cdb_len == 0 || cdb_len > 16 ||
        !decode_supported_cdb(cdb, cdb_len, &kind, &blocks)) {
        return false;
    }

    uint32_t transfer_bytes = 0;
    if (kind == USBW_COMMAND_WRITE) {
        if (blocks > UINT32_MAX / block_size) {
            return false;
        }
        transfer_bytes = blocks * block_size;
        if (transfer_bytes > USBW_MAX_TRANSFER_BYTES ||
            data_bytes != transfer_bytes) {
            return false;
        }
    } else if (data_bytes != 0) {
        return false;
    }

    /* BOT CBW fields are serialized little-endian; flags=0 means DATA-OUT,
     * and the upper reserved LUN bits stay clear. */
    uint8_t cbw[31] = {0};
    put_le32(cbw, USBW_CBW_SIGNATURE);
    put_le32(cbw + 4, tag);
    put_le32(cbw + 8, transfer_bytes);
    cbw[13] = lun;
    cbw[14] = cdb_len;
    copy_bytes(cbw + 15, cdb, cdb_len);
    copy_bytes(out, cbw, sizeof(cbw));
    return true;
}

bool usbw_validate_cbw(const uint8_t *cbw, size_t length, uint32_t tag,
                       uint32_t block_size, uint32_t expected_data_bytes)
{
    enum usbw_command_kind kind;
    uint32_t blocks;
    if (!cbw || length != 31 || tag == 0 || block_size == 0 ||
        get_le32(cbw) != USBW_CBW_SIGNATURE || get_le32(cbw + 4) != tag ||
        get_le32(cbw + 8) != expected_data_bytes || cbw[12] != 0 ||
        cbw[13] != 0 || cbw[14] == 0 || cbw[14] > 16 ||
        !decode_supported_cdb(cbw + 15, cbw[14], &kind, &blocks)) {
        return false;
    }

    uint32_t computed_bytes = 0;
    if (kind == USBW_COMMAND_WRITE) {
        if (blocks > UINT32_MAX / block_size) {
            return false;
        }
        computed_bytes = blocks * block_size;
        if (computed_bytes > USBW_MAX_TRANSFER_BYTES) {
            return false;
        }
    }
    if (computed_bytes != expected_data_bytes) {
        return false;
    }

    /* CBW reserves all CDB bytes after the declared CDB length. */
    for (size_t i = 15u + cbw[14]; i < 31u; ++i) {
        if (cbw[i] != 0) {
            return false;
        }
    }
    return true;
}

bool usbw_validate_csw(const uint8_t *csw, size_t length, uint32_t tag,
                       uint32_t expected_bytes, uint32_t actual_bytes)
{
    if (!csw || length != 13 || tag == 0 || actual_bytes != expected_bytes ||
        get_le32(csw) != USBW_CSW_SIGNATURE || get_le32(csw + 4) != tag ||
        get_le32(csw + 8) != 0 || csw[12] != 0) {
        return false;
    }
    return true;
}
