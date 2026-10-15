#include "usb_write_cdb.h"

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)

static bool bytes_equal(const uint8_t *a, const uint8_t *b, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        if (a[i] != b[i]) return false;
    }
    return true;
}

static uint32_t get_le32(const uint8_t *in)
{
    return (uint32_t)in[0] |
           ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) |
           ((uint32_t)in[3] << 24);
}

static void put_le32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

__declspec(dllexport) int usbw_cdb_selftest(void)
{
    uint8_t cdb10[10];
    uint8_t cdb16[16];
    uint8_t cbw[31];
    uint8_t csw[13] = {0};

    CHECK(usbw_write10_cdb(cdb10, UINT64_C(0x12345678), 0x2345));
    const uint8_t expected10[10] = {
        0x2a, 0, 0x12, 0x34, 0x56, 0x78, 0, 0x23, 0x45, 0
    };
    CHECK(bytes_equal(cdb10, expected10, sizeof(expected10)));
    CHECK(usbw_write16_cdb(cdb16, UINT64_C(0x0123456789abcdef),
                           UINT32_C(0x10203040)));
    const uint8_t expected16[16] = {
        0x8a, 0, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab,
        0xcd, 0xef, 0x10, 0x20, 0x30, 0x40, 0, 0
    };
    CHECK(bytes_equal(cdb16, expected16, sizeof(expected16)));
    CHECK(usbw_sync_cache10_cdb(cdb10, UINT64_C(0x10203040), 0x5060));
    const uint8_t expected_sync[10] = {
        0x35, 0, 0x10, 0x20, 0x30, 0x40, 0, 0x50, 0x60, 0
    };
    CHECK(bytes_equal(cdb10, expected_sync, sizeof(expected_sync)));

    for (size_t i = 0; i < sizeof(cdb10); ++i) cdb10[i] = 0xa5;
    CHECK(!usbw_write10_cdb(cdb10, 0, 0));
    CHECK(cdb10[0] == 0xa5);
    CHECK(!usbw_write10_cdb(cdb10, UINT64_C(0x100000000), 1));
    CHECK(!usbw_write10_cdb(cdb10, UINT32_MAX, 2));
    CHECK(!usbw_write10_cdb(cdb10, 0, 65536));
    CHECK(!usbw_sync_cache10_cdb(cdb10, UINT32_MAX, 2));
    CHECK(!usbw_sync_cache10_cdb(cdb10, 0, 65536));
    CHECK(!usbw_write16_cdb(cdb16, UINT64_MAX, 2));
    CHECK(!usbw_write16_cdb(cdb16, 0, 0));
    CHECK(usbw_write16_cdb(cdb16, UINT64_MAX, 1));

    CHECK(usbw_write10_cdb(cdb10, 123, 2));
    CHECK(usbw_build_cbw(cbw, 0x1234, 0, cdb10, 10, 512, 1024));
    CHECK(get_le32(cbw) == UINT32_C(0x43425355));
    CHECK(get_le32(cbw + 4) == 0x1234);
    CHECK(get_le32(cbw + 8) == 1024);
    CHECK(cbw[12] == 0 && cbw[13] == 0 && cbw[14] == 10);
    CHECK(bytes_equal(cbw + 15, cdb10, 10));
    for (size_t i = 25; i < sizeof(cbw); ++i) CHECK(cbw[i] == 0);
    CHECK(usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw) - 1, 0x1234, 512, 1024));
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0, 512, 1024));
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x4321, 512, 1024));

    cbw[0] ^= 1;
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    cbw[0] ^= 1;
    cbw[12] = 0x80; /* DATA-IN is never accepted. */
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    cbw[12] = 0;
    cbw[13] = 1; /* only target LUN 0 is authorized */
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    cbw[13] = 0;
    cbw[14] = 9; /* wrong command length for WRITE(10) */
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    cbw[14] = 10;
    cbw[15] = 0x28; /* READ(10) is unsupported by the host write boundary. */
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    cbw[15] = 0x2a;
    cbw[8] ^= 1; /* wrong transfer length */
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    cbw[8] ^= 1;
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 4096, 1024));
    cbw[25] = 1; /* nonzero padding beyond the 10-byte CDB */
    CHECK(!usbw_validate_cbw(cbw, sizeof(cbw), 0x1234, 512, 1024));
    cbw[25] = 0;

    CHECK(!usbw_build_cbw(cbw, 9, 1, cdb10, 10, 512, 1024));
    CHECK(!usbw_build_cbw(cbw, 0, 0, cdb10, 10, 512, 1024));
    CHECK(!usbw_build_cbw(cbw, 1, 16, cdb10, 10, 512, 1024));
    CHECK(!usbw_build_cbw(cbw, 1, 0, cdb10, 9, 512, 1024));
    CHECK(!usbw_build_cbw(cbw, 1, 0, cdb10, 10, 512, 512));
    CHECK(!usbw_build_cbw(cbw, 1, 0, cdb10, 10, 512, UINT32_MAX));
    CHECK(!usbw_build_cbw(cbw, 1, 0, cdb10, 10, 0, 0));

    CHECK(usbw_write16_cdb(cdb16, UINT64_C(0x100000008), 2));
    CHECK(!usbw_build_cbw(cbw, 2, 0, cdb16, 16, 4096, 8192));
    CHECK(usbw_write16_cdb(cdb16, UINT64_C(0x100000008), 1));
    CHECK(usbw_build_cbw(cbw, 2, 0, cdb16, 16, 4096, 4096));
    CHECK(get_le32(cbw + 8) == USBW_MAX_TRANSFER_BYTES && cbw[14] == 16);
    CHECK(!usbw_build_cbw(cbw, 2, 0, cdb16, 16, UINT32_MAX, UINT32_MAX));
    CHECK(usbw_sync_cache10_cdb(cdb10, 10, 4));
    CHECK(usbw_build_cbw(cbw, 3, 0, cdb10, 10, 512, 0));
    CHECK(get_le32(cbw + 8) == 0 && cbw[12] == 0);
    CHECK(usbw_validate_cbw(cbw, sizeof(cbw), 3, 512, 0));
    CHECK(!usbw_build_cbw(cbw, 3, 0, cdb10, 10, 512, 1));

    /* CBW validation accepts no flags/reserved bits or unsupported opcodes. */
    cdb10[1] = 2; /* WRITE(10) reserved/DPO/FUA flag field */
    CHECK(!usbw_build_cbw(cbw, 4, 0, cdb10, 10, 512, 2048));
    cdb10[1] = 0;
    cdb10[6] = 1; /* group number reserved by this strict builder */
    CHECK(!usbw_build_cbw(cbw, 4, 0, cdb10, 10, 512, 2048));
    cdb10[6] = 0;
    cdb10[0] = 0x28; /* READ(10) is never exposed by this builder */
    CHECK(!usbw_build_cbw(cbw, 4, 0, cdb10, 10, 512, 2048));
    cdb10[0] = 0x35;
    cdb10[1] = 2; /* SYNCHRONIZE CACHE IMMED must stay clear */
    CHECK(!usbw_build_cbw(cbw, 4, 0, cdb10, 10, 512, 0));
    cdb10[1] = 0;

    put_le32(csw, UINT32_C(0x53425355));
    put_le32(csw + 4, 3);
    CHECK(usbw_validate_csw(csw, sizeof(csw), 3, 0, 0));
    CHECK(!usbw_validate_csw(csw, sizeof(csw) - 1, 3, 0, 0));
    CHECK(!usbw_validate_csw(csw, sizeof(csw), 0, 0, 0));
    CHECK(!usbw_validate_csw(csw, sizeof(csw), 4, 0, 0));
    CHECK(!usbw_validate_csw(csw, sizeof(csw), 3, 512, 511));
    CHECK(usbw_validate_csw(csw, sizeof(csw), 3, 512, 512));
    put_le32(csw + 8, 1);
    CHECK(!usbw_validate_csw(csw, sizeof(csw), 3, 0, 0));
    put_le32(csw + 8, 0);
    csw[12] = 1;
    CHECK(!usbw_validate_csw(csw, sizeof(csw), 3, 0, 0));
    csw[12] = 2;
    CHECK(!usbw_validate_csw(csw, sizeof(csw), 3, 0, 0));
    csw[12] = 0;
    put_le32(csw, 0);
    CHECK(!usbw_validate_csw(csw, sizeof(csw), 3, 0, 0));

    return 0;
}
