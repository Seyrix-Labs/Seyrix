#include <seyrix/boot.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>

static uint8_t *eligible, *allocated, *pin_low, *pin_high, *free_pending;
static uint64_t frame_count, free_frames, next_frame;
static uint64_t metadata_physical, metadata_length;

static bool bit_get(const uint8_t *bits, uint64_t frame)
{
    return (bits[frame / 8] & (1u << (frame % 8))) != 0;
}

static void bit_set(uint8_t *bits, uint64_t frame, bool value)
{
    uint8_t mask = (uint8_t)(1u << (frame % 8));
    if (value) {
        bits[frame / 8] |= mask;
    } else {
        bits[frame / 8] &= (uint8_t)~mask;
    }
}

static unsigned int pin_count(uint64_t frame)
{
    return (bit_get(pin_low,frame) ? 1u : 0u) | (bit_get(pin_high,frame) ? 2u : 0u);
}

static void pin_count_set(uint64_t frame,unsigned int count)
{
    bit_set(pin_low,frame,(count&1u)!=0);
    bit_set(pin_high,frame,(count&2u)!=0);
}

void pmm_init(void)
{
    uint64_t highest = 0;
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        if (r->length>UINT64_MAX-r->base) { kernel_panic("PMM memory map overflow"); }
        if (r->type == MEMORY_USABLE && r->base + r->length > highest) {
            highest = r->base + r->length;
        }
    }
    frame_count = highest / PAGE_SIZE;
    if (frame_count == 0) {
        kernel_panic("No usable physical memory");
    }
    if (frame_count>UINT64_MAX-7) { kernel_panic("PMM frame count overflow"); }
    uint64_t bytes = (frame_count + 7) / 8;
    if (bytes>(UINT64_MAX-(PAGE_SIZE-1))/5) { kernel_panic("PMM metadata size overflow"); }
    uint64_t storage = (5 * bytes + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    uint64_t metadata = 0;
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        uint64_t start = (r->base + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        if (start == 0) {
            start = PAGE_SIZE;
        }
        uint64_t end = (r->base + r->length) & ~(PAGE_SIZE - 1);
        if (r->type == MEMORY_USABLE && start <= end && storage <= end - start) {
            metadata = start;
            break;
        }
    }
    if (metadata == 0) {
        kernel_panic("No contiguous region for PMM metadata");
    }
    metadata_physical = metadata;
    metadata_length = storage;
    eligible = (uint8_t *)(boot_info.hhdm + metadata);
    allocated = eligible + bytes;
    pin_low = allocated + bytes;
    pin_high = pin_low + bytes;
    free_pending = pin_high + bytes;
    for (uint64_t i = 0; i < storage; ++i) {
        eligible[i] = 0;
    }
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        if (r->type != MEMORY_USABLE) {
            continue;
        }
        uint64_t first = (r->base + PAGE_SIZE - 1) / PAGE_SIZE;
        uint64_t end = (r->base + r->length) / PAGE_SIZE;
        for (uint64_t frame = first; frame < end; ++frame) {
            uint64_t address = frame * PAGE_SIZE;
            if (frame != 0 && (address < metadata || address >= metadata + storage)) {
                bit_set(eligible, frame, true);
                ++free_frames;
            }
        }
    }
    log_hex("PMM metadata physical: ", metadata);
    log_hex("PMM free frames: ", free_frames);
    if (free_frames == 0) {
        kernel_panic("No free physical frames");
    }
}

static uint64_t alloc_page(void)
{
    if (free_frames == 0) {
        return 0;
    }
    for (uint64_t scanned = 0; scanned < frame_count; ++scanned) {
        uint64_t frame = next_frame;
        next_frame = (next_frame + 1) % frame_count;
        if (bit_get(eligible, frame) && !bit_get(allocated, frame)) {
            bit_set(allocated, frame, true);
            --free_frames;
            return frame * PAGE_SIZE;
        }
    }
    kernel_panic("PMM accounting corrupted");
}

static bool free_page(uint64_t physical)
{
    uint64_t frame = physical / PAGE_SIZE;
    if ((physical & (PAGE_SIZE - 1)) != 0 || frame >= frame_count ||
        !bit_get(eligible, frame) || !bit_get(allocated, frame)) {
        return false;
    }
    if (pin_count(frame)) {
        if (bit_get(free_pending,frame)) { return false; }
        bit_set(free_pending,frame,true);
        return true;
    }
    bit_set(allocated, frame, false);
    bit_set(free_pending,frame,false);
    ++free_frames;
    return true;
}

static uint64_t alloc_pages_below(unsigned int pages, uint64_t limit)
{
    uint64_t end=limit/PAGE_SIZE, run=0;
    if (!pages || pages>free_frames) { return 0; }
    if (end>frame_count) { end=frame_count; }
    for (uint64_t frame=1;frame<end;++frame) {
        if (bit_get(eligible,frame) && !bit_get(allocated,frame)) { ++run; } else { run=0; }
        if (run==pages) {
            uint64_t first=frame+1-pages;
            for (uint64_t i=first;i<=frame;++i) { bit_set(allocated,i,true); }
            free_frames-=pages; return first*PAGE_SIZE;
        }
    }
    return 0;
}

uint64_t pmm_alloc_page(void)
{ irq_state f=arch_irq_save(); uint64_t p=alloc_page(); arch_irq_restore(f); return p; }
uint64_t pmm_alloc_page_preserving(uint64_t minimum_free_pages)
{
    irq_state f=arch_irq_save();
    uint64_t p=free_frames>minimum_free_pages ? alloc_page() : 0;
    arch_irq_restore(f); return p;
}
bool pmm_free_page(uint64_t physical)
{ irq_state f=arch_irq_save(); bool ok=free_page(physical); arch_irq_restore(f); return ok; }
bool pmm_pin_page(uint64_t physical)
{
    irq_state f=arch_irq_save(); uint64_t frame=physical/PAGE_SIZE;
    bool ok=(physical&(PAGE_SIZE-1))==0 && frame<frame_count &&
        bit_get(eligible,frame) && bit_get(allocated,frame) &&
        !bit_get(free_pending,frame) && pin_count(frame)<3;
    if (ok) { pin_count_set(frame,pin_count(frame)+1); }
    arch_irq_restore(f); return ok;
}
bool pmm_unpin_page(uint64_t physical)
{
    irq_state f=arch_irq_save(); uint64_t frame=physical/PAGE_SIZE;
    bool ok=(physical&(PAGE_SIZE-1))==0 && frame<frame_count &&
        bit_get(eligible,frame) && bit_get(allocated,frame) && pin_count(frame)>0;
    if (ok) {
        unsigned int count=pin_count(frame)-1;
        pin_count_set(frame,count);
        if (!count && bit_get(free_pending,frame)) {
            bit_set(free_pending,frame,false);
            bit_set(allocated,frame,false);
            ++free_frames;
        }
    }
    arch_irq_restore(f); return ok;
}
bool pmm_unpin_and_free_page(uint64_t physical)
{
    irq_state f=arch_irq_save(); uint64_t frame=physical/PAGE_SIZE;
    bool ok=(physical&(PAGE_SIZE-1))==0 && frame<frame_count &&
        bit_get(eligible,frame) && bit_get(allocated,frame) && pin_count(frame)>0;
    if (ok) {
        bit_set(free_pending,frame,true);
        unsigned int count=pin_count(frame)-1;
        pin_count_set(frame,count);
        if (!count) {
            bit_set(free_pending,frame,false);
            bit_set(allocated,frame,false);
            ++free_frames;
        }
    }
    arch_irq_restore(f); return ok;
}
uint64_t pmm_alloc_pages_below(unsigned int pages, uint64_t limit)
{ irq_state f=arch_irq_save(); uint64_t p=alloc_pages_below(pages,limit); arch_irq_restore(f); return p; }
uint64_t pmm_free_count(void)
{ irq_state f=arch_irq_save(); uint64_t n=free_frames; arch_irq_restore(f); return n; }

void pmm_self_test(void)
{
    uint64_t before = free_frames;
    uint64_t pages[32];
    for (unsigned int i = 0; i < 32; ++i) {
        pages[i] = pmm_alloc_page();
        if (pages[i] == 0 || (pages[i] & 4095) != 0) {
            kernel_panic("PMM allocation self-test failed");
        }
        for (unsigned int j = 0; j < i; ++j) {
            if (pages[i] == pages[j]) {
                kernel_panic("PMM duplicate allocation");
            }
        }
        volatile uint64_t *data = (volatile uint64_t *)(boot_info.hhdm + pages[i]);
        data[0] = pages[i];
        data[511] = ~pages[i];
    }
    if (free_frames != before - 32 || pmm_free_page(pages[0] + 1) ||
        pmm_free_page(0) || pmm_free_page(boot_info.kernel_physical)) {
        kernel_panic("PMM invalid-free self-test failed");
    }
    for (unsigned int i = 0; i < 32; ++i) {
        volatile uint64_t *data = (volatile uint64_t *)(boot_info.hhdm + pages[i]);
        if (data[0] != pages[i] || data[511] != ~pages[i] ||
            !pmm_free_page(pages[i]) || pmm_free_page(pages[i])) {
            kernel_panic("PMM free/double-free self-test failed");
        }
    }
    if (free_frames != before) {
        kernel_panic("PMM self-test leaked frames");
    }
    uint64_t pinned=pmm_alloc_page();
    if (!pinned || !pmm_pin_page(pinned) || !pmm_pin_page(pinned) ||
        !pmm_pin_page(pinned) || pmm_pin_page(pinned) || !pmm_free_page(pinned) ||
        pmm_pin_page(pinned) || free_frames!=before-1 || !pmm_unpin_page(pinned) ||
        free_frames!=before-1 || !pmm_unpin_page(pinned) || free_frames!=before-1 ||
        !pmm_unpin_page(pinned) || pmm_unpin_page(pinned) || free_frames!=before) {
        kernel_panic("PMM DMA pin lifetime self-test failed");
    }
    if (pmm_free_page(metadata_physical)) {
        kernel_panic("PMM metadata reservation self-test failed");
    }
    for (uint64_t i = 0; i < boot_info.count; ++i) {
        const struct memory_region *r = &boot_info.regions[i];
        uint64_t sample = (r->base + 4095) & ~UINT64_C(4095);
        if (r->type != MEMORY_USABLE && sample <= r->base + r->length &&
            PAGE_SIZE <= r->base + r->length - sample && pmm_free_page(sample)) {
            kernel_panic("PMM nonusable reservation self-test failed");
        }
    }
#if SEYRIX_TEST_MODE == 7
    /* Exhaust only in the explicit Memory image. Link free frames through
     * their direct-map aliases, without needing another allocation. */
    uint64_t head = 0, count = 0;
    while (free_frames != 0) {
        uint64_t page = pmm_alloc_page();
        bool usable = false;
        for (uint64_t i = 0; i < boot_info.count; ++i) {
            const struct memory_region *r = &boot_info.regions[i];
            if (r->type == MEMORY_USABLE && page >= r->base && page - r->base <= r->length &&
                PAGE_SIZE <= r->length - (page - r->base)) {
                usable = true;
            }
        }
        if (page == 0 || !usable || (page >= metadata_physical && page < metadata_physical + metadata_length)) {
            kernel_panic("PMM exhaustion allocated reserved frame");
        }
        *(uint64_t *)(boot_info.hhdm + page) = head;
        head = page;
        ++count;
    }
    if (count != before || pmm_alloc_page() != 0) {
        kernel_panic("PMM exhaustion accounting failed");
    }
    while (head != 0) {
        uint64_t page = head;
        head = *(uint64_t *)(boot_info.hhdm + page);
        if (!pmm_free_page(page)) {
            kernel_panic("PMM exhaustion recovery failed");
        }
    }
    if (free_frames != before) {
        kernel_panic("PMM exhaustion recovery leaked frames");
    }
    log_hex("PMM exhaustion frames checked: ", count);
    log_text("PASS: PMM exhaustion, usable-only frames, OOM, full recovery.\n");
#endif
    log_text("PASS: PMM allocation/free, isolation, reservations, invalid/double free.\n");
}
