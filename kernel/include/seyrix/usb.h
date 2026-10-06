#ifndef SEYRIX_USB_H
#define SEYRIX_USB_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define USB_CONFIG_MAX 4096u
struct usb_keyboard_interface { uint8_t configuration, interface, endpoint, interval; uint16_t packet; };
bool usb_device_descriptor(const uint8_t *data, size_t size, unsigned int speed, uint16_t *packet);
bool usb_keyboard_configuration(const uint8_t *data, size_t size, struct usb_keyboard_interface *interface);
typedef void (*hid_emit)(char c, void *context);
struct hid_keyboard { uint8_t previous[6]; };
bool hid_keyboard_report(struct hid_keyboard *keyboard, const uint8_t *report, size_t size, hid_emit emit, void *context);
/* Returns whether any xHCI was discovered, even if bring-up failed. */
bool usb_init(void);
void usb_stats(void);
void usb_input_notice(void);
void usb_self_test(void);
#endif
