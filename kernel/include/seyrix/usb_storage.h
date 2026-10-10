#ifndef SEYRIX_USB_STORAGE_H
#define SEYRIX_USB_STORAGE_H
#include <seyrix/block.h>
struct usb_storage_interface {
    uint8_t configuration, interface, in, out;
    uint16_t in_packet, out_packet;
    uint8_t in_burst, out_burst;
    bool in_companion, out_companion;
};
bool usb_storage_configuration(const uint8_t *, size_t, struct usb_storage_interface *);
enum usb_bulk_result { USB_BULK_OK, USB_BULK_STALL, USB_BULK_TIMEOUT, USB_BULK_GONE, USB_BULK_IO };
enum usb_scsi_result { USB_SCSI_OK, USB_SCSI_FAILED, USB_SCSI_TRANSPORT, USB_SCSI_TIMEOUT, USB_SCSI_GONE };
struct usb_sense { uint8_t key, asc, ascq; };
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
    bool removable, online, writable, flushable;
};
bool usb_cbw(uint8_t [31], uint32_t, const uint8_t *, unsigned int, uint32_t);
enum usb_scsi_result usb_csw(const uint8_t *, size_t, uint32_t, uint32_t, uint32_t);
bool usb_sense_parse(const uint8_t *, size_t, struct usb_sense *);
bool usb_capacity(const uint8_t *, size_t, bool, uint64_t *, uint32_t *);
bool usb_read_cdb(uint8_t [16], unsigned int *, uint64_t, uint32_t, uint64_t);
enum usb_scsi_result usb_bot_command(struct usb_bot *, const uint8_t *, unsigned int, void *, size_t);
enum usb_scsi_result usb_scsi_command(struct usb_bot *, const uint8_t *, unsigned int, void *, size_t);
enum block_result usb_scsi_sync_cache(struct usb_bot *);
bool usb_scsi_discover(struct usb_bot *);
void usb_storage_report(void);
bool usb_storage_online(void *);
#endif
