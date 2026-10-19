#include <seyrix/usb.h>
#include <seyrix/pci.h>
#include <seyrix/xhci.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
bool usb_hub_descriptor(const uint8_t *d, size_t n, struct usb_hub_descriptor *hub)
{
    if (!d || !hub || n < 7 || d[1] != 0x29 || !d[2] || d[2] > USB_HUB_PORTS) { return false; }
    unsigned int length = 7u+2u*((d[2]+8u)/8u);
    if (d[0] != length || n != length) { return false; }
    uint16_t characteristics = (uint16_t)(d[3] | (uint16_t)d[4] << 8);
    if ((characteristics & 3u) == 3u || (characteristics & 0xff00u)) { return false; }
    *hub = (struct usb_hub_descriptor){d[2],d[5],(uint8_t)((characteristics >> 5) & 3u),characteristics};
    return true;
}
bool usb_route_child(uint32_t parent, unsigned int depth, unsigned int port, uint32_t *route)
{
    if (!route || depth >= USB_HUB_DEPTH || !port || port > USB_HUB_PORTS ||
        (parent >> (4u*depth))) { return false; }
    for (unsigned int i = 0; i < depth; ++i) { if (!((parent >> (4u*i)) & 15u)) { return false; } }
    *route = parent | (port << (4u*depth)); return true;
}
bool usb_device_descriptor(const uint8_t *d, size_t n, unsigned int speed, uint16_t *packet)
{
    if (!d || !packet || n < 18 || d[0] != 18 || d[1] != 1 || !d[17]) { return false; }
    unsigned int p = d[7];
    if (speed == 1) { if (p != 8 && p != 16 && p != 32 && p != 64) { return false; } }
    else if (speed == 2) { if (p != 8) { return false; } }
    else if (speed == 3) { if (p != 64) { return false; } }
    else if (speed == 4) { if (p != 9) { return false; } p = 512; }
    else { return false; }
    *packet = (uint16_t)p; return true;
}
static bool configuration(const uint8_t *d, size_t size, unsigned int desired_class, unsigned int protocol, struct usb_keyboard_interface *result)
{
    if (!d || !result || size < 9 || size > USB_CONFIG_MAX || d[0] != 9 || d[1] != 2 || !d[4] || !d[5]) { return false; }
    size_t total = (size_t)d[2] | (size_t)d[3] << 8;
    if (total != size) { return false; }
    *result = (struct usb_keyboard_interface){0};
    bool candidate = false, found = false, have_interface = false;
    uint8_t number = 0; unsigned int expected_endpoints = 0, endpoints = 0;
    uint32_t seen_alternates[256] = {0};
    uint8_t seen_interfaces[32] = {0}; unsigned int interfaces = 0; uint32_t seen_endpoints = 0;
    struct usb_keyboard_interface keyboard = {0};
    for (size_t at = 9; at < total;) {
        if (total-at < 2 || d[at] < 2 || d[at] > total-at) { return false; }
        unsigned int len = d[at], type = d[at+1];
        if (type == 4) {
            if (len != 9 || (have_interface && endpoints != expected_endpoints)) { return false; }
            if (d[at+3] >= 32 || (seen_alternates[d[at+2]] & (1u << d[at+3]))) { return false; }
            seen_alternates[d[at+2]] |= 1u << d[at+3];
            have_interface = true; expected_endpoints = d[at+4]; endpoints = 0;
            seen_endpoints = 0;
            if (!d[at+3]) {
                unsigned int number_index = d[at+2] / 8, bit = 1u << (d[at+2] % 8);
                if (seen_interfaces[number_index] & bit) { return false; }
                seen_interfaces[number_index] |= (uint8_t)bit; ++interfaces;
            }
            candidate = d[at+3] == 0 && d[at+5] == desired_class &&
                (desired_class == 9 ? d[at+6] == 0 && d[at+7] <= 2 : desired_class == 3 && d[at+6] == 1 && d[at+7] == protocol);
            number = d[at+2];
        } else if (type == 5) {
            if (!have_interface || ++endpoints > expected_endpoints || len != 7 || !(d[at+2] & 15) || (d[at+2] & 0x70)) { return false; }
            unsigned int endpoint_index = (d[at+2] & 15)*2+((d[at+2] >> 7) & 1);
            if ((seen_endpoints & (1u << endpoint_index)) || !(d[at+3] & 3) ||
                ((d[at+3] & 3) == 3 && (d[at+3] & 0xfc))) { return false; }
            seen_endpoints |= 1u << endpoint_index;
            uint16_t packet = (uint16_t)((uint16_t)d[at+4] | (uint16_t)d[at+5] << 8);
            if (!packet || (packet & 0xe000)) { return false; }
            if (candidate && (d[at+2] & 128) && (d[at+3] & 3) == 3 && !found) {
                if ((packet & 0x1800) || packet < (desired_class == 9 ? 1u : protocol==2 ? 3u : 8u) || packet > 1024 || !d[at+6]) { return false; }
                keyboard = (struct usb_keyboard_interface){d[5],number,d[at+2],d[at+6],packet}; found = true;
            }
        } else if (type == 1 || type == 2) { return false; }
        else if (type == 0x21 && (len < 9 || len != 6u+3u*d[at+5])) { return false; }
        at += len;
    }
    if (!have_interface || endpoints != expected_endpoints || interfaces != d[4]) { return false; }
    if (found) { *result = keyboard; }
    return true;
}
bool usb_configuration(const uint8_t *d,size_t n,unsigned int cls,struct usb_keyboard_interface *out)
{ return configuration(d,n,cls,1,out); }
bool usb_mouse_configuration(const uint8_t *d,size_t n,struct usb_keyboard_interface *out)
{ return configuration(d,n,3,2,out); }
bool usb_keyboard_configuration(const uint8_t *d, size_t size, struct usb_keyboard_interface *result)
{
    return usb_configuration(d,size,3,result) && result->endpoint != 0;
}
static bool discover(struct pci_device d, uint32_t class_code, void *context)
{
    unsigned int *found = context;
    if (class_code == UINT32_C(0x0c0330)) {
        ++*found; log_info("USB PHASE: PCI xHCI controller found.\n");
        log_debug_hex("USB PCI bus: ",d.bus); log_debug_hex("USB PCI device: ",d.device); log_debug_hex("USB PCI function: ",d.function);
        (void)xhci_init(d);
    }
    return true;
}
bool usb_init(void)
{
    usb_self_test(); unsigned int found = 0;
    pci_enumerate(discover,&found);
#if !defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) && !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER)
    usb_topology_start();
#endif
    if (!found) { log_info("USB: no xHCI controller; PS/2 remains available.\n"); }
    return found != 0;
}
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
bool usb_storage_experimental_run(void) { return xhci_storage_experimental_run(); }
#endif
#ifdef SEYRIX_USB_STORAGE_REBOOT_VERIFIER
bool usb_storage_reboot_verify_run(const void *manifest,size_t length)
{ return xhci_storage_reboot_verify_run(manifest,length); }
#endif
void usb_stats(void) { xhci_stats(); }
static char emitted[32]; static unsigned int emitted_count;
static void test_emit(char c, void *context)
{
    (void)context;
    if (emitted_count < sizeof(emitted)) { emitted[emitted_count++] = c; }
}
void usb_self_test(void)
{
    pci_self_test(); xhci_ring_self_test(); xhci_event_self_test();
    uint8_t device[18] = {18,1,0,2,0,0,0,8,0,0,0,0,0,0,0,0,0,1}; uint16_t packet;
    if (!usb_device_descriptor(device,18,2,&packet) || usb_device_descriptor(device,17,2,&packet)) { kernel_panic("USB device descriptor"); }
    uint8_t config[] = {9,2,25,0,1,1,0,128,50,9,4,0,0,1,3,1,1,0,7,5,0x81,3,8,0,10};
    struct usb_keyboard_interface interface;
    if (!usb_keyboard_configuration(config,sizeof(config),&interface) || interface.endpoint != 0x81 ||
        usb_keyboard_configuration(config,sizeof(config)-1,&interface)) { kernel_panic("USB config bounds"); }
    config[9] = 0;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB zero descriptor"); }
    config[9] = 9; config[3] = 255;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB oversized config"); }
    config[3] = 0; config[18] = 6;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB endpoint truncation"); }
    config[18] = 7; config[16] = 2;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB mouse interface"); }
    config[16] = 1; config[15] = 0;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB nonboot interface"); }
    config[15] = 1; config[0] = 8;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB config header length"); }
    config[0] = 9; config[2] = 8;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB invalid total length"); }
    config[2] = 25; config[21] = 7;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB endpoint reserved attributes"); }
    config[21] = 3; config[22] = 7;
    if (usb_keyboard_configuration(config,sizeof(config),&interface)) { kernel_panic("USB undersized keyboard packet"); }
    struct hid_keyboard k = {{0}}; uint8_t report[8] = {2,0,4,5,40,42,43,45}; emitted_count = 0;
    if (hid_keyboard_report(&k,report,7,test_emit,0) || !hid_keyboard_report(&k,report,8,test_emit,0) || emitted_count != 6 ||
        emitted[0] != 'A' || emitted[1] != 'B' || emitted[2] != '\n' || emitted[3] != '\b' || emitted[4] != '\t' || emitted[5] != '_') { kernel_panic("HID keys/modifiers"); }
    for (unsigned int i = 0; i < 1000; ++i) { (void)hid_keyboard_report(&k,report,8,test_emit,0); }
    if (emitted_count != 6) { kernel_panic("HID held-key duplicates"); }
    report[2] = 1;
    if (hid_keyboard_report(&k,report,8,test_emit,0) || emitted_count != 6) { kernel_panic("HID rollover"); }
    for (unsigned int i = 0; i < 8; ++i) { report[i] = 0; }
    (void)hid_keyboard_report(&k,report,8,test_emit,0);
    report[2] = 4; report[3] = 4;
    if (!hid_keyboard_report(&k,report,8,test_emit,0) || emitted_count != 7 || emitted[6] != 'a') { kernel_panic("HID duplicate slots"); }
    log_text("PASS: Phase6A descriptors reject truncation, zero/oversized lengths, invalid endpoint, mouse and nonboot HID.\n");
    log_text("PASS: Phase6A HID malformed reports, simultaneous keys, Shift, Enter, Backspace, Tab and held-key suppression.\n");
}
