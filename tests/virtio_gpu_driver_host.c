#include <seyrix/boot.h>
#include <seyrix/dma.h>
#include <seyrix/display.h>
#include <seyrix/memory.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/pmm.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/time.h>
#include "virtio_gpu_driver_host.h"
#include <seyrix/vmm.h>

#define HOST_PAGE_COUNT 1024u
#define SESSION_HANDLE UINT64_C(0x5345535300000001)
#define OUTPUT_HANDLE UINT64_C(0x5647505500000001)
#define BUFFER_HANDLE UINT64_C(0x4255464600000001)
#define HOST_COMMAND_DMA_PAGES 33u
#define CHECK(expression) do { if (!(expression)) { return __LINE__; } } while (0)

struct boot_info boot_info;
static _Alignas(PAGE_SIZE) uint8_t host_memory[HOST_PAGE_COUNT * PAGE_SIZE];
static struct vgpu_common_cfg host_common;
static _Alignas(PAGE_SIZE) uint8_t host_notify[PAGE_SIZE];
static uint64_t host_ticks;
static uint16_t host_pci_command;
static uint32_t pci_write_count, host_commands, completions;
static struct display_backend_completion last_completion;
static bool reset_timeout;

enum host_fault {
    HOST_FAULT_NONE = 0,
    HOST_FAULT_HOLD_ATTACH,
    HOST_FAULT_BAD_FENCE_ATTACH,
    HOST_FAULT_BAD_ID_ATTACH,
    HOST_FAULT_DOUBLE_ATTACH
};
static enum host_fault fault;
static uint16_t fake_seen_available;
static struct {
    bool active;
    volatile struct vgpu_virtq_used *used;
    uint64_t response_address, fence_id;
    uint16_t used_index;
} late_completion;

irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state flags) { (void)flags; }
void log_text(const char *text) { (void)text; }
void log_hex(const char *text, uint64_t value) { (void)text; (void)value; }
_Noreturn void kernel_panic(const char *reason) { (void)reason; __builtin_trap(); }
void thread_yield(void) { ++host_ticks; }
uint64_t kernel_ticks(void) { return host_ticks; }
uint64_t timer_period_ns(void) { return UINT64_C(10000000); }

static void *physical_pointer(uint64_t hhdm, uint64_t physical)
{
    if (physical > UINT64_MAX - hhdm) { return 0; }
    return (void *)(uintptr_t)(hhdm + physical);
}

static void deliver_response(volatile struct vgpu_virtq_used *used,
                             uint64_t response_address, uint64_t fence_id,
                             uint16_t used_index, uint64_t hhdm,
                             enum host_fault current_fault)
{
    struct vgpu_ctrl_hdr *response = physical_pointer(hhdm, response_address);
    if (!response) { return; }
    memset(response, 0, sizeof(*response));
    response->type = VGPU_RESP_OK_NODATA;
    response->flags = VGPU_FLAG_FENCE;
    response->fence_id = current_fault == HOST_FAULT_BAD_FENCE_ATTACH ? fence_id - 1 : fence_id;
    uint32_t id = current_fault == HOST_FAULT_BAD_ID_ATTACH ? 1u : 0u;
    used->ring[used_index % VGPU_QUEUE_SIZE] = (struct vgpu_virtq_used_elem){id, sizeof(*response)};
    if (current_fault == HOST_FAULT_DOUBLE_ATTACH) {
        used->ring[(used_index + 1) % VGPU_QUEUE_SIZE] =
            (struct vgpu_virtq_used_elem){0, sizeof(*response)};
        used->idx = (uint16_t)(used_index + 2);
    } else {
        used->idx = (uint16_t)(used_index + 1);
    }
}

void virtio_gpu_driver_host_step(volatile struct vgpu_common_cfg *common,
                                volatile struct vgpu_virtq_desc *descriptors,
                                volatile struct vgpu_virtq_avail *available,
                                volatile struct vgpu_virtq_used *used,
                                uint64_t hhdm)
{
    (void)common;
    if (!descriptors || !available || !used || available->idx == fake_seen_available) { return; }
    uint16_t request_slot = fake_seen_available % VGPU_QUEUE_SIZE;
    uint16_t head = available->ring[request_slot];
    fake_seen_available = available->idx;
    if (head >= VGPU_QUEUE_SIZE) { return; }
    struct vgpu_virtq_desc first = descriptors[head];
    if (!(first.flags & VGPU_DESC_F_NEXT) || first.next >= VGPU_QUEUE_SIZE) { return; }
    struct vgpu_virtq_desc second = descriptors[first.next];
    struct vgpu_ctrl_hdr *request = physical_pointer(hhdm, first.addr);
    if (!request) { return; }
    ++host_commands;
    if (request->type == VGPU_CMD_RESOURCE_ATTACH_BACKING && fault != HOST_FAULT_NONE) {
        enum host_fault current_fault = fault;
        fault = HOST_FAULT_NONE;
        if (current_fault == HOST_FAULT_HOLD_ATTACH) {
            late_completion.active = true;
            late_completion.used = used;
            late_completion.response_address = second.addr;
            late_completion.fence_id = request->fence_id;
            late_completion.used_index = used->idx;
            return;
        }
        deliver_response(used, second.addr, request->fence_id, used->idx, hhdm,
                         current_fault);
        return;
    }
    deliver_response(used, second.addr, request->fence_id, used->idx, hhdm, HOST_FAULT_NONE);
}

void virtio_gpu_driver_host_status_write(volatile struct vgpu_common_cfg *common,
                                         uint8_t status)
{
    if (status == 0 && reset_timeout) { return; }
    common->device_status = status;
}

void virtio_gpu_driver_host_reset_model(void)
{
    host_ticks = 0;
    host_pci_command = UINT16_C(0x0004);
    pci_write_count = 0;
    host_commands = 0;
    completions = 0;
    memset(&last_completion, 0, sizeof(last_completion));
    reset_timeout = false;
    fault = HOST_FAULT_NONE;
    fake_seen_available = 0;
    memset(&late_completion, 0, sizeof(late_completion));
    memset(&host_common, 0, sizeof(host_common));
    memset(host_notify, 0, sizeof(host_notify));
}

void virtio_gpu_driver_host_deliver_late(void)
{
    if (!late_completion.active || !late_completion.used) { return; }
    deliver_response(late_completion.used, late_completion.response_address,
                     late_completion.fence_id, late_completion.used_index,
                     boot_info.hhdm, HOST_FAULT_NONE);
    late_completion.active = false;
}

bool pci_config_read8(struct pci_device device, unsigned int offset, uint8_t *value)
{ (void)device; (void)offset; (void)value; return false; }
bool pci_config_read16(struct pci_device device, unsigned int offset, uint16_t *value)
{
    (void)device;
    if (offset != 4 || !value) { return false; }
    *value = host_pci_command; return true;
}
bool pci_config_read32(struct pci_device device, unsigned int offset, uint32_t *value)
{ (void)device; (void)offset; (void)value; return false; }
bool pci_config_write8(struct pci_device device, unsigned int offset, uint8_t value)
{ (void)device; (void)offset; (void)value; return false; }
bool pci_config_write16(struct pci_device device, unsigned int offset, uint16_t value)
{
    (void)device;
    if (offset != 4) { return false; }
    ++pci_write_count; host_pci_command = value; return true;
}
bool pci_config_write32(struct pci_device device, unsigned int offset, uint32_t value)
{ (void)device; (void)offset; (void)value; return false; }
bool pci_probe_bar_size(struct pci_device device, unsigned int index, struct pci_bar *bar)
{ (void)device; (void)index; (void)bar; return false; }
bool pci_map_bar(struct pci_device device, unsigned int index, const struct pci_bar *bar,
                 uint64_t offset, uint64_t length, uint64_t virtual_base,
                 struct pci_mapping *mapping)
{ (void)device; (void)index; (void)bar; (void)offset; (void)length; (void)virtual_base; (void)mapping; return false; }
bool pci_unmap_bar(struct pci_mapping *mapping) { (void)mapping; return false; }
uint64_t pci_bar_mapping_pages(void) { return 0; }
void pci_enumerate(pci_visit visit, void *context) { (void)visit; (void)context; }
uint64_t vmm_table_allocations(void) { return 0; }

int64_t display_register_device(const struct display_device_spec *device,
                                const struct display_backend_ops *ops, void *context,
                                uint64_t *device_handle)
{ (void)device; (void)ops; (void)context; if (device_handle) { *device_handle = 1; } return 0; }
int64_t display_register_output(uint64_t device_handle, const struct display_output_spec *output,
                               uint64_t *output_handle)
{ (void)device_handle; (void)output; if (output_handle) { *output_handle = OUTPUT_HANDLE; } return 0; }
int64_t display_backend_complete(const struct display_backend_completion *completion)
{
    if (!completion) { return -1; }
    last_completion = *completion; ++completions; return 0;
}
int64_t display_backend_output_changed(uint64_t output_handle, bool connected)
{ (void)output_handle; (void)connected; return 0; }
int64_t display_virtio_gpu_test_run(uint64_t output_handle) { (void)output_handle; return 0; }

static void begin_driver(void)
{
    virtio_gpu_driver_host_reset_model();
    virtio_gpu_driver_host_begin(&host_common, host_notify, 64, 64);
}

static int test_allocation_failure(uint64_t available, bool expect_ring,
                                   bool expect_command)
{
    uint64_t baseline = pmm_free_count();
    uint64_t held[HOST_PAGE_COUNT];
    uint32_t held_count = 0;
    while (pmm_free_count() > available) {
        if (held_count == HOST_PAGE_COUNT) { return __LINE__; }
        held[held_count] = pmm_alloc_page();
        if (!held[held_count]) { return __LINE__; }
        ++held_count;
    }
    if (pmm_free_count() != available) { return __LINE__; }
    begin_driver();
    if (virtio_gpu_driver_host_start()) { return __LINE__; }
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (!!snapshot.ring_physical != expect_ring ||
        !!snapshot.command_physical != expect_command || snapshot.response_physical) {
        return __LINE__;
    }
    if (virtio_gpu_driver_host_quiesce(0) != 0 || pmm_free_count() != available ||
        dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages()) { return __LINE__; }
    while (held_count) {
        --held_count;
        if (!pmm_free_page(held[held_count])) { return __LINE__; }
    }
    return pmm_free_count() == baseline ? 0 : __LINE__;
}

static int test_fragmented_allocation(void)
{
    uint64_t baseline = pmm_free_count();
    uint64_t held[HOST_PAGE_COUNT];
    uint32_t held_count = 0;
    while (pmm_free_count()) {
        if (held_count == HOST_PAGE_COUNT) { return __LINE__; }
        held[held_count] = pmm_alloc_page();
        if (!held[held_count]) { return __LINE__; }
        ++held_count;
    }
    for (uint32_t i = 0; i < held_count; i += 2) {
        if (!pmm_free_page(held[i])) { return __LINE__; }
        held[i] = 0;
    }
    uint64_t fragmented = pmm_free_count();
    if (fragmented < HOST_COMMAND_DMA_PAGES ||
        pmm_alloc_pages_below(HOST_COMMAND_DMA_PAGES, UINT64_MAX) != 0) {
        return __LINE__;
    }

    begin_driver();
    if (virtio_gpu_driver_host_start()) { return __LINE__; }
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (!snapshot.ring_physical || snapshot.command_physical ||
        snapshot.response_physical || snapshot.queue_published ||
        virtio_gpu_driver_host_quiesce(0) != 0 ||
        pmm_free_count() != fragmented || dma_live_pages() || dma_pinned_pages() ||
        dma_quarantined_pages()) { return __LINE__; }

    for (uint32_t i = 0; i < held_count; ++i) {
        if (held[i] && !pmm_free_page(held[i])) { return __LINE__; }
    }
    return pmm_free_count() == baseline ? 0 : __LINE__;
}

static int submit_one(uint64_t pages[4])
{
    for (uint32_t i = 0; i < 4; ++i) {
        pages[i] = pmm_alloc_page();
        if (!pages[i]) { return __LINE__; }
    }
    const struct display_submit_request request = {
        .session_handle = SESSION_HANDLE,
        .output_handle = OUTPUT_HANDLE,
        .buffer_handle = BUFFER_HANDLE,
        .mode_generation = 1,
        .sequence = 1,
        .width = 64,
        .height = 64,
        .stride = 256,
        .format = DISPLAY_FORMAT_XRGB8888,
        .byte_size = UINT64_C(64) * 64 * 4,
        .page_count = 4,
        .page_physical = pages
    };
    int64_t rc = virtio_gpu_driver_host_submit(&request);
    if (rc || completions != 1 || last_completion.status || !last_completion.active ||
        dma_live_pages() != 35 || dma_pinned_pages() != 35) { return __LINE__; }
    return 0;
}

static int test_normal_lifecycle(void)
{
    uint64_t baseline = pmm_free_count();
    uint64_t pages[4];
    begin_driver();
    if (!virtio_gpu_driver_host_start()) { return __LINE__; }
    int64_t submit_rc = submit_one(pages);
    if (submit_rc) { return __LINE__; }
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published) { return __LINE__; }
    if (virtio_gpu_driver_host_quiesce(SESSION_HANDLE) || host_pci_command != 0 ||
        snapshot.lifecycle == VGPU_LIFECYCLE_QUARANTINED) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published ||
        dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages() ||
        pmm_free_count() != baseline - 4) { return __LINE__; }
    for (uint32_t i = 0; i < 4; ++i) { if (!pmm_free_page(pages[i])) { return __LINE__; } }
    return pmm_free_count() == baseline ? 0 : __LINE__;
}

static int test_reset_timeout_quarantine(void)
{
    uint64_t baseline = pmm_free_count();
    uint64_t pages[4];
    begin_driver();
    if (!virtio_gpu_driver_host_start() || submit_one(pages)) { return __LINE__; }
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    reset_timeout = true;
    if (virtio_gpu_driver_host_quiesce(SESSION_HANDLE) != -DISPLAY_ERR_UNCERTAIN) {
        return __LINE__;
    }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_QUARANTINED || !snapshot.queue_published ||
        snapshot.ring_ownership != DMA_OWNERSHIP_QUARANTINED ||
        snapshot.command_ownership != DMA_OWNERSHIP_QUARANTINED ||
        snapshot.response_ownership != DMA_OWNERSHIP_QUARANTINED ||
        dma_live_pages() != 35 || dma_pinned_pages() != 35 ||
        dma_quarantined_pages() != 35 || (host_pci_command & UINT16_C(0x0004)) == 0 ||
        pmm_free_count() != baseline - 39) { return __LINE__; }
    uint64_t before_free = pmm_free_count();
    if (!pmm_free_page(snapshot.ring_physical) || pmm_free_count() != before_free) {
        return __LINE__;
    }
    return 0;
}

__declspec(dllexport) int virtio_gpu_driver_host_validate(void)
{
    boot_info.hhdm = (uint64_t)(uintptr_t)host_memory - PAGE_SIZE;
    boot_info.count = 1;
    boot_info.regions[0] = (struct memory_region){
        .base = PAGE_SIZE, .length = sizeof(host_memory), .type = MEMORY_USABLE
    };
    pmm_init();
    CHECK(test_allocation_failure(0, false, false) == 0);
    CHECK(test_allocation_failure(1, true, false) == 0);
    CHECK(test_allocation_failure(34, true, true) == 0);
    CHECK(test_fragmented_allocation() == 0);
    { int normal = test_normal_lifecycle(); if (normal) { return normal; } }
    CHECK(test_reset_timeout_quarantine() == 0);
    return 0;
}
