#include <seyrix/usb.h>
#include <seyrix/pci.h>
#include <seyrix/xhci.h>
#include <seyrix/log.h>
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
void log_text(const char *s) { (void)s; }
void log_hex(const char *s, uint64_t v) { (void)s; (void)v; }
_Noreturn void kernel_panic(const char *s) { (void)s; __builtin_trap(); }
void pci_enumerate(pci_visit visit, void *context) { (void)visit; (void)context; }
void pci_self_test(void) {}
bool xhci_init(struct pci_device d) { (void)d; return false; }
void xhci_stats(void) {}
void xhci_event_self_test(void) {}
void usb_topology_start(void) {}
__declspec(dllexport) int validate_usb(void)
{
    uint32_t route;
    CHECK(usb_route_child(0,0,3,&route) && route == 3);
    CHECK(usb_route_child(3,1,2,&route) && route == 0x23);
    CHECK(!usb_route_child(0x23,2,1,&route));
    CHECK(!usb_route_child(0,1,2,&route));
    CHECK(!usb_route_child(0x13,1,2,&route));
    CHECK(!usb_route_child(0,0,0,&route));
    CHECK(!usb_route_child(0,0,9,&route));
    CHECK(!usb_route_child(0,0,1,0));
    struct usb_hub_descriptor hub;
    uint8_t h[] = {9,0x29,4,9,0,1,0,0,255};
    CHECK(usb_hub_descriptor(h,sizeof(h),&hub) && hub.ports == 4);
    CHECK(!usb_hub_descriptor(h,7,&hub));
    h[2] = 0; CHECK(!usb_hub_descriptor(h,sizeof(h),&hub));
    h[2] = 9; CHECK(!usb_hub_descriptor(h,sizeof(h),&hub));
    h[2] = 8; CHECK(!usb_hub_descriptor(h,sizeof(h),&hub));
    h[2] = 4; h[0] = 10; CHECK(!usb_hub_descriptor(h,sizeof(h),&hub));
    h[0] = 9; h[3] = 3; CHECK(!usb_hub_descriptor(h,sizeof(h),&hub));
    /* Vendor interface zero, keyboard interface three with OUT and IN, then
     * another keyboard interface seven. First valid boot interface wins. */
    uint8_t c[] = {9,2,64,0,3,2,0,128,50,
        9,4,0,0,1,255,0,0,0, 7,5,1,2,64,0,0,
        9,4,3,0,2,3,1,1,0, 7,5,2,3,8,0,10, 7,5,0x82,3,8,0,10,
        9,4,7,0,1,3,1,1,0, 7,5,0x83,3,8,0,10};
    struct usb_keyboard_interface k;
    CHECK(usb_keyboard_configuration(c,sizeof(c),&k));
    CHECK(k.interface == 3 && k.endpoint == 0x82 && k.configuration == 2);
    for (size_t n = 0; n < sizeof(c); ++n) { CHECK(!usb_keyboard_configuration(c,n,&k)); }
    c[29] = 1; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[29] = 2;
    c[34] = 0; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[34] = 7;
    c[44] = 2; /* no interrupt IN in first keyboard; second interface is selected */
    CHECK(usb_keyboard_configuration(c,sizeof(c),&k) && k.interface == 7);
    c[59] = 3; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[59] = 0x83;
    c[60] = 2; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[60] = 3; c[44] = 3;
    c[50] = 3; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[50] = 7;
    c[43] = 0x80; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[43] = 0x82;
    c[45] = 7; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[45] = 8;
    c[47] = 0; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[47] = 10;
    c[2] = 63; CHECK(!usb_keyboard_configuration(c,sizeof(c),&k)); c[2] = 64;
    uint8_t hc[] = {9,2,25,0,1,1,0,128,0,9,4,0,0,1,9,0,0,0,7,5,0x81,3,2,0,255};
    CHECK(usb_configuration(hc,sizeof(hc),9,&k) && k.endpoint == 0x81);
    CHECK(!usb_keyboard_configuration(hc,sizeof(hc),&k));
    hc[21] = 2; CHECK(usb_configuration(hc,sizeof(hc),9,&k) && !k.endpoint);
    return 0;
}

__declspec(dllexport) int validate_mouse(void)
{
    uint8_t c[]={9,2,25,0,1,1,0,128,50,9,4,0,0,1,3,1,2,0,7,5,0x81,3,3,0,10};
    struct usb_keyboard_interface interface;
    CHECK(usb_mouse_configuration(c,sizeof(c),&interface) && interface.endpoint==0x81 && interface.packet==3);
    CHECK(!usb_keyboard_configuration(c,sizeof(c),&interface));
    for(size_t n=0;n<sizeof(c);++n) {CHECK(!usb_mouse_configuration(c,n,&interface));}
    c[22]=2;CHECK(!usb_mouse_configuration(c,sizeof(c),&interface));c[22]=3;
    c[16]=1;CHECK(usb_mouse_configuration(c,sizeof(c),&interface) && !interface.endpoint);c[16]=2;
    c[15]=0;CHECK(usb_mouse_configuration(c,sizeof(c),&interface) && !interface.endpoint);c[15]=1;
    c[21]=2;CHECK(usb_mouse_configuration(c,sizeof(c),&interface) && !interface.endpoint);c[21]=3;
    c[18]=0;CHECK(!usb_mouse_configuration(c,sizeof(c),&interface));
    return 0;
}
