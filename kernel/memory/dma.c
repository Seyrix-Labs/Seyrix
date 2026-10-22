#include <seyrix/dma.h>
#include <seyrix/boot.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>

/* Covers 2 AHCI HBAs x 32 ports x 4 regions, 2 NVMe controllers x 7,
 * 8 VirtIO block devices x 3, one VirtIO-GPU x 3, with 23 spare records. */
#define DMA_REGION_LIMIT 320u
#define DMA_SG_LIST_LIMIT 64u

struct dma_region_record {
    uint64_t physical, device_address;
    void *address;
    uint32_t pages, generation;
    enum dma_ownership_state ownership;
    bool active;
};

struct dma_sg_record {
    struct dma_sg_entry *entries;
    uint64_t checksum;
    uint32_t count, generation;
    enum dma_ownership_state ownership;
    bool active;
};

static struct dma_region_record regions[DMA_REGION_LIMIT];
static struct dma_sg_record sg_lists[DMA_SG_LIST_LIMIT];
static uint64_t live_pages, pinned_pages, quarantined_pages;

static struct dma_region_record *region_record(const struct dma_region *region)
{
    if (!region || region->slot>=DMA_REGION_LIMIT) { return 0; }
    struct dma_region_record *record=&regions[region->slot];
    if (!record->active || record->generation!=region->generation ||
        record->physical!=region->physical || record->device_address!=region->device_address ||
        record->address!=region->address || record->pages!=region->pages) { return 0; }
    return record;
}

static struct dma_sg_record *sg_record(const struct dma_sg_list *list)
{
    if (!list || list->slot>=DMA_SG_LIST_LIMIT) { return 0; }
    struct dma_sg_record *record=&sg_lists[list->slot];
    if (!record->active || record->generation!=list->generation ||
        record->entries!=list->entries || record->count!=list->count) { return 0; }
    return record;
}

static uint64_t sg_checksum(const struct dma_sg_entry *entries,uint32_t count)
{
    uint64_t hash=UINT64_C(14695981039346656037);
    for (uint32_t i=0;i<count;++i) {
        uint64_t values[2]={entries[i].physical_address,entries[i].device_address};
        for (unsigned int j=0;j<2;++j) {
            uint64_t value=values[j];
            for (unsigned int byte=0;byte<8;++byte) {
                hash^=(uint8_t)value;
                hash*=UINT64_C(1099511628211);
                value>>=8;
            }
        }
    }
    return hash;
}

static void region_state(struct dma_region *region,enum dma_ownership_state ownership)
{
    struct dma_region_record *record=region_record(region);
    if (!record) { return; }
    record->ownership=ownership;
    region->ownership=ownership;
    region->quarantined=ownership==DMA_OWNERSHIP_QUARANTINED;
}

static bool sg_content_valid(const struct dma_sg_record *record)
{
    return record && record->entries && record->count &&
        sg_checksum(record->entries,record->count)==record->checksum;
}

static void sg_mark_quarantined(struct dma_sg_record *record)
{
    if (record && record->active && record->ownership!=DMA_OWNERSHIP_QUARANTINED) {
        record->ownership=DMA_OWNERSHIP_QUARANTINED;
        quarantined_pages+=record->count;
    }
}

bool dma_alloc_pages_below(struct dma_region *region,unsigned int pages,uint64_t limit)
{
    if (!region || region->physical || region->ownership!=DMA_OWNERSHIP_NONE ||
        !pages || pages>256 || limit<PAGE_SIZE) { return false; }
    irq_state flags=arch_irq_save();
    unsigned int slot=DMA_REGION_LIMIT;
    for (unsigned int i=0;i<DMA_REGION_LIMIT;++i) {
        if (!regions[i].active) { slot=i; break; }
    }
    if (slot==DMA_REGION_LIMIT) { arch_irq_restore(flags); return false; }
    uint64_t physical=pmm_alloc_pages_below(pages,limit);
    if (!physical || pages>(UINT64_MAX-physical)/PAGE_SIZE) {
        if (physical) {
            for (unsigned int i=0;i<pages;++i) {
                if (!pmm_free_page(physical+(uint64_t)i*PAGE_SIZE)) { kernel_panic("DMA allocation rollback"); }
            }
        }
        arch_irq_restore(flags); return false;
    }
    unsigned int pinned=0;
    for (;pinned<pages;++pinned) {
        if (!pmm_pin_page(physical+(uint64_t)pinned*PAGE_SIZE)) { break; }
    }
    if (pinned!=pages) {
        while (pinned) {
            --pinned;
            if (!pmm_unpin_page(physical+(uint64_t)pinned*PAGE_SIZE)) { kernel_panic("DMA pin rollback"); }
        }
        for (unsigned int i=0;i<pages;++i) {
            if (!pmm_free_page(physical+(uint64_t)i*PAGE_SIZE)) { kernel_panic("DMA allocation rollback"); }
        }
        arch_irq_restore(flags); return false;
    }
    void *address=(void *)(uintptr_t)(boot_info.hhdm+physical);
    unsigned char *bytes=address;
    for (uint64_t i=0;i<(uint64_t)pages*PAGE_SIZE;++i) { bytes[i]=0; }
    struct dma_region_record *record=&regions[slot];
    uint32_t generation=record->generation+1u;
    if (!generation) { generation=1; }
    *record=(struct dma_region_record){
        .physical=physical,.device_address=physical,.address=address,
        .pages=pages,.generation=generation,.ownership=DMA_OWNERSHIP_CPU,.active=true
    };
    *region=(struct dma_region){
        .physical=physical,.device_address=physical,.address=address,.pages=pages,
        .generation=generation,.slot=(uint16_t)slot,.ownership=DMA_OWNERSHIP_CPU
    };
    live_pages+=pages; pinned_pages+=pages;
    arch_irq_restore(flags); return true;
}

bool dma_alloc_pages(struct dma_region *region,unsigned int pages)
{ return dma_alloc_pages_below(region,pages,UINT64_MAX); }

bool dma_device_publish(struct dma_region *region)
{
    irq_state flags=arch_irq_save();
    struct dma_region_record *record=region_record(region);
    bool ok=record && record->ownership==DMA_OWNERSHIP_CPU;
    if (ok) { region_state(region,DMA_OWNERSHIP_DEVICE); }
    arch_irq_restore(flags); return ok;
}

bool dma_device_complete(struct dma_region *region)
{
    irq_state flags=arch_irq_save();
    struct dma_region_record *record=region_record(region);
    bool ok=record && record->ownership==DMA_OWNERSHIP_DEVICE;
    if (ok) { region_state(region,DMA_OWNERSHIP_CPU); }
    arch_irq_restore(flags); return ok;
}

bool dma_device_quiesced(struct dma_region *region)
{
    irq_state flags=arch_irq_save();
    struct dma_region_record *record=region_record(region);
    bool ok=record && (record->ownership==DMA_OWNERSHIP_CPU ||
                       record->ownership==DMA_OWNERSHIP_DEVICE);
    if (ok && record->ownership==DMA_OWNERSHIP_DEVICE) { region_state(region,DMA_OWNERSHIP_CPU); }
    arch_irq_restore(flags); return ok;
}

bool dma_release(struct dma_region *region)
{
    if (!region) { return false; }
    irq_state flags=arch_irq_save();
    struct dma_region_record *record=region_record(region);
    if (!record || record->ownership!=DMA_OWNERSHIP_CPU) { arch_irq_restore(flags); return false; }
    for (uint32_t i=0;i<record->pages;++i) {
        uint64_t physical=record->physical+(uint64_t)i*PAGE_SIZE;
        if (!pmm_unpin_and_free_page(physical)) { kernel_panic("DMA ownership release"); }
    }
    live_pages-=record->pages; pinned_pages-=record->pages;
    record->active=false;
    *region=(struct dma_region){0};
    arch_irq_restore(flags); return true;
}

void dma_quarantine(struct dma_region *region)
{
    irq_state flags=arch_irq_save();
    struct dma_region_record *record=region_record(region);
    if (record && record->ownership!=DMA_OWNERSHIP_QUARANTINED) {
        region_state(region,DMA_OWNERSHIP_QUARANTINED);
        quarantined_pages+=record->pages;
    }
    arch_irq_restore(flags);
}

bool dma_sg_pin_pages(struct dma_sg_list *list,uint32_t count,
                      uint64_t exclusive_device_address_limit)
{
    if (!list || !list->entries || !count || count>list->capacity ||
        list->ownership!=DMA_OWNERSHIP_NONE || list->count ||
        exclusive_device_address_limit<PAGE_SIZE) { return false; }
    irq_state flags=arch_irq_save();
    unsigned int slot=DMA_SG_LIST_LIMIT;
    for (unsigned int i=0;i<DMA_SG_LIST_LIMIT;++i) {
        if (!sg_lists[i].active) { slot=i; break; }
    }
    if (slot==DMA_SG_LIST_LIMIT) { arch_irq_restore(flags); return false; }
    uint32_t pinned=0;
    for (;pinned<count;++pinned) {
        uint64_t physical=list->entries[pinned].physical_address;
        if (!physical || (physical&(PAGE_SIZE-1)) || physical>UINT64_MAX-PAGE_SIZE ||
            physical>=exclusive_device_address_limit ||
            PAGE_SIZE>exclusive_device_address_limit-physical || !pmm_pin_page(physical)) { break; }
        list->entries[pinned].device_address=physical; /* Identity DMA: no IOMMU. */
    }
    if (pinned!=count) {
        while (pinned) {
            --pinned;
            if (!pmm_unpin_page(list->entries[pinned].physical_address)) { kernel_panic("DMA SG pin rollback"); }
            list->entries[pinned].device_address=0;
        }
        arch_irq_restore(flags); return false;
    }
    struct dma_sg_record *record=&sg_lists[slot];
    uint32_t generation=record->generation+1u;
    if (!generation) { generation=1; }
    uint64_t checksum=sg_checksum(list->entries,count);
    *record=(struct dma_sg_record){
        .entries=list->entries,.checksum=checksum,.count=count,.generation=generation,
        .ownership=DMA_OWNERSHIP_CPU,.active=true
    };
    list->count=count; list->generation=generation; list->slot=(uint16_t)slot;
    list->ownership=DMA_OWNERSHIP_CPU;
    pinned_pages+=count;
    arch_irq_restore(flags); return true;
}

bool dma_sg_device_publish(struct dma_sg_list *list)
{
    irq_state flags=arch_irq_save(); struct dma_sg_record *record=sg_record(list);
    bool ok=record && record->ownership==DMA_OWNERSHIP_CPU;
    if (ok && !sg_content_valid(record)) { sg_mark_quarantined(record); list->ownership=DMA_OWNERSHIP_QUARANTINED; ok=false; }
    if (ok) { record->ownership=DMA_OWNERSHIP_DEVICE; list->ownership=DMA_OWNERSHIP_DEVICE; }
    arch_irq_restore(flags); return ok;
}

bool dma_sg_device_complete(struct dma_sg_list *list)
{
    irq_state flags=arch_irq_save(); struct dma_sg_record *record=sg_record(list);
    bool ok=record && record->ownership==DMA_OWNERSHIP_DEVICE;
    if (ok && !sg_content_valid(record)) { sg_mark_quarantined(record); list->ownership=DMA_OWNERSHIP_QUARANTINED; ok=false; }
    if (ok) { record->ownership=DMA_OWNERSHIP_CPU; list->ownership=DMA_OWNERSHIP_CPU; }
    arch_irq_restore(flags); return ok;
}

bool dma_sg_device_quiesced(struct dma_sg_list *list)
{
    irq_state flags=arch_irq_save(); struct dma_sg_record *record=sg_record(list);
    bool ok=record && (record->ownership==DMA_OWNERSHIP_CPU ||
                       record->ownership==DMA_OWNERSHIP_DEVICE);
    if (ok && !sg_content_valid(record)) { sg_mark_quarantined(record); list->ownership=DMA_OWNERSHIP_QUARANTINED; ok=false; }
    else if (ok) { record->ownership=DMA_OWNERSHIP_CPU; list->ownership=DMA_OWNERSHIP_CPU; }
    arch_irq_restore(flags); return ok;
}

bool dma_sg_unpin(struct dma_sg_list *list)
{
    if (!list) { return false; }
    irq_state flags=arch_irq_save(); struct dma_sg_record *record=sg_record(list);
    if (!record || record->ownership!=DMA_OWNERSHIP_CPU || !sg_content_valid(record)) {
        if (record && !sg_content_valid(record)) { sg_mark_quarantined(record); list->ownership=DMA_OWNERSHIP_QUARANTINED; }
        arch_irq_restore(flags); return false;
    }
    for (uint32_t i=0;i<record->count;++i) {
        if (!pmm_unpin_page(record->entries[i].physical_address)) { kernel_panic("DMA SG unpin ownership"); }
    }
    pinned_pages-=record->count;
    record->active=false;
    list->count=0; list->generation=0; list->slot=0; list->ownership=DMA_OWNERSHIP_NONE;
    arch_irq_restore(flags); return true;
}

void dma_sg_quarantine(struct dma_sg_list *list)
{
    irq_state flags=arch_irq_save(); struct dma_sg_record *record=sg_record(list);
    if (record) {
        sg_mark_quarantined(record);
        list->ownership=DMA_OWNERSHIP_QUARANTINED;
    }
    arch_irq_restore(flags);
}

uint64_t dma_live_pages(void) { return live_pages; }
uint64_t dma_pinned_pages(void) { return pinned_pages; }
uint64_t dma_quarantined_pages(void) { return quarantined_pages; }
