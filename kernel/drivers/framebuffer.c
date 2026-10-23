#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <limine.h>
#include <seyrix/boot.h>
#include <seyrix/framebuffer.h>
#include <seyrix/log.h>
#include <seyrix/vmm.h>
#include <seyrix/fb_layout.h>
#include <seyrix/arch.h>
#include <seyrix/panic.h>
#include <seyrix/sync.h>
#include <seyrix/pmm.h>
static void reserve_console(void);

static struct console_metrics metrics;
static struct limine_framebuffer screen;
static uint64_t physical, length, map_start, map_end;
static bool owned_mapping;
static uint64_t selected_index;
static uint64_t framebuffer_count;
static void checkpoint(char stage, uint8_t r, uint8_t g, uint8_t b);
static volatile uint8_t *pixels;
static bool graphics_mode, graphics_writer;
#if SEYRIX_CONSOLE_VISIBILITY >= 6
/* RAM-only evidence; never rendered over the console or serial dependent. */
struct visibility_evidence {
    uint64_t magic, writes, chars, stores, foreground, mismatches, clears, scrolls;
    uint64_t ready, later_ticks, clears_at_ready, stores_at_ready;
    uint64_t baseline[24], before[16][24], after[16][24], prompt[24], final[24];
    uint64_t lengths[16];
    char characters[256];
    uint64_t write_stores[16], write_foreground[16];
};
volatile struct visibility_evidence framebuffer_visibility_evidence;
static void visibility_snapshot(volatile uint64_t *out);
#endif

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
    framebuffer_count = response->framebuffer_count;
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
    reserve_console();
#if SEYRIX_CONSOLE_VISIBILITY >= 6
    visibility_snapshot(framebuffer_visibility_evidence.baseline);
#endif
}
/* Original 5x7 bitmap glyphs; only the boot message alphabet is needed. */
static const struct glyph { char character; uint8_t rows[7]; } font[] = {
    {'A',{14,17,17,31,17,17,17}}, {'B',{30,17,17,30,17,17,30}},
    {'C',{15,16,16,16,16,16,15}}, {'D',{30,17,17,17,17,17,30}},
    {'F',{31,16,16,30,16,16,16}}, {'G',{14,17,16,23,17,17,15}},
    {'H',{17,17,17,31,17,17,17}}, {'J',{7,2,2,2,2,18,12}},
    {'K',{17,18,20,24,20,18,17}}, {'L',{16,16,16,16,16,16,31}},
    {'M',{17,27,21,21,17,17,17}}, {'N',{17,25,21,19,17,17,17}},
    {'O',{14,17,17,17,17,17,14}}, {'Q',{14,17,17,17,21,18,13}},
    {'T',{31,4,4,4,4,4,4}}, {'U',{17,17,17,17,17,17,14}},
    {'V',{17,17,17,17,17,10,4}}, {'W',{17,17,17,21,21,21,10}},
    {'Z',{31,1,2,4,8,16,31}}, {' ',{0,0,0,0,0,0,0}},
    {'"',{10,10,20,0,0,0,0}}, {'[',{14,8,8,8,8,8,14}},
    {']',{14,2,2,2,2,2,14}}, {';',{0,4,4,0,0,4,8}},
    {'\\',{16,8,8,4,2,2,1}}, {'<',{0,2,4,8,4,2,0}},
    {'>',{0,8,4,2,4,8,0}}, {'|',{4,4,4,4,4,4,4}},
    {'+',{0,4,4,31,4,4,0}}, {'*',{0,21,14,31,14,21,0}},
    {'#',{10,31,10,10,31,10,0}}, {'%',{17,2,4,8,17,0,0}},
    {'&',{12,18,20,8,21,18,13}}, {'@',{14,17,23,21,23,16,14}},
    {'^',{4,10,17,0,0,0,0}}, {'`',{8,4,2,0,0,0,0}},
    {'~',{0,0,9,22,0,0,0}}, {'{',{3,4,4,8,4,4,3}},
    {'}',{24,4,4,2,4,4,24}},
    {'g',{0,0,15,17,15,1,14}}, {'j',{2,0,6,2,2,18,12}},
    {'q',{0,0,15,17,15,1,1}}, {'v',{0,0,17,17,17,10,4}}, {'z',{0,0,31,2,4,8,31}},
    {'0',{14,17,19,21,25,17,14}}, {'1',{4,12,4,4,4,4,14}}, {'2',{14,17,1,2,4,8,31}},
    {'3',{30,1,1,14,1,1,30}}, {'5',{31,16,16,30,1,1,30}}, {'6',{14,16,16,30,17,17,14}},
    {'7',{31,1,2,4,8,8,8}}, {'8',{14,17,17,14,17,17,14}}, {'9',{14,17,17,15,1,1,14}},
    {'/',{1,2,2,4,8,8,16}}, {'-',{0,0,0,31,0,0,0}}, {'_',{0,0,0,0,0,0,31}},
    {'$',{4,15,20,14,5,30,4}}, {':',{0,12,12,0,12,12,0}}, {'\'',{4,4,8,0,0,0,0}},
    {'?',{14,17,1,2,4,0,4}}, {'!',{4,4,4,4,4,0,4}}, {'=',{0,0,31,0,31,0,0}},
    {'(',{2,4,8,8,8,4,2}}, {')',{8,4,2,2,2,4,8}}, {',',{0,0,0,0,0,4,8}}
    ,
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
    if ((graphics_mode && !graphics_writer) || !pixels || x >= screen.width || y >= screen.height) { return; }
    volatile uint8_t *p = pixels + y * screen.pitch + x * (screen.bpp / 8);
#if SEYRIX_CONSOLE_VISIBILITY < 6
    if (screen.bpp==32 && !((uintptr_t)p&3)) { *(volatile uint32_t *)p=color; metrics.bytes+=4; return; }
    if (screen.bpp==16 && !((uintptr_t)p&1)) { *(volatile uint16_t *)p=(uint16_t)color; metrics.bytes+=2; return; }
#endif
    for (unsigned int i = 0; i < screen.bpp / 8; ++i) {
        p[i] = (uint8_t)(color >> (i * 8)); ++metrics.bytes;
#if SEYRIX_CONSOLE_VISIBILITY >= 6
        ++framebuffer_visibility_evidence.stores;
        if (color) {
            ++framebuffer_visibility_evidence.foreground;
            if (p[i]!=(uint8_t)(color>>(i*8))) { ++framebuffer_visibility_evidence.mismatches; }
        }
#endif
    }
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

bool framebuffer_available(void) { return pixels && length; }
bool framebuffer_ownership_observe(struct framebuffer_ownership_observation *out)
{
    if (!out || !length || !pixels || !framebuffer_count) { return false; }
    *out = (struct framebuffer_ownership_observation){
        .physical=physical, .bytes=length, .width=screen.width, .height=screen.height,
        .pitch=screen.pitch, .bpp=screen.bpp, .selected_index=selected_index,
        .framebuffer_count=framebuffer_count
    };
    return true;
}

bool framebuffer_mapping_stable(void)
{
    if (!owned_mapping || !pixels || !length || map_start >= map_end) { return false; }
    for (uint64_t physical_page = map_start; physical_page < map_end; physical_page += 4096) {
        struct page_mapping mapping;
        if (!vmm_query_page(boot_info.hhdm + physical_page, &mapping) ||
            mapping.physical != physical_page || !mapping.writable ||
            mapping.executable || mapping.user) { return false; }
    }
    return true;
}
void framebuffer_checkpoint_status(unsigned int stage, unsigned int event, unsigned int last)
{
#if defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
    (void)stage; (void)event; (void)last;
#elif !SEYRIX_EARLY_FB && !SEYRIX_CONSOLE_VISIBILITY && !SEYRIX_STARTUP_STOP
    if (!pixels || !length) { return; }
    char label[]="BOOT 00 E0 LAST 00";
    label[5]=(char)('0'+stage/10); label[6]=(char)('0'+stage%10);
    label[9]=(char)('0'+event);
    label[16]=(char)('0'+last/10); label[17]=(char)('0'+last%10);
    for (unsigned int y=0;y<18;++y) {
        for (unsigned int x=0;x<228;++x) { pixel(x,y,0); }
    }
    text(label,2,2,2,fb_pack(&screen,255,255,255));
    __asm__ volatile("sfence":::"memory");
#else
    (void)stage; (void)event; (void)last;
#endif
}

static void checkpoint(char stage, uint8_t r, uint8_t g, uint8_t b)
{
#if defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
    (void)stage; (void)r; (void)g; (void)b;
    return;
#else
    char label[] = "FB CHECKPOINT A\n";
    label[14] = stage;
    log_text(label);
#if SEYRIX_EARLY_FB
    (void)r; (void)g; (void)b;
    return; /* Do not overwrite the full-screen physical probe. */
#endif
    uint32_t color = fb_pack(&screen, r, g, b);
    /* Large permanent bands preserve earlier checkpoints after rapid boot. */
    uint64_t band = screen.height / 5;
    uint64_t first = (uint64_t)(stage - 'A') * band;
    for (uint64_t y = first; y < first + band; ++y) {
        for (uint64_t x = 0; x < screen.width; ++x) { pixel(x, y, color); }
    }
    __asm__ volatile ("sfence" : : : "memory");
#endif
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


static uint64_t console_column, console_row;
static struct console_model console;
static struct console_cell *displayed;
static uint64_t console_reserved_bytes;
static bool display_valid[CONSOLE_ROWS], console_initialized;
static uint8_t glyph_rows[128][7];
static uint32_t palette[16];
static struct spinlock console_lock=SPINLOCK_INIT;
static void reserve_console(void)
{
    /* One-time preallocation with PMM initialized and owned HHDM active,
     * before IRQ initialization. Output/keyboard paths never allocate. */
    if (console.lines || screen.width<12 || screen.height<16) { return; }
    unsigned int columns=(unsigned int)(screen.width/12), rows=(unsigned int)(screen.height/16);
    size_t cells=console_model_storage_cells(columns,rows);
    uint64_t bytes=(cells+(size_t)columns*rows)*sizeof(struct console_cell);
    unsigned int pages=(unsigned int)((bytes+PAGE_SIZE-1)/PAGE_SIZE);
    uint64_t base=pmm_alloc_pages_below(pages,UINT64_MAX);
    if (!base) { kernel_panic("Console bounded buffer reservation failed"); }
    /* PMM pages already have writable, supervisor, NX RAM direct mappings. */
    for (unsigned int i=0;i<pages;++i) {
        struct page_mapping mapping;
        if (!vmm_query_page(boot_info.hhdm+base+(uint64_t)i*PAGE_SIZE,&mapping) ||
            mapping.physical!=base+(uint64_t)i*PAGE_SIZE || !mapping.writable || mapping.user || mapping.executable) {
            kernel_panic("Console RAM reservation mapping invalid");
        }
    }
    console.lines=(struct console_cell *)(boot_info.hhdm+base); console.storage_cells=cells;
    displayed=console.lines+cells; console_reserved_bytes=(uint64_t)pages*PAGE_SIZE;
}

static void setup_console(void)
{
    if (console_initialized || !owned_mapping || !console.lines || screen.width<12 || screen.height<16) { return; }
    for (unsigned int i=0;i<sizeof(font)/sizeof(font[0]);++i) {
        for (unsigned int r=0;r<7;++r) { glyph_rows[(unsigned char)font[i].character][r]=font[i].rows[r]; }
    }
    static const uint8_t colors[16][3]={
        {0,0,0},{128,0,0},{0,128,0},{128,128,0},{0,0,128},{128,0,128},{0,128,128},{230,230,230},
        {128,128,128},{255,0,0},{0,255,0},{255,255,0},{0,0,255},{255,0,255},{0,255,255},{255,255,255}};
    for (unsigned int i=0;i<16;++i) { palette[i]=fb_pack(&screen,colors[i][0],colors[i][1],colors[i][2]); }
    console_initialized=console_model_init(&console,(unsigned int)(screen.width/12),(unsigned int)(screen.height/16));
}
static void paint_cell(unsigned int row,unsigned int column,struct console_cell cell,struct console_cell old,bool valid)
{
    uint32_t fg=palette[cell.foreground&15],bg=palette[cell.background&15];
    uint32_t old_fg=palette[old.foreground&15],old_bg=palette[old.background&15];
    for (unsigned int y=0;y<16;++y) {
        uint8_t bits=y<14 && cell.character<128 ? glyph_rows[cell.character][y/2] : 0;
        uint8_t old_bits=y<14 && old.character<128 ? glyph_rows[old.character][y/2] : 0;
        for (unsigned int x=0;x<12;++x) {
            bool ink=x<10 && (bits&(1u<<(4-x/2)));
            if (cell.attributes&1) { ink=!ink; }
            uint32_t color=ink ? fg : bg;
            bool old_ink=x<10 && (old_bits&(1u<<(4-x/2)));
            if (old.attributes&1) { old_ink=!old_ink; }
            if (!valid || color!=(old_ink ? old_fg : old_bg)) { pixel(column*12+x,row*16+y,color); }
        }
    }
    ++metrics.cells;
}
static bool equal_cell(struct console_cell a,struct console_cell b)
{ return a.character==b.character && a.foreground==b.foreground && a.background==b.background && a.attributes==b.attributes; }
static void flush_console(void)
{
    if (graphics_mode || !console_initialized) { return; }
    unsigned int dirty_rows=0;
    uint64_t before_cells=metrics.cells;
    for (unsigned int r=0;r<console.rows;++r) {
        if (!console.dirty[r]) { continue; }
        bool painted=false;
        for (unsigned int c=0;c<console.columns;++c) {
            struct console_cell cell=console_model_cell(&console,r,c);
            size_t at=(size_t)r*console.columns+c;
            if (!display_valid[r] || !equal_cell(cell,displayed[at])) {
                struct console_cell old=display_valid[r] ? displayed[at] : (struct console_cell){0};
                paint_cell(r,c,cell,old,display_valid[r]); displayed[at]=cell; painted=true;
            }
        }
        display_valid[r]=true; console.dirty[r]=false;
        if (painted) { ++metrics.rows; ++dirty_rows; }
    }
    if (metrics.cells-before_cells==(uint64_t)console.rows*console.columns) { ++metrics.full_redraws; }
    console_column=console.column;
    console_row=console.current-console_model_live(&console);
    if (dirty_rows) { __asm__ volatile("sfence":::"memory"); }
}
void framebuffer_console_clear(void)
{
    irq_state f=spin_lock_irqsave(&console_lock);
#if SEYRIX_CONSOLE_VISIBILITY >= 6
    ++framebuffer_visibility_evidence.clears;
#endif
    framebuffer_startup_checkpoint(9);
    console_column=console_row=0;
    framebuffer_startup_checkpoint(10);
    setup_console();
    if (console_initialized) {
        (void)console_model_init(&console,console.columns,console.rows);
        for (unsigned int r=0;r<console.rows;++r) { display_valid[r]=false; }
        flush_console();
        /* Clear partial bottom/right cells without touching pitch padding. */
        for (uint64_t y=0;y<screen.height;++y) {
            uint64_t start=y>=console.rows*16 ? 0 : console.columns*12;
            for (uint64_t x=start;x<screen.width;++x) { pixel(x,y,0); }
        }
        __asm__ volatile("sfence":::"memory");
    }
    framebuffer_startup_checkpoint(11);
    spin_unlock_irqrestore(&console_lock,f);
}
void framebuffer_console_write(const char *s,size_t n)
{
    irq_state f=spin_lock_irqsave(&console_lock); setup_console();
    for (size_t i=0;i<n;++i) {
#if SEYRIX_CONSOLE_VISIBILITY >= 6
        uint64_t at=framebuffer_visibility_evidence.chars++;
        if (at<sizeof(framebuffer_visibility_evidence.characters)) { framebuffer_visibility_evidence.characters[at]=s[i]; }
#endif
        ++metrics.characters; console_model_put(&console,s[i]);
    }
    flush_console(); spin_unlock_irqrestore(&console_lock,f);
}
void framebuffer_console_put(char c) { framebuffer_console_write(&c,1); }
void framebuffer_console_flush(void)
{ irq_state f=spin_lock_irqsave(&console_lock); flush_console(); spin_unlock_irqrestore(&console_lock,f); }
void framebuffer_console_navigate(enum console_navigation key)
{
    irq_state f=spin_lock_irqsave(&console_lock);
    if (console_initialized) { console_model_navigate(&console,key); flush_console(); }
    spin_unlock_irqrestore(&console_lock,f);
}
void framebuffer_console_redraw(void)
{
    irq_state f=spin_lock_irqsave(&console_lock);
    for (unsigned int r=0;r<console.rows;++r) { console.dirty[r]=true; display_valid[r]=false; }
    flush_console(); spin_unlock_irqrestore(&console_lock,f);
}
struct console_metrics framebuffer_console_metrics(bool reset)
{
    irq_state f=spin_lock_irqsave(&console_lock); struct console_metrics result=metrics;
    if (reset) { metrics=(struct console_metrics){0}; }
    spin_unlock_irqrestore(&console_lock,f); return result;
}
void framebuffer_console_dimensions(unsigned int *c,unsigned int *r)
{ *c=owned_mapping ? (unsigned int)(screen.width/12) : 0; *r=owned_mapping ? (unsigned int)(screen.height/16) : 0; }
bool framebuffer_console_retains_history(void) { return true; }
uint64_t framebuffer_console_memory_bytes(void) { return console_reserved_bytes+sizeof(console)+sizeof(display_valid)+sizeof(glyph_rows)+sizeof(palette); }

#if SEYRIX_EARLY_FB
static struct limine_framebuffer probe;
static struct fb_layout probe_layout;
static uint64_t probe_hhdm;
static volatile uint8_t *probe_pixels;
static bool probe_safe, probe_failing;
static unsigned int probe_stage;
static const uint8_t probe_colors[11][3] = {
    {80,0,0}, {255,128,0}, {255,255,0}, {0,255,0}, {0,255,255},
    {0,80,255}, {128,0,255}, {255,0,255}, {255,255,255}, {0,128,128}, {0,128,0}
};
static void probe_paint(uint8_t r,uint8_t g,uint8_t b,uint32_t code,bool failure)
{
    uint32_t color=fb_pack(&probe,r,g,b),white=fb_pack(&probe,255,255,255),black=0;
    unsigned int bytes=probe.bpp/8;
    for (uint64_t y=0;y<probe.height;++y) {
        for (uint64_t x=0;x<probe.width;++x) {
            uint32_t value=color;
            /* Stage as eleven cells; failure code as 32 bits, MSB left. */
            if ((failure || probe_stage>3) && y>=probe.height/8 && y<probe.height/8+probe.height/16) {
                unsigned int cell=(unsigned int)(x*11/probe.width);
                value=cell<probe_stage ? white : black;
            }
            if (failure && y>=probe.height/4 && y<probe.height/4+probe.height/16) {
                unsigned int bit=31-(unsigned int)(x*32/probe.width);
                value=(code&(UINT32_C(1)<<bit)) ? white : black;
            }
            uint64_t at=y*probe.pitch+x*bytes;
            for (unsigned int i=0;i<bytes;++i) { probe_pixels[at+i]=(uint8_t)(value>>(8*i)); }
        }
    }
    __asm__ volatile("sfence" : : : "memory");
}
#if SEYRIX_BOOT_TRACE
/* Retained independently of the visual checkpoints; QEMU/debugger evidence.
 * IRQ-save protects 64-bit snapshots from timer updates on this single CPU. */
volatile struct {
    uint64_t magic, stage, visited, ticks, console_ready, report_complete, painted_cells, pixel_bytes;
} framebuffer_boot_evidence = {.magic=UINT64_C(0x534559524958424f)};
static unsigned int trace_stage;
static uint64_t trace_ticks;
static const uint8_t trace_digits[10][7] = {
 {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
 {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
 {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
 {14,17,17,15,1,1,14}
};
void framebuffer_boot_trace(unsigned int stage)
{
    irq_state flags=arch_irq_save();
    trace_stage=stage; trace_ticks=0;
    framebuffer_boot_evidence.stage=stage;
    if (stage<64) { framebuffer_boot_evidence.visited|=UINT64_C(1)<<stage; }
    framebuffer_boot_evidence.console_ready=console_initialized;
    framebuffer_boot_evidence.report_complete=stage==36;
    framebuffer_boot_evidence.painted_cells=metrics.cells;
    framebuffer_boot_evidence.pixel_bytes=metrics.bytes;
    /* Never paint behind the renderer's cached cells. Once the ordinary
     * console is initialized, it owns display output and progress messages. */
    if (!probe_safe || console_initialized) { arch_irq_restore(flags); return; }
    unsigned int scale=(unsigned int)(probe.width/160); if (!scale) {scale=1;}
    if (scale>4) {scale=4;}
    uint32_t white=fb_pack(&probe,255,255,255), blue=fb_pack(&probe,0,40,160);
    unsigned int bytes=probe.bpp/8;
    for (uint64_t y=0;y<probe.height && y<9u*scale;++y) {
        for (uint64_t x=0;x<probe.width && x<14u*scale;++x) {
            unsigned int cell=(unsigned int)(x/scale), row=(unsigned int)(y/scale);
            bool ink=false;
            if (row>=1 && row<=7 && cell>=2 && cell<13) {
                unsigned int at=cell-2, digit=at<5 ? (stage/10)%10 : stage%10;
                unsigned int col=at<5 ? at : at-6;
                if (col<5) {ink=(trace_digits[digit][row-1] & (1u<<(4-col)))!=0;}
            }
            uint32_t value=ink ? white : blue; uint64_t offset=y*probe.pitch+x*bytes;
            for (unsigned int b=0;b<bytes;++b) {probe_pixels[offset+b]=(uint8_t)(value>>(8*b));}
        }
    }
    __asm__ volatile("sfence":::"memory");
    arch_irq_restore(flags);
    /* No delay, UART, scheduler operation, allocation or console lock. */
}
void framebuffer_boot_trace_tick(uint64_t ticks)
{
    framebuffer_boot_evidence.ticks=ticks;
    if (!trace_stage || trace_stage==36) {return;}
    if (!trace_ticks) {trace_ticks=ticks;}
    if (ticks-trace_ticks>12000) {kernel_panic("Boot trace stage exceeded 120 seconds");}
}
#else
void framebuffer_boot_trace(unsigned int stage) {(void)stage;}
void framebuffer_boot_trace_tick(uint64_t ticks) {(void)ticks;}
#endif
void framebuffer_probe_stage(unsigned int stage)
{
    probe_stage=stage;
#if SEYRIX_BOOT_TRACE
    if (stage==1) {framebuffer_boot_trace(1);}
    return;
#endif
    if (!probe_safe || stage<1 || stage>11) { return; }
    const uint8_t *color=probe_colors[stage-1];
    if (stage==SEYRIX_BOOT_STOP) { arch_disable_interrupts(); }
    probe_paint(color[0],color[1],color[2],0,false);
    if (stage==SEYRIX_BOOT_STOP) { arch_halt(); }
    log_hex("PHYSICAL FB stage: ",stage);
    /* Visibility delay independent of PIT/interrupts; fixed finite bound. */
    for (unsigned int i=0;i<2000000;++i) { __asm__ volatile("pause"); }
}
void framebuffer_descriptor_checkpoint(unsigned int checkpoint)
{
#if SEYRIX_DESCRIPTOR_STOP
    if (!probe_safe || checkpoint<1 || checkpoint>20) { return; }
    probe_paint((uint8_t)(32+(checkpoint*53)%192),
                (uint8_t)(32+(checkpoint*97)%192),
                (uint8_t)(32+(checkpoint*137)%192),checkpoint,true);
    if (checkpoint==SEYRIX_DESCRIPTOR_STOP) { arch_halt(); }
#else
    (void)checkpoint;
#endif
}

#if SEYRIX_STARTUP_STOP
void framebuffer_startup_checkpoint(unsigned int checkpoint)
{
    if (checkpoint!=SEYRIX_STARTUP_STOP) { return; }
    arch_disable_interrupts();
    /* Use the saved aperture, independent of mutable console state. Validate
     * its active mapping even when called under a userspace CR3. No serial,
     * allocation or console operation may occur between paint and halt. */
    if (!probe_safe || !vmm_boot_range((uint64_t)probe_pixels,probe_layout.size,probe_hhdm,true)) { arch_halt(); }
    uint32_t state=0;
    if (owned_mapping) { state|=1; }
    if (pixels==probe_pixels) { state|=2; }
    if (screen.width==probe.width && screen.height==probe.height && screen.pitch==probe.pitch &&
        screen.bpp==probe.bpp && screen.red_mask_size==probe.red_mask_size &&
        screen.red_mask_shift==probe.red_mask_shift && screen.green_mask_size==probe.green_mask_size &&
        screen.green_mask_shift==probe.green_mask_shift && screen.blue_mask_size==probe.blue_mask_size &&
        screen.blue_mask_shift==probe.blue_mask_shift) { state|=4; }
    if (physical==probe_layout.physical && length==probe_layout.size &&
        map_start==probe_layout.start && map_end==probe_layout.end) { state|=8; }
    if (screen.width>=12 && screen.height>=16 && console_column<screen.width/12 && console_row<screen.height/16) { state|=16; }
    probe_paint((uint8_t)(32+(checkpoint*53)%192),
                (uint8_t)(32+(checkpoint*97)%192),
                (uint8_t)(32+(checkpoint*137)%192),checkpoint|(state<<8),true);
    arch_halt();
}
#endif
void framebuffer_probe_start(const struct limine_framebuffer_response *response,uint64_t hhdm,const struct limine_memmap_response *memory)
{
    probe_stage=1; /* Entry latched; no store until access has been validated. */
    if (!response || !vmm_boot_range((uint64_t)response,sizeof(*response),hhdm,false) ||
        response->revision>1 || !response->framebuffer_count || response->framebuffer_count>64 ||
        !vmm_boot_range((uint64_t)response->framebuffers,response->framebuffer_count*sizeof(void *),hhdm,false)) { return; }
    for (uint64_t i=0;i<response->framebuffer_count;++i) {
        const struct limine_framebuffer *f=response->framebuffers[i];
        if (!vmm_boot_range((uint64_t)f,offsetof(struct limine_framebuffer,mode_count),hhdm,false) ||
            !fb_layout_validate(f,hhdm,&probe_layout) ||
            !vmm_boot_range((uint64_t)f->address,probe_layout.size,hhdm,true) ||
            !early_aperture(memory,hhdm,&probe_layout)) { continue; }
        /* Only scalar prefix fields are copied; never retain EDID/mode pointers. */
        probe.width=f->width; probe.height=f->height; probe.pitch=f->pitch; probe.bpp=f->bpp;
        probe.red_mask_size=f->red_mask_size; probe.red_mask_shift=f->red_mask_shift;
        probe.green_mask_size=f->green_mask_size; probe.green_mask_shift=f->green_mask_shift;
        probe.blue_mask_size=f->blue_mask_size; probe.blue_mask_shift=f->blue_mask_shift;
        probe_pixels=f->address; probe_hhdm=hhdm; probe_safe=true;
        framebuffer_probe_stage(1);
        framebuffer_probe_stage(2);
        framebuffer_probe_stage(3);
        return;
    }
}
void framebuffer_probe_prepared(void)
{
    if (!probe_safe) { return; }
    for (uint64_t p=probe_layout.start;p<probe_layout.end;p+=4096) {
        struct page_mapping m;
        if (!vmm_query_page(probe_hhdm+p,&m) || m.physical!=p || !m.writable || m.executable || m.user) {
            kernel_panic("Physical probe replacement framebuffer mapping invalid");
        }
    }
    framebuffer_boot_trace(14);
    framebuffer_probe_stage(7);
}
void framebuffer_probe_switching(void) { probe_safe=false; }
void framebuffer_probe_switched(void)
{
    if (!probe_pixels) { return; }
    /* Before any post-CR3 store, validate the active translation of every page. */
    if (!vmm_boot_range((uint64_t)probe_pixels,probe_layout.size,probe_hhdm,true)) {
        kernel_panic("Physical probe active framebuffer mapping invalid");
    }
    probe_safe=true;
    framebuffer_boot_trace(15);
    framebuffer_probe_stage(8);
    framebuffer_probe_stage(9);
}
void framebuffer_probe_failure(uint32_t code,bool exception)
{
    if (!probe_safe || probe_failing) { return; }
    probe_failing=true; probe_safe=false;
    /* A fault during this walk cannot recurse into another framebuffer store. */
    if (!vmm_boot_range((uint64_t)probe_pixels,probe_layout.size,probe_hhdm,true)) { return; }
    probe_paint(255,exception ? 0 : 64,exception ? 0 : 192,code,true);
#if SEYRIX_BOOT_TRACE
    probe_safe=true;
    framebuffer_boot_trace(trace_stage);
    probe_safe=false;
#endif
}
#else
void framebuffer_boot_trace(unsigned int stage) {(void)stage;}
void framebuffer_boot_trace_tick(uint64_t ticks) {(void)ticks;}
void framebuffer_probe_start(const struct limine_framebuffer_response *r,uint64_t h,const struct limine_memmap_response *m) { (void)r; (void)h; (void)m; }
void framebuffer_probe_stage(unsigned int stage) { (void)stage; }
void framebuffer_descriptor_checkpoint(unsigned int checkpoint) { (void)checkpoint; }
void framebuffer_probe_prepared(void) { }
void framebuffer_probe_switching(void) { }
void framebuffer_probe_switched(void) { }
void framebuffer_probe_failure(uint32_t code,bool exception) { (void)code; (void)exception; }
#endif

#if SEYRIX_CONSOLE_VISIBILITY
#if SEYRIX_CONSOLE_VISIBILITY >= 3
static unsigned int visibility_writes;
#endif
#if SEYRIX_CONSOLE_VISIBILITY >= 6
static void visibility_snapshot(volatile uint64_t *out)
{
    out[0]=owned_mapping; out[1]=(uint64_t)pixels;
    out[2]=screen.width; out[3]=screen.height; out[4]=screen.pitch; out[5]=screen.bpp;
    out[6]=screen.red_mask_size; out[7]=screen.red_mask_shift;
    out[8]=screen.green_mask_size; out[9]=screen.green_mask_shift;
    out[10]=screen.blue_mask_size; out[11]=screen.blue_mask_shift;
    out[12]=physical; out[13]=length; out[14]=map_start; out[15]=map_end;
    out[16]=vmm_active_root(); out[17]=console_column; out[18]=console_row;
    uint64_t good=0,total=0;
    if (length && length<=UINT64_C(64)*1024*1024 && map_end>map_start && map_end-map_start<=UINT64_C(65)*1024*1024) {
        for (uint64_t p=map_start;p<map_end;p+=4096) {
            struct page_mapping m; ++total;
            if (vmm_query_page(boot_info.hhdm+p,&m) && m.physical==p && m.writable && !m.user && !m.executable) { ++good; }
        }
    }
    out[19]=good; out[20]=total;
    out[21]=length && pixels && vmm_boot_range((uint64_t)pixels,length,boot_info.hhdm,true);
    uint64_t hash=UINT64_C(14695981039346656037),nonzero=0;
    /* Read-only whole aperture, bounded and only after safe mapping. */
    if (out[21] && screen.height && screen.pitch && screen.pitch<=length/screen.height) {
        for (uint64_t i=0;i<length;++i) { uint8_t b=pixels[i]; hash=(hash^b)*UINT64_C(1099511628211); nonzero+=b!=0; }
    }
    out[22]=hash; out[23]=nonzero;
}
#endif
#if SEYRIX_CONSOLE_VISIBILITY >= 3
void framebuffer_visibility_write(bool before,const char *data,uint64_t size)
{
    (void)data;
#if SEYRIX_CONSOLE_VISIBILITY >= 6
    framebuffer_visibility_evidence.magic=UINT64_C(0x5345585649533031);
    if (before && !visibility_writes) { framebuffer_visibility_evidence.chars=0; }
    if (visibility_writes<16) {
        if (before) {
            framebuffer_visibility_evidence.lengths[visibility_writes]=size;
            framebuffer_visibility_evidence.write_stores[visibility_writes]=framebuffer_visibility_evidence.stores;
            framebuffer_visibility_evidence.write_foreground[visibility_writes]=framebuffer_visibility_evidence.foreground;
            visibility_snapshot(framebuffer_visibility_evidence.before[visibility_writes]);
        } else {
            framebuffer_visibility_evidence.write_stores[visibility_writes]=framebuffer_visibility_evidence.stores-framebuffer_visibility_evidence.write_stores[visibility_writes];
            framebuffer_visibility_evidence.write_foreground[visibility_writes]=framebuffer_visibility_evidence.foreground-framebuffer_visibility_evidence.write_foreground[visibility_writes];
            visibility_snapshot(framebuffer_visibility_evidence.after[visibility_writes]);
        }
    }
#else
    (void)size;
#endif
    if (!before) {
        ++visibility_writes;
#if SEYRIX_CONSOLE_VISIBILITY >= 6
        framebuffer_visibility_evidence.writes=visibility_writes;
#endif
#if SEYRIX_CONSOLE_VISIBILITY >= 3 && SEYRIX_CONSOLE_VISIBILITY <= 5
        if (visibility_writes==SEYRIX_CONSOLE_VISIBILITY-2) { arch_halt(); }
#endif
    }
}
#endif
void framebuffer_visibility_ready(void)
{
#if SEYRIX_CONSOLE_VISIBILITY >= 6
    if (framebuffer_visibility_evidence.ready) { return; }
#endif
#if SEYRIX_CONSOLE_VISIBILITY == 8
    irq_state visibility_flags=arch_irq_save();
#else
    arch_disable_interrupts();
#endif
#if SEYRIX_CONSOLE_VISIBILITY >= 6
    visibility_snapshot(framebuffer_visibility_evidence.prompt);
    framebuffer_visibility_evidence.clears_at_ready=framebuffer_visibility_evidence.clears;
    framebuffer_visibility_evidence.stores_at_ready=framebuffer_visibility_evidence.stores;
    framebuffer_visibility_evidence.ready=1;
#endif
#if SEYRIX_CONSOLE_VISIBILITY == 2 || SEYRIX_CONSOLE_VISIBILITY == 7
    const char marker[]="[VIS]";
    for (unsigned int i=0;i<sizeof(marker)-1;++i) { framebuffer_console_put(marker[i]); }
#endif
#if SEYRIX_CONSOLE_VISIBILITY == 8
    /* Preserve the actual IF=0 syscall environment; the scheduler's idle
     * thread enables interrupts after the ordinary locked stdin wait. */
    arch_irq_restore(visibility_flags);
    return;
#else
#if SEYRIX_CONSOLE_VISIBILITY >= 6
    visibility_snapshot(framebuffer_visibility_evidence.final);
#endif
    arch_halt();
#endif
}
#if SEYRIX_CONSOLE_VISIBILITY == 8
void framebuffer_visibility_tick(void)
{
    if (framebuffer_visibility_evidence.ready && ++framebuffer_visibility_evidence.later_ticks==100) {
        visibility_snapshot(framebuffer_visibility_evidence.final);
        arch_halt();
    }
}
#endif
#endif


bool framebuffer_graphics_info(struct gfx_display *out)
{
    if (!owned_mapping || !pixels || !length) { return false; }
    *out=(struct gfx_display){(uint32_t)screen.width,(uint32_t)screen.height,GFX_XRGB8888,GFX_WIDTH_MAX,GFX_HEIGHT_MAX,0};
    return true;
}
void framebuffer_graphics_mode(bool enabled)
{
    irq_state f=spin_lock_irqsave(&console_lock);
    graphics_mode=enabled;
    if (!enabled) {
        for (uint64_t y=0;y<screen.height;++y) {
            for (uint64_t x=0;x<screen.width;++x) { pixel(x,y,0); }
        }
        for (unsigned int r=0;r<console.rows;++r) { display_valid[r]=false; console.dirty[r]=true; }
        flush_console();
        __asm__ volatile("sfence":::"memory");
    }
    spin_unlock_irqrestore(&console_lock,f);
}
uint64_t framebuffer_graphics_present(const uint32_t *data,unsigned int width,unsigned int height,int32_t x,int32_t y)
{
    uint64_t written_bytes=0;
    irq_state f=spin_lock_irqsave(&console_lock);
    if (graphics_mode && width<=GFX_FRAME_WIDTH_MAX && height<=GFX_FRAME_HEIGHT_MAX) {
        graphics_writer=true;
#if SEYRIX_CONSOLE_VISIBILITY < 6
        bool xrgb32=screen.bpp==32 && !(screen.pitch&3u) && !((uintptr_t)pixels&3u) &&
            screen.red_mask_size==8u && screen.red_mask_shift==16u &&
            screen.green_mask_size==8u && screen.green_mask_shift==8u &&
            screen.blue_mask_size==8u && screen.blue_mask_shift==0u;
#else
        bool xrgb32=false;
#endif
        int64_t left=x,right=(int64_t)x+width;
        if(left<0) { left=0; }
        if(right>(int64_t)screen.width) { right=screen.width; }
        if(xrgb32 && left<right) {
            uint32_t source_column=(uint32_t)(left-x);
            uint32_t column_count=(uint32_t)(right-left);
            for(unsigned int row=0;row<height;++row) {
                int64_t dy=(int64_t)y+row;
                if(dy<0 || (uint64_t)dy>=screen.height) { continue; }
                const uint32_t *source=data+(uint64_t)row*width+source_column;
                volatile uint32_t *destination=(volatile uint32_t *)(pixels+(uint64_t)dy*screen.pitch+
                    (uint64_t)left*4u);
                uint32_t remaining=column_count;
                /* XRGB ignores the high byte; paired qword stores avoid the
                 * per-pixel mask/branch overhead on the linear scanout copy. */
                if(remaining && ((uintptr_t)destination&7u)) {
                    *destination++=*source++;
                    --remaining;
                }
                uint64_t pairs=remaining/2u;
                if(pairs) {
                    const uint64_t *source_pairs=(const uint64_t *)(const void *)source;
                    volatile uint64_t *destination_pairs=(volatile uint64_t *)(void *)destination;
                    __asm__ volatile("cld; rep movsq"
                        : "+D"(destination_pairs), "+S"(source_pairs), "+c"(pairs)
                        : : "memory");
                    source+=(remaining&~1u);
                    destination+=(remaining&~1u);
                }
                if(remaining&1u) { *destination=*source; }
                metrics.bytes+=(uint64_t)column_count*4u;
                written_bytes+=(uint64_t)column_count*4u;
            }
        } else {
            for (unsigned int row=0;row<height;++row) {
                int64_t dy=(int64_t)y+row;
                if (dy<0 || (uint64_t)dy>=screen.height) { continue; }
                for (unsigned int column=0;column<width;++column) {
                    int64_t dx=(int64_t)x+column;
                    if (dx<0 || (uint64_t)dx>=screen.width) { continue; }
                    uint32_t c=data[(uint64_t)row*width+column];
                    pixel((uint64_t)dx,(uint64_t)dy,fb_pack(&screen,(uint8_t)(c>>16),(uint8_t)(c>>8),(uint8_t)c));
                    written_bytes+=screen.bpp/8u;
                }
            }
        }
        graphics_writer=false; __asm__ volatile("sfence":::"memory");
    }
    spin_unlock_irqrestore(&console_lock,f);
    return written_bytes;
}
