#ifndef SEYRIX_USB_STORAGE_H
#define SEYRIX_USB_STORAGE_H
#include <seyrix/block.h>
struct usb_storage_interface {
    uint8_t configuration, interface, in, out;
    uint8_t class_code, subclass, protocol;
    uint16_t in_packet, out_packet;
    uint8_t in_burst, out_burst;
    bool in_companion, out_companion;
};
bool usb_storage_configuration(const uint8_t *, size_t, struct usb_storage_interface *);
enum usb_bulk_result { USB_BULK_OK, USB_BULK_STALL, USB_BULK_TIMEOUT, USB_BULK_GONE, USB_BULK_IO };
enum usb_scsi_result { USB_SCSI_OK, USB_SCSI_FAILED, USB_SCSI_TRANSPORT, USB_SCSI_TIMEOUT, USB_SCSI_GONE };
struct usb_sense { uint8_t key, asc, ascq; };
enum usb_scsi_discovery_stage { USB_SCSI_DISCOVERY_NONE, USB_SCSI_DISCOVERY_INQUIRY,
    USB_SCSI_DISCOVERY_TEST_UNIT_READY, USB_SCSI_DISCOVERY_READ_CAPACITY10,
    USB_SCSI_DISCOVERY_READ_CAPACITY16 };
enum usb_scsi_discovery_failure { USB_SCSI_DISCOVERY_NO_FAILURE, USB_SCSI_DISCOVERY_TRANSPORT_FAILURE,
    USB_SCSI_DISCOVERY_COMMAND_REJECTED, USB_SCSI_DISCOVERY_DEVICE_NOT_READY,
    USB_SCSI_DISCOVERY_INVALID_RESPONSE };
enum usb_storage_identity_failure { USB_STORAGE_IDENTITY_NO_FAILURE, USB_STORAGE_IDENTITY_TRANSPORT_FAILURE,
    USB_STORAGE_IDENTITY_COMMAND_REJECTED, USB_STORAGE_IDENTITY_INVALID_RESPONSE };
struct usb_bot {
    void *context;
    enum usb_bulk_result (*bulk)(void *, bool, void *, size_t, size_t *);
    bool (*clear)(void *, bool);
    bool (*reset)(void *);
    void (*delay)(void *);
    uint32_t tag;
    struct usb_sense sense;
    uint64_t blocks;
    uint32_t sector;
    char vendor[9], product[17], revision[5];
    enum usb_scsi_discovery_stage discovery_stage;
    enum usb_scsi_discovery_failure discovery_failure;
    enum usb_scsi_result discovery_result;
    enum usb_storage_identity_failure identity_failure;
    enum usb_scsi_result identity_result;
    uint8_t identity_failure_page;
    bool removable, online;
    bool inquiry_valid, geometry_valid;
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    bool experiment_used;
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    uint8_t fault_point;
    bool (*fault_gate)(void *,unsigned int);
    bool fault_fired;
#endif
#endif
};
bool usb_cbw(uint8_t [31], uint32_t, const uint8_t *, unsigned int, uint32_t);
enum usb_scsi_result usb_csw(const uint8_t *, size_t, uint32_t, uint32_t, uint32_t);
bool usb_sense_parse(const uint8_t *, size_t, struct usb_sense *);
bool usb_capacity(const uint8_t *, size_t, bool, uint64_t *, uint32_t *);
bool usb_read_cdb(uint8_t [16], unsigned int *, uint64_t, uint32_t, uint64_t);
enum usb_scsi_result usb_bot_command(struct usb_bot *, const uint8_t *, unsigned int, void *, size_t);
enum usb_scsi_result usb_scsi_command(struct usb_bot *, const uint8_t *, unsigned int, void *, size_t);
bool usb_scsi_discover(struct usb_bot *);
const char *usb_scsi_result_name(enum usb_scsi_result);
const char *usb_scsi_discovery_stage_name(enum usb_scsi_discovery_stage);
const char *usb_scsi_discovery_failure_name(enum usb_scsi_discovery_failure);
const char *usb_storage_identity_failure_name(enum usb_storage_identity_failure);
void usb_storage_report(void);
bool usb_storage_online(void *);
#if defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) || defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) || defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
bool usb_storage_identity_vpd(struct usb_bot *,uint8_t [255],size_t *,uint8_t [255],size_t *);
#endif
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
enum usb_storage_experiment_operation {
    USB_STORAGE_EXPERIMENT_OP_PREWRITE_READ,
    USB_STORAGE_EXPERIMENT_OP_WRITE,
    USB_STORAGE_EXPERIMENT_OP_FLUSH,
    USB_STORAGE_EXPERIMENT_OP_READBACK
};
enum usb_storage_experiment_fault_point {
    USB_STORAGE_FAULT_POINT_NONE,
    USB_STORAGE_FAULT_POINT_WRITE_CBW,
    USB_STORAGE_FAULT_POINT_WRITE_DATA_OUT,
    USB_STORAGE_FAULT_POINT_WRITE_CSW,
    USB_STORAGE_FAULT_POINT_FLUSH_CBW,
    USB_STORAGE_FAULT_POINT_FLUSH_CSW,
    USB_STORAGE_FAULT_POINT_READBACK_CBW,
    USB_STORAGE_FAULT_POINT_READBACK_DATA_IN,
    USB_STORAGE_FAULT_POINT_READBACK_CSW,
    USB_STORAGE_FAULT_POINT_AFTER_WRITE_DATA,
    USB_STORAGE_FAULT_POINT_BEFORE_READBACK
};
enum usb_storage_experiment_transport {
    USB_STORAGE_TRANSPORT_OK,
    USB_STORAGE_TRANSPORT_DEVICE_FAILED,
    USB_STORAGE_TRANSPORT_BULK_ERROR_COMPLETED,
    USB_STORAGE_TRANSPORT_DEVICE_GONE,
    USB_STORAGE_TRANSPORT_XHCI_COMPLETION_UNCERTAIN,
    USB_STORAGE_TRANSPORT_BOT_PROTOCOL_ERROR,
    USB_STORAGE_TRANSPORT_FAULT_GATE_FAILED
};
enum usb_storage_experiment_fault_kind {
    USB_STORAGE_FAULT_NONE,
    USB_STORAGE_FAULT_DISCONNECT_AFTER_WRITE_DATA,
    USB_STORAGE_FAULT_DISCONNECT_BEFORE_READBACK,
    USB_STORAGE_FAULT_LOSE_XHCI_WRITE_DATA_COMPLETION,
    USB_STORAGE_FAULT_DELAY_XHCI_WRITE_DATA_COMPLETION,
    USB_STORAGE_FAULT_LOSE_XHCI_FLUSH_CSW_COMPLETION,
    USB_STORAGE_FAULT_BACKEND_WRITE_ERROR,
    USB_STORAGE_FAULT_BACKEND_FLUSH_ERROR,
    USB_STORAGE_FAULT_BACKEND_READBACK_ERROR
};
enum usb_storage_experiment_transport_stage {
    USB_STORAGE_STAGE_NONE,
    USB_STORAGE_STAGE_PREWRITE_READ,
    USB_STORAGE_STAGE_WRITE_CBW,
    USB_STORAGE_STAGE_WRITE_DATA_OUT,
    USB_STORAGE_STAGE_WRITE_CSW,
    USB_STORAGE_STAGE_FLUSH_CBW,
    USB_STORAGE_STAGE_FLUSH_CSW,
    USB_STORAGE_STAGE_READBACK_CBW,
    USB_STORAGE_STAGE_READBACK_DATA_IN,
    USB_STORAGE_STAGE_READBACK_CSW
};
typedef bool (*usb_storage_fault_gate_fn)(void *,unsigned int);
enum usb_storage_experiment_result {
    USB_STORAGE_EXPERIMENT_REJECTED,
    USB_STORAGE_EXPERIMENT_PREFLIGHT_FAILED,
    USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN,
    USB_STORAGE_EXPERIMENT_PATTERN_VERIFIED
};
enum usb_storage_experiment_failure {
    USB_STORAGE_EXPERIMENT_FAILURE_NONE,
    USB_STORAGE_EXPERIMENT_FAILURE_PREFLIGHT_INVALID,
    USB_STORAGE_EXPERIMENT_FAILURE_PREWRITE_READ,
    USB_STORAGE_EXPERIMENT_FAILURE_SNAPSHOT_MISMATCH,
    USB_STORAGE_EXPERIMENT_FAILURE_WRITE_TRANSPORT_OR_CSW,
    USB_STORAGE_EXPERIMENT_FAILURE_WRITE_DEVICE_ERROR,
    USB_STORAGE_EXPERIMENT_FAILURE_WRITE_XHCI_COMPLETION,
    USB_STORAGE_EXPERIMENT_FAILURE_SYNCHRONIZE_CACHE,
    USB_STORAGE_EXPERIMENT_FAILURE_READBACK
};
enum usb_storage_experiment_result usb_storage_experimental_transaction(struct usb_bot *,struct block_device *,const void *,
    enum usb_storage_experiment_failure *,enum usb_storage_experiment_transport *,enum usb_storage_experiment_transport_stage *);
const char *usb_storage_experiment_transport_name(enum usb_storage_experiment_transport);
const char *usb_storage_experiment_stage_name(enum usb_storage_experiment_transport_stage);
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
const char *usb_storage_experiment_fault_point_name(enum usb_storage_experiment_fault_point);
#endif
#endif
#endif
