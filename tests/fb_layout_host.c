#include <seyrix/fb_layout.h>
__declspec(dllexport) int validate(struct limine_framebuffer *f, uint64_t hhdm, struct fb_layout *out) { return fb_layout_validate(f, hhdm, out); }
__declspec(dllexport) uint32_t pack(struct limine_framebuffer *f, uint8_t r, uint8_t g, uint8_t b) { return fb_pack(f, r, g, b); }
