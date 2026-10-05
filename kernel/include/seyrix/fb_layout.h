#ifndef SEYRIX_FB_LAYOUT_H
#define SEYRIX_FB_LAYOUT_H
#include <stdint.h>
#include <stdbool.h>
#include <limine.h>
struct fb_layout { uint64_t physical, size, start, end; };
/* Pure arithmetic, shared by kernel and host tests. End is exclusive. */
static inline bool fb_layout_validate(const struct limine_framebuffer *f, uint64_t hhdm, struct fb_layout *out)
{
    if (!f || !out || hhdm < UINT64_C(0xffff800000000000) || (hhdm & 4095) ||
        f->memory_model != LIMINE_FRAMEBUFFER_RGB ||
        (f->bpp != 16 && f->bpp != 24 && f->bpp != 32) ||
        !f->width || f->width > 16384 || !f->height || f->height > 16384 ||
        f->pitch < f->width * (f->bpp / 8) || f->pitch > UINT64_MAX / f->height) { return false; }
    uint8_t sizes[3] = {f->red_mask_size, f->green_mask_size, f->blue_mask_size};
    uint8_t shifts[3] = {f->red_mask_shift, f->green_mask_shift, f->blue_mask_shift};
    uint32_t used = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!sizes[i] || sizes[i] >= 32 || shifts[i] >= f->bpp || sizes[i] > f->bpp - shifts[i]) { return false; }
        uint32_t mask = ((1u << sizes[i]) - 1) << shifts[i];
        if (used & mask) { return false; }
        used |= mask;
    }
    uint64_t address = (uint64_t)f->address, size = f->pitch * f->height;
    if (address < hhdm || size > UINT64_C(64) * 1024 * 1024) { return false; }
    uint64_t base = address - hhdm;
    if (base > UINT64_MAX - size || base + size > UINT64_MAX - 4095) { return false; }
    uint64_t start = base & ~UINT64_C(4095), end = (base + size + 4095) & ~UINT64_C(4095);
    if (end > UINT64_C(0x10000000000000) || end > UINT64_MAX - hhdm ||
        hhdm + start < UINT64_C(0xffff800000000000)) { return false; }
    *out = (struct fb_layout){base, size, start, end};
    return true;
}
static inline uint32_t fb_pack(const struct limine_framebuffer *f, uint8_t r, uint8_t g, uint8_t b)
{
    uint64_t red = ((uint64_t)r * ((UINT64_C(1) << f->red_mask_size) - 1) + 127) / 255;
    uint64_t green = ((uint64_t)g * ((UINT64_C(1) << f->green_mask_size) - 1) + 127) / 255;
    uint64_t blue = ((uint64_t)b * ((UINT64_C(1) << f->blue_mask_size) - 1) + 127) / 255;
    return (uint32_t)((red << f->red_mask_shift) | (green << f->green_mask_shift) | (blue << f->blue_mask_shift));
}
#endif
