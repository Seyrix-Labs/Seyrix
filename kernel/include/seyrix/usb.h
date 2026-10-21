#ifndef SEYRIX_USB_H
#define SEYRIX_USB_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define USB_CONFIG_MAX 4096u
#define USB_HUB_PORTS 8u
#define USB_HUB_DEPTH 2u
#define USB_CONFIGURATIONS 8u
struct usb_hub_descriptor { uint8_t ports, power_ticks, tt_think; uint16_t characteristics; };
bool usb_hub_descriptor(const uint8_t *data, size_t size, struct usb_hub_descriptor *hub);
bool usb_route_child(uint32_t parent, unsigned int depth, unsigned int port, uint32_t *route);
struct usb_keyboard_interface { uint8_t configuration, interface, endpoint, interval; uint16_t packet; };
bool usb_device_descriptor(const uint8_t *data, size_t size, unsigned int speed, uint16_t *packet);
bool usb_configuration(const uint8_t *data, size_t size, unsigned int desired_class, struct usb_keyboard_interface *interface);
bool usb_keyboard_configuration(const uint8_t *data, size_t size, struct usb_keyboard_interface *interface);
bool usb_mouse_configuration(const uint8_t *, size_t, struct usb_keyboard_interface *);
bool hid_mouse_report(const uint8_t *, size_t, int8_t *, int8_t *, uint8_t *);
bool hid_mouse_report_ex(const uint8_t *, size_t, int8_t *, int8_t *, uint8_t *, int8_t *);
typedef void (*hid_key_emit)(uint8_t, bool, void *);
typedef void (*hid_emit)(char c, void *context);
struct hid_keyboard { uint8_t previous[7]; };
bool hid_keyboard_events(struct hid_keyboard *, const uint8_t *, size_t, hid_emit, hid_key_emit, void *);

bool hid_keyboard_report(struct hid_keyboard *keyboard, const uint8_t *report, size_t size, hid_emit emit, void *context);
/* Returns whether any xHCI was discovered, even if bring-up failed. */
bool usb_init(void);
void usb_stats(void);
void usb_input_notice(void);
void usb_self_test(void);
void usb_topology_tick(void);
void usb_topology_start(void);
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
bool usb_storage_experimental_run(void);
#endif
#ifdef SEYRIX_USB_STORAGE_REBOOT_VERIFIER
bool usb_storage_reboot_verify_run(const void *,size_t);
#endif
#endif
