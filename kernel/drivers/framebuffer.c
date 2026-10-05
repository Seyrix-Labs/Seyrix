#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <limine.h>
#include <seyrix/boot.h>
#include <seyrix/framebuffer.h>
#include <seyrix/log.h>
#include <seyrix/vmm.h>
#include <seyrix/fb_layout.h>

static struct limine_framebuffer screen;
static uint64_t physical, length, map_start, map_end;
static bool owned_mapping;
static uint64_t selected_index;
static void checkpoint(char stage, uint8_t r, uint8_t g, uint8_t b);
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

static void describe(const struct limine_framebuffer *f, uint64_t index, uint64_t hhdm)
{
    log_hex("FB candidate index: ", index);
    log_hex("FB address (Limine virtual): ", (uint64_t)f->address);
    log_hex("FB width: ", f->width); log_hex("FB height: ", f->height);
    log_hex("FB pitch: ", f->pitch); log_hex("FB bpp: ", f->bpp);
    log_hex("FB memory model: ", f->memory_model);
    log_hex("FB red mask size: ", f->red_mask_size); log_hex("FB red mask shift: ", f->red_mask_shift);
    log_hex("FB green mask size: ", f->green_mask_size); log_hex("FB green mask shift: ", f->green_mask_shift);
    log_hex("FB blue mask size: ", f->blue_mask_size); log_hex("FB blue mask shift: ", f->blue_mask_shift);
    struct fb_layout layout;
    if (fb_layout_validate(f, hhdm, &layout)) {
        log_hex("FB physical: ", layout.physical); log_hex("FB byte size: ", layout.size);
        log_hex("FB aligned start: ", layout.start); log_hex("FB aligned end (exclusive): ", layout.end);
        log_hex("FB mapping page count: ", (layout.end - layout.start) / 4096);
    } else { log_text("FB rejected: unsupported format, dimensions or overflowing range.\n"); }
}

/* Before painting, prove the aligned aperture is framebuffer memory rather
 * than ordinary RAM. Full boot-map validation still occurs at checkpoint B. */
static bool early_aperture(const struct limine_memmap_response *memory, uint64_t hhdm, const struct fb_layout *layout)
{
    if (!vmm_boot_range((uint64_t)memory, sizeof(*memory), hhdm, false) ||
        memory->revision != 0 || !memory->entry_count || memory->entry_count > BOOT_MAX_REGIONS ||
        !vmm_boot_range((uint64_t)memory->entries, memory->entry_count * sizeof(void *), hhdm, false)) { return false; }
    bool found = false;
    for (uint64_t i = 0; i < memory->entry_count; ++i) {
        const struct limine_memmap_entry *entry = memory->entries[i];
        if (!vmm_boot_range((uint64_t)entry, sizeof(*entry), hhdm, false) ||
            !entry->length || entry->base > UINT64_MAX - entry->length) { return false; }
        if (entry->type == MEMORY_FRAMEBUFFER && layout->start >= entry->base &&
            layout->end <= entry->base + entry->length) { found = true; }
        /* Refuse even contradictory maps before any store into the aperture. */
        if (entry->type != MEMORY_FRAMEBUFFER && entry->base < layout->end &&
            layout->start < entry->base + entry->length) { return false; }
    }
    return found;
}
void framebuffer_early(const struct limine_framebuffer_response *response, uint64_t hhdm, const struct limine_memmap_response *memory)
{
    /* Like other entry responses, these pointers are trusted only while the
     * Limine tables are active. Reserved-map validation follows before PMM. */
    log_text(response ? "FB response present\n" : "FB response missing\n");
    if (!response) { return; }
    if (!vmm_boot_range((uint64_t)response, sizeof(*response), hhdm, false)) {
        log_text("FB rejected: inherited response mapping.\n"); return;
    }
    log_hex("FB framebuffer count: ", response->framebuffer_count);
    if (response->revision > 1 || !response->framebuffers || !response->framebuffer_count || response->framebuffer_count > 64) {
        log_text("FB rejected: response revision/count/pointer.\n"); return;
    }
    if (!vmm_boot_range((uint64_t)response->framebuffers, response->framebuffer_count * sizeof(void *), hhdm, false)) {
        log_text("FB rejected: inherited descriptor-list mapping.\n"); return;
    }
    for (uint64_t i = 0; i < response->framebuffer_count; ++i) {
        const struct limine_framebuffer *f = response->framebuffers[i];
        if (!vmm_boot_range((uint64_t)f, offsetof(struct limine_framebuffer, mode_count), hhdm, false)) {
            log_text("FB rejected: inherited descriptor mapping.\n"); continue;
        }
        describe(f, i, hhdm);
        struct fb_layout layout;
        if (!fb_layout_validate(f, hhdm, &layout)) { continue; }
        if (!vmm_boot_range((uint64_t)f->address, layout.size, hhdm, true)) {
            log_text("FB rejected: inherited pixel mapping.\n"); continue;
        }
        if (!early_aperture(memory, hhdm, &layout)) {
            log_text("FB rejected: inherited framebuffer aperture ownership.\n"); continue;
        }
        /* Copy only the protocol revision-0 prefix; no mode-list dereference. */
        screen.width = f->width; screen.height = f->height; screen.pitch = f->pitch; screen.bpp = f->bpp;
        screen.red_mask_size = f->red_mask_size; screen.red_mask_shift = f->red_mask_shift;
        screen.green_mask_size = f->green_mask_size; screen.green_mask_shift = f->green_mask_shift;
        screen.blue_mask_size = f->blue_mask_size; screen.blue_mask_shift = f->blue_mask_shift;
        physical = layout.physical; length = layout.size; map_start = layout.start; map_end = layout.end;
        pixels = f->address;
        selected_index = i;
        log_hex("FB selected index: ", i);
        checkpoint('A', 128, 0, 0);
        return;
    }
}

void framebuffer_capture(const struct limine_framebuffer_response *response)
{
    /* Validate the ownership of every pointer used by the early path. */
    if (!length) { return; }
    if (!metadata(response, sizeof(*response)) ||
        !metadata(response->framebuffers, response->framebuffer_count * sizeof(void *)) ||
        !covered(physical, length, MEMORY_FRAMEBUFFER) ||
        !covered(map_start, map_end - map_start, MEMORY_FRAMEBUFFER)) { goto reject; }
    if (!metadata(response->framebuffers[selected_index], offsetof(struct limine_framebuffer, mode_count))) { goto reject; }
    checkpoint('B', 180, 120, 0);
    return;
reject:
    length = 0; pixels = 0;
    log_text("FB rejected: metadata or aligned pixel range outside reserved memory-map ownership.\n");
}

void framebuffer_map(void)
{
    if (!length) { return; }
    checkpoint('C', 0, 0, 160);
    uint64_t mapped = map_start;
    for (; mapped < map_end; mapped += 4096) {
        if (!vmm_map_device_page(boot_info.hhdm + mapped, mapped)) { break; }
    }
    if (mapped != map_end) {
        while (mapped > map_start) { mapped -= 4096; (void)vmm_unmap_page(boot_info.hhdm + mapped); }
        length = 0; pixels = 0;
        log_text("Framebuffer mapping unavailable; serial boot continues.\n"); return;
    }
    owned_mapping = true;
}

void framebuffer_owned(void)
{
    if (!owned_mapping) { return; }
    pixels = (volatile uint8_t *)(boot_info.hhdm + physical);
    checkpoint('D', 0, 128, 0);
}
/* Original 5x7 bitmap glyphs; only the boot message alphabet is needed. */
static const struct glyph { char character; uint8_t rows[7]; } font[] = {
    {'S',{15,16,16,14,1,1,30}}, {'E',{31,16,16,30,16,16,31}},
    {'Y',{17,17,10,4,4,4,4}}, {'R',{30,17,17,30,20,18,17}},
    {'I',{14,4,4,4,4,4,14}}, {'X',{17,17,10,4,10,17,17}},
    {'P',{30,17,17,30,16,16,16}},
    {'4',{2,6,10,18,31,2,2}},
    {'a',{0,0,14,1,15,17,15}}, {'b',{16,16,30,17,17,17,30}},
    {'c',{0,0,15,16,16,16,15}}, {'d',{1,1,15,17,17,17,15}},
    {'e',{0,0,14,17,31,16,14}}, {'f',{6,8,8,30,8,8,8}},
    {'h',{16,16,30,17,17,17,17}}, {'i',{4,0,12,4,4,4,14}},
    {'k',{16,16,18,20,24,20,18}}, {'l',{12,4,4,4,4,4,14}},
    {'m',{0,0,26,21,21,21,21}},
    {'n',{0,0,30,17,17,17,17}}, {'o',{0,0,14,17,17,17,14}},
    {'p',{0,0,30,17,30,16,16}},
    {'r',{0,0,22,25,16,16,16}}, {'s',{0,0,15,16,14,1,30}},
    {'t',{8,8,30,8,8,9,6}}, {'u',{0,0,17,17,17,17,15}},
    {'w',{0,0,17,17,21,21,10}}, {'x',{0,0,17,10,4,10,17}},
    {'y',{0,0,17,17,15,1,14}}, {'.',{0,0,0,0,0,12,12}}
};

static void pixel(uint64_t x, uint64_t y, uint32_t color)
{
    if (!pixels || x >= screen.width || y >= screen.height) { return; }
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

static void checkpoint(char stage, uint8_t r, uint8_t g, uint8_t b)
{
    char label[] = "FB CHECKPOINT A\n";
    label[14] = stage;
    log_text(label);
    uint32_t color = fb_pack(&screen, r, g, b);
    /* Large permanent bands preserve earlier checkpoints after rapid boot. */
    uint64_t band = screen.height / 5;
    uint64_t first = (uint64_t)(stage - 'A') * band;
    for (uint64_t y = first; y < first + band; ++y) {
        for (uint64_t x = 0; x < screen.width; ++x) { pixel(x, y, color); }
    }
    __asm__ volatile ("sfence" : : : "memory");
}

void framebuffer_boot_message(void)
{
    if (!owned_mapping) { log_text("Framebuffer unavailable; serial boot continues.\n"); return; }
    checkpoint('E', 64, 64, 64);
    uint32_t white = fb_pack(&screen, 255, 255, 255);
    /* Black message panel; retain checkpoint bands across the right half. */
    uint64_t panel = screen.width < 512 ? screen.width : 512;
    for (uint64_t y = 0; y < screen.height; ++y) {
        for (uint64_t x = 0; x < panel; ++x) { pixel(x, y, 0); }
    }
    text("SEYRIX", 16, 24, 4, white);
    text("Seyrix kernel successfully started.", 16, 80, 2, white);
    text("Physical hardware boot test.", 16, 108, 2, white);
    text("Phase 4 complete.", 16, 136, 2, white);
    log_text("Framebuffer boot message displayed under owned paging.\n");
}
