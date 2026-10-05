#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <limine.h>
#include <seyrix/boot.h>
#include <seyrix/framebuffer.h>
#include <seyrix/log.h>
#include <seyrix/vmm.h>

static struct limine_framebuffer screen;
static uint64_t physical, length;
static volatile uint8_t *pixels;

static bool covered(uint64_t base, uint64_t size, uint64_t type)
{
    if (!size || base > UINT64_MAX - size) { return false; }
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        if (r->type == type && base >= r->base && base - r->base <= r->length &&
            size <= r->length - (base - r->base)) { return true; }
    }
    return false;
}

static bool metadata(const void *pointer, uint64_t size)
{
    uint64_t address = (uint64_t)pointer;
    return address >= boot_info.hhdm &&
        covered(address - boot_info.hhdm, size, MEMORY_BOOTLOADER);
}

void framebuffer_capture(const struct limine_framebuffer_response *response)
{
    length = 0;
    if (!metadata(response, sizeof(*response)) || response->revision > 1 ||
        !response->framebuffer_count || response->framebuffer_count > 64 ||
        !metadata(response->framebuffers, response->framebuffer_count * sizeof(void *))) { return; }
    for (uint64_t i = 0; i < response->framebuffer_count; ++i) {
        const struct limine_framebuffer *f = response->framebuffers[i];
        /* Revision 0 guarantees only the prefix before mode_count. */
        if (!metadata(f, offsetof(struct limine_framebuffer, mode_count))) { continue; }
        if (f->memory_model != LIMINE_FRAMEBUFFER_RGB || (f->bpp != 24 && f->bpp != 32) ||
            f->width < 512 || f->width > 16384 || f->height < 160 || f->height > 16384 ||
            f->pitch < f->width * (f->bpp / 8) || f->pitch > UINT64_MAX / f->height ||
            f->red_mask_size != 8 || f->green_mask_size != 8 || f->blue_mask_size != 8 ||
            f->red_mask_shift > f->bpp - 8 || f->green_mask_shift > f->bpp - 8 ||
            f->blue_mask_shift > f->bpp - 8) { continue; }
        uint32_t red = 255u << f->red_mask_shift, green = 255u << f->green_mask_shift;
        uint32_t blue = 255u << f->blue_mask_shift;
        if ((red & green) || (red & blue) || (green & blue)) { continue; }
        uint64_t size = f->pitch * f->height;
        uint64_t address = (uint64_t)f->address;
        if (size > UINT64_C(64) * 1024 * 1024 || address < boot_info.hhdm) { continue; }
        uint64_t base = address - boot_info.hhdm;
        if (!covered(base, size, MEMORY_FRAMEBUFFER)) { continue; }
        uint64_t start = base & ~UINT64_C(4095);
        uint64_t end = (base + size + 4095) & ~UINT64_C(4095);
        if (!covered(start, end - start, MEMORY_FRAMEBUFFER) ||
            end > UINT64_MAX - boot_info.hhdm ||
            boot_info.hhdm + end - 1 < UINT64_C(0xffff800000000000)) { continue; }
        screen.address = 0;
        screen.width = f->width; screen.height = f->height; screen.pitch = f->pitch;
        screen.bpp = f->bpp;
        screen.red_mask_shift = f->red_mask_shift;
        screen.green_mask_shift = f->green_mask_shift;
        screen.blue_mask_shift = f->blue_mask_shift;
        physical = base; length = size;
        return;
    }
}

/* Original 5x7 bitmap glyphs; only the boot message alphabet is needed. */
static const struct glyph { char character; uint8_t rows[7]; } font[] = {
    {'S',{15,16,16,14,1,1,30}}, {'E',{31,16,16,30,16,16,31}},
    {'Y',{17,17,10,4,4,4,4}}, {'R',{30,17,17,30,20,18,17}},
    {'I',{14,4,4,4,4,4,14}}, {'X',{17,17,10,4,10,17,17}},
    {'P',{30,17,17,30,16,16,16}},
    {'a',{0,0,14,1,15,17,15}}, {'b',{16,16,30,17,17,17,30}},
    {'c',{0,0,15,16,16,16,15}}, {'d',{1,1,15,17,17,17,15}},
    {'e',{0,0,14,17,31,16,14}}, {'f',{6,8,8,30,8,8,8}},
    {'h',{16,16,30,17,17,17,17}}, {'i',{4,0,12,4,4,4,14}},
    {'k',{16,16,18,20,24,20,18}}, {'l',{12,4,4,4,4,4,14}},
    {'n',{0,0,30,17,17,17,17}}, {'o',{0,0,14,17,17,17,14}},
    {'r',{0,0,22,25,16,16,16}}, {'s',{0,0,15,16,14,1,30}},
    {'t',{8,8,30,8,8,9,6}}, {'u',{0,0,17,17,17,17,15}},
    {'w',{0,0,17,17,21,21,10}}, {'x',{0,0,17,10,4,10,17}},
    {'y',{0,0,17,17,15,1,14}}, {'.',{0,0,0,0,0,12,12}}
};

static void pixel(uint64_t x, uint64_t y, uint32_t color)
{
    volatile uint8_t *p = pixels + y * screen.pitch + x * (screen.bpp / 8);
    for (unsigned int i = 0; i < screen.bpp / 8; ++i) { p[i] = (uint8_t)(color >> (i * 8)); }
}

static void text(const char *message, uint64_t x, uint64_t y, unsigned int scale, uint32_t color)
{
    for (; *message; ++message, x += 6 * scale) {
        for (unsigned int i = 0; i < sizeof(font) / sizeof(font[0]); ++i) {
            if (font[i].character != *message) { continue; }
            for (unsigned int row = 0; row < 7; ++row) {
                for (unsigned int column = 0; column < 5; ++column) {
                    if (!(font[i].rows[row] & (1u << (4 - column)))) { continue; }
                    for (unsigned int dy = 0; dy < scale; ++dy) {
                        for (unsigned int dx = 0; dx < scale; ++dx) {
                            if (x + column * scale + dx < screen.width && y + row * scale + dy < screen.height) {
                                pixel(x + column * scale + dx, y + row * scale + dy, color);
                            }
                        }
                    }
                }
            }
        }
    }
}

void framebuffer_boot_message(void)
{
    if (!length) { log_text("Framebuffer unavailable; serial boot continues.\n"); return; }
    uint64_t start = physical & ~UINT64_C(4095);
    uint64_t end = (physical + length + 4095) & ~UINT64_C(4095);
    uint64_t mapped = start;
    for (; mapped < end; mapped += 4096) {
        if (!vmm_map_device_page(boot_info.hhdm + mapped, mapped)) { break; }
    }
    if (mapped != end) {
        while (mapped > start) { mapped -= 4096; (void)vmm_unmap_page(boot_info.hhdm + mapped); }
        log_text("Framebuffer mapping unavailable; serial boot continues.\n"); return;
    }
    pixels = (volatile uint8_t *)(boot_info.hhdm + physical);
    uint32_t white = (255u << screen.red_mask_shift) | (255u << screen.green_mask_shift) |
        (255u << screen.blue_mask_shift);
    for (uint64_t y = 0; y < screen.height; ++y) {
        for (uint64_t x = 0; x < screen.width; ++x) { pixel(x, y, 0); }
    }
    text("SEYRIX", 16, 24, 4, white);
    text("Seyrix kernel successfully started.", 16, 80, 2, white);
    text("Physical hardware boot test.", 16, 108, 2, white);
    log_text("Framebuffer boot message displayed under owned paging.\n");
}
