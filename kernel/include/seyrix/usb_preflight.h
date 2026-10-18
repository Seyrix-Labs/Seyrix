#ifndef SEYRIX_USB_PREFLIGHT_H
#define SEYRIX_USB_PREFLIGHT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_PREFLIGHT_MAX_PARTITIONS 16u
#define USB_PREFLIGHT_GPT_BYTES 16384u
#define USB_PREFLIGHT_CONFIG_BYTES 4096u
#define USB_PREFLIGHT_EXPECTED_BYTES UINT64_C(160041885696)
#define USB_PREFLIGHT_EXPECTED_BLOCKS UINT64_C(312581808)
#define USB_PREFLIGHT_EXPECTED_SECTOR 512u

enum usb_preflight_target_status {
    USB_PREFLIGHT_TARGET_CANDIDATE,
    USB_PREFLIGHT_TARGET_CONFIRMED,
    USB_PREFLIGHT_IDENTITY_INSUFFICIENT,
    USB_PREFLIGHT_TARGET_MISMATCH,
    USB_PREFLIGHT_MULTIPLE_CANDIDATES,
    USB_PREFLIGHT_DEVICE_UNAVAILABLE
};

enum usb_preflight_result {
    USB_PREFLIGHT_PASS,
    USB_PREFLIGHT_FAIL,
    USB_PREFLIGHT_INCONCLUSIVE,
    USB_PREFLIGHT_NOT_TESTED
};

enum usb_preflight_partition_status {
    USB_PREFLIGHT_PARTITION_NONE,
    USB_PREFLIGHT_PARTITION_MBR_VALID,
    USB_PREFLIGHT_PARTITION_GPT_VALID,
    USB_PREFLIGHT_PARTITION_INVALID,
    USB_PREFLIGHT_PARTITION_UNSUPPORTED,
    USB_PREFLIGHT_PARTITION_IO_ERROR,
    USB_PREFLIGHT_PARTITION_LIMIT
};

enum usb_preflight_partition_scheme {
    USB_PREFLIGHT_SCHEME_NONE,
    USB_PREFLIGHT_SCHEME_MBR,
    USB_PREFLIGHT_SCHEME_GPT
};

enum usb_preflight_vpd83_status {
    USB_PREFLIGHT_VPD83_ABSENT,
    USB_PREFLIGHT_VPD83_MALFORMED,
    USB_PREFLIGHT_VPD83_NO_LU_DESIGNATOR,
    USB_PREFLIGHT_VPD83_AMBIGUOUS,
    USB_PREFLIGHT_VPD83_VALID,
    USB_PREFLIGHT_VPD83_OUTPUT_TOO_SMALL
};

struct usb_preflight_identity {
    uint16_t pci_segment, pci_vendor, pci_device;
    uint8_t pci_bus, pci_slot, pci_function;
    uint16_t usb_vid, usb_pid, usb_revision;
    uint8_t device_class, device_subclass, device_protocol;
    uint8_t storage_interface_class, storage_interface_subclass, storage_interface_protocol;
    uint8_t root_port, hub_depth, lun;
    uint32_t route;
    char usb_serial[64];
    size_t usb_serial_length;
    bool usb_serial_valid;
    uint8_t usb_descriptor_snapshot[18];
    uint8_t storage_configuration_snapshot[USB_PREFLIGHT_CONFIG_BYTES];
    uint16_t storage_configuration_length;
    char inquiry_vendor[9], inquiry_product[17], inquiry_revision[5];
    bool inquiry_valid;
    uint64_t logical_blocks, capacity_bytes;
    uint32_t logical_sector_size;
    bool geometry_valid, removable, mass_storage, bot_supported;
    uint8_t vpd80[255], vpd83[255];
    size_t vpd80_length, vpd83_length;
};

struct usb_preflight_partition {
    uint32_t index;
    uint64_t first_lba, last_lba;
    uint8_t mbr_type;
    uint8_t type_guid[16], unique_guid[16];
};

struct usb_preflight_partition_table {
    enum usb_preflight_partition_scheme scheme;
    bool protective_mbr, primary_crc_valid, backup_crc_valid;
    uint32_t count;
    struct usb_preflight_partition partitions[USB_PREFLIGHT_MAX_PARTITIONS];
};

typedef bool (*usb_preflight_read_fn)(void *context, uint64_t lba, uint32_t count,
                                      void *buffer, size_t bytes);

bool usb_preflight_geometry(uint64_t logical_blocks, uint32_t sector_size,
                            uint64_t *capacity_bytes);
bool usb_preflight_target_candidate(const struct usb_preflight_identity *identity);
bool usb_preflight_identity_unchanged(const struct usb_preflight_identity *before,
                                     const struct usb_preflight_identity *after);
bool usb_preflight_vpd83_identifier(const uint8_t *page, size_t length,
                                    char *identifier, size_t capacity);
enum usb_preflight_vpd83_status usb_preflight_vpd83_identifier_status(
    const uint8_t *page, size_t length, char *identifier, size_t capacity);
const char *usb_preflight_vpd83_status_name(enum usb_preflight_vpd83_status status);
enum usb_preflight_target_status usb_preflight_target_classify(
    const struct usb_preflight_identity *devices, size_t device_count,
    size_t selected_index, bool operator_confirmed, size_t *candidate_count);
const char *usb_preflight_target_status_name(enum usb_preflight_target_status status);
const char *usb_preflight_result_name(enum usb_preflight_result result);
const char *usb_preflight_partition_status_name(enum usb_preflight_partition_status status);

enum usb_preflight_partition_status usb_preflight_partition_inspect(
    usb_preflight_read_fn read, void *context, uint64_t logical_blocks,
    uint32_t sector_size, struct usb_preflight_partition_table *table);

#endif
