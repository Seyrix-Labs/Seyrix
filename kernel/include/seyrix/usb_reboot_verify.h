#ifndef SEYRIX_USB_REBOOT_VERIFY_H
#define SEYRIX_USB_REBOOT_VERIFY_H

#include <stdint.h>

#define USBV_MANIFEST_MAGIC "SYR8BVFY"
#define USBV_MANIFEST_VERSION UINT32_C(1)
#define USBV_RUN_ID_BYTES 32u
#define USBV_SERIAL_BYTES 64u
#define USBV_VENDOR_BYTES 9u
#define USBV_PRODUCT_BYTES 17u
#define USBV_REVISION_BYTES 5u
#define USBV_VPD_BYTES 255u
#define USBV_SCRATCH_BYTES 4096u

/* This packed record is an externally generated, read-only boot module. Its
 * final word is CRC-32/ISO-HDLC over every preceding byte. It is not an
 * authorization record and cannot enable a write operation. */
#pragma pack(push, 1)
struct usb_reboot_verify_manifest {
    uint8_t magic[8];
    uint32_t version;
    uint32_t size;
    uint64_t created_unix;
    uint64_t expires_unix;
    uint32_t flags;
    char run_id[USBV_RUN_ID_BYTES];

    uint16_t controller_vendor;
    uint16_t controller_device;
    uint16_t controller_segment;
    uint8_t controller_bus;
    uint8_t controller_slot;
    uint8_t controller_function;

    uint16_t usb_vid;
    uint16_t usb_pid;
    uint16_t usb_bcd_device;
    uint8_t root_port;
    uint8_t depth;
    uint32_t route;
    uint8_t serial_length;
    char serial[USBV_SERIAL_BYTES];
    char inquiry_vendor[USBV_VENDOR_BYTES];
    char inquiry_product[USBV_PRODUCT_BYTES];
    char inquiry_revision[USBV_REVISION_BYTES];

    uint8_t storage_configuration;
    uint8_t storage_interface;
    uint8_t storage_in_endpoint;
    uint8_t storage_out_endpoint;
    uint16_t storage_in_packet;
    uint16_t storage_out_packet;
    uint8_t storage_in_burst;
    uint8_t storage_out_burst;
    uint8_t storage_companion_flags;

    uint16_t vpd80_length;
    uint8_t vpd80[USBV_VPD_BYTES];
    uint16_t vpd83_length;
    uint8_t vpd83[USBV_VPD_BYTES];

    uint32_t sector_size;
    uint64_t block_count;
    uint64_t target_bytes;
    uint64_t scratch_lba;
    uint32_t scratch_count;
    uint8_t snapshot[USBV_SCRATCH_BYTES];
    uint8_t pattern[USBV_SCRATCH_BYTES];
    uint32_t crc32;
};
#pragma pack(pop)

#endif
