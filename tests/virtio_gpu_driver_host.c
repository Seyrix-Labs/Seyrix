#include <seyrix/boot.h>
#include <seyrix/dma.h>
#include <seyrix/display.h>
#include <seyrix/memory.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/process.h>
#include <seyrix/pmm.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/syscall.h>
#include <seyrix/time.h>
#include <seyrix/usercopy.h>
#include "virtio_gpu_driver_host.h"
#include <seyrix/vmm.h>

#define HOST_PAGE_COUNT 2304u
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
static uint32_t pci_write_count, host_commands;
#ifndef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
static uint32_t completions;
static struct display_backend_completion last_completion;
#endif
static bool reset_timeout;

enum host_fault {
    HOST_FAULT_NONE = 0,
    HOST_FAULT_HOLD_ATTACH,
    HOST_FAULT_BAD_FENCE_ATTACH,
    HOST_FAULT_BAD_ID_ATTACH,
    HOST_FAULT_DOUBLE_ATTACH,
    HOST_FAULT_PROCESS_EXIT
};
static enum host_fault fault;
static uint16_t fake_seen_available;
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
static bool host_process_cleanup_during_attach;
#endif
static struct {
    bool active, delivered;
    volatile struct vgpu_virtq_used *used;
    uint64_t response_address, fence_id;
    uint16_t used_index;
} late_completion;

#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
#define HOST_USER_BASE UINT64_C(0x400000)
#define HOST_USER_BYTES (64u * 1024u)
#define HOST_REQUEST_ADDRESS (HOST_USER_BASE + 0x200u)
#define HOST_SOURCE_ADDRESS (HOST_USER_BASE + 0x1000u)
static uint8_t host_user[HOST_USER_BYTES];
static struct process host_process = {
    .pid = UINT64_C(0x9f470004),
    .capabilities = PROCESS_CAP_DISPLAY
};

static bool host_user_range(uint64_t address, size_t length)
{
    return address >= HOST_USER_BASE && address - HOST_USER_BASE <= HOST_USER_BYTES &&
           length <= HOST_USER_BYTES - (size_t)(address - HOST_USER_BASE);
}

bool usercopy_from(void *destination, uint64_t source, size_t length)
{
    if (!destination || !host_user_range(source, length)) { return false; }
    memcpy(destination, host_user + (size_t)(source - HOST_USER_BASE), length);
    return true;
}

bool usercopy_to(uint64_t destination, const void *source, size_t length)
{
    if (!source || !host_user_range(destination, length)) { return false; }
    memcpy(host_user + (size_t)(destination - HOST_USER_BASE), source, length);
    return true;
}

uint64_t thread_current_id(void) { return 1; }
bool thread_wake(uint64_t id) { (void)id; return true; }
bool thread_wake_event(uint64_t id) { (void)id; return true; }
void arch_irq_enable(void) { }
void arch_syscall_block(void) { thread_yield(); }
#endif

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
        if (current_fault == HOST_FAULT_HOLD_ATTACH ||
            current_fault == HOST_FAULT_PROCESS_EXIT) {
            late_completion.active = true;
            late_completion.used = used;
            late_completion.response_address = second.addr;
            late_completion.fence_id = request->fence_id;
            late_completion.used_index = used->idx;
            late_completion.delivered = false;
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
            if (current_fault == HOST_FAULT_PROCESS_EXIT) {
                host_process.terminated = true;
                display_cleanup(host_process.pid);
                host_process_cleanup_during_attach = true;
            }
#endif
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
#ifndef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    completions = 0;
    memset(&last_completion, 0, sizeof(last_completion));
#endif
    reset_timeout = false;
    fault = HOST_FAULT_NONE;
    fake_seen_available = 0;
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    host_process_cleanup_during_attach = false;
#endif
    memset(&late_completion, 0, sizeof(late_completion));
    memset(&host_common, 0, sizeof(host_common));
    host_common.num_queues = 1;
    host_common.queue_select = VGPU_QUEUE_CONTROL;
    host_common.queue_size = VGPU_QUEUE_SIZE;
    host_common.device_status = VGPU_STATUS_DRIVER_OK;
    memset(host_notify, 0, sizeof(host_notify));
}

void virtio_gpu_driver_host_rearm(void)
{
    host_ticks = 0;
    pci_write_count = 0;
    host_commands = 0;
    reset_timeout = false;
    fault = HOST_FAULT_NONE;
    fake_seen_available = 0;
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    host_process_cleanup_during_attach = false;
#endif
    memset(&late_completion, 0, sizeof(late_completion));
    memset(&host_common, 0, sizeof(host_common));
    host_common.num_queues = 1;
    host_common.queue_select = VGPU_QUEUE_CONTROL;
    host_common.queue_size = VGPU_QUEUE_SIZE;
    host_common.device_status = VGPU_STATUS_DRIVER_OK;
    memset(host_notify, 0, sizeof(host_notify));
}

bool virtio_gpu_driver_host_deliver_late(void)
{
    if (!late_completion.active || !late_completion.used) { return false; }
    deliver_response(late_completion.used, late_completion.response_address,
                     late_completion.fence_id, late_completion.used_index,
                     boot_info.hhdm, HOST_FAULT_NONE);
    late_completion.active = false;
    late_completion.delivered = true;
    ++late_completion.used_index;
    return true;
}

bool virtio_gpu_driver_host_deliver_duplicate_late(void)
{
    if (!late_completion.delivered || !late_completion.used) { return false; }
    deliver_response(late_completion.used, late_completion.response_address,
                     late_completion.fence_id, late_completion.used_index,
                     boot_info.hhdm, HOST_FAULT_NONE);
    ++late_completion.used_index;
    return true;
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

#ifndef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
int64_t display_register_device(const struct display_device_spec *device,
                                const struct display_backend_ops *ops, void *context,
                                uint64_t *device_handle)
{ (void)device; (void)ops; (void)context; if (device_handle) { *device_handle = 1; } return 0; }
int64_t display_register_output(uint64_t device_handle, const struct display_output_spec *output,
                               uint64_t *output_handle)
{ (void)device_handle; (void)output; if (output_handle) { *output_handle = OUTPUT_HANDLE; } return 0; }
int64_t display_register_device_output(const struct display_device_spec *device,
                                      const struct display_backend_ops *ops, void *context,
                                      const struct display_output_spec *output,
                                      uint64_t *device_handle, uint64_t *output_handle)
{ (void)device; (void)ops; (void)context; (void)output;
  if (device_handle) { *device_handle = 1; }
  if (output_handle) { *output_handle = OUTPUT_HANDLE; }
  return 0; }
int64_t display_backend_complete(const struct display_backend_completion *completion)
{
    if (!completion) { return -1; }
    last_completion = *completion; ++completions; return 0;
}
int64_t display_backend_output_changed(uint64_t output_handle, bool connected)
{ (void)output_handle; (void)connected; return 0; }
int64_t display_virtio_gpu_test_run(uint64_t output_handle) { (void)output_handle; return 0; }
#endif

static void begin_driver(void)
{
    virtio_gpu_driver_host_reset_model();
    virtio_gpu_driver_host_begin(&host_common, host_notify, 64, 64);
}

#ifndef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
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
    uint32_t completions_before = completions;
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
    if (rc || completions != completions_before + 1 || last_completion.status || !last_completion.active ||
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
    if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published) { return __LINE__; }
    if (dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages()) { return __LINE__; }
    if (pmm_free_count() != baseline - 4) { return __LINE__; }
    for (uint32_t i = 0; i < 4; ++i) { if (!pmm_free_page(pages[i])) { return __LINE__; } }
    if (pmm_free_count() != baseline) { return __LINE__; }
    if (submit_one(pages)) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published ||
        dma_live_pages() != 35 || dma_pinned_pages() != 35) { return __LINE__; }
    if (virtio_gpu_driver_host_quiesce(SESSION_HANDLE) || host_pci_command != 0) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published) { return __LINE__; }
    if (dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages()) { return __LINE__; }
    if (pmm_free_count() != baseline - 4) { return __LINE__; }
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
    { int result = test_allocation_failure(0, false, false); if (result) { return result; } }
    { int result = test_allocation_failure(1, true, false); if (result) { return result; } }
    { int result = test_allocation_failure(34, true, true); if (result) { return result; } }
    CHECK(test_fragmented_allocation() == 0);
    { int normal = test_normal_lifecycle(); if (normal) { return normal; } }
    CHECK(test_reset_timeout_quarantine() == 0);
    return 0;
}
#else
static int64_t host_display_call(struct process *process, uint64_t operation,
                                 uint64_t primary, void *request, size_t size)
{
    if (!request || size > DISPLAY_MAX_STRUCT_BYTES ||
        !usercopy_to(HOST_REQUEST_ADDRESS, request, size)) {
        return -SEYRIX_ERR_FAULT;
    }
    struct syscall_frame frame = {.rdi = operation, .rsi = primary,
                                  .rdx = HOST_REQUEST_ADDRESS};
    int64_t rc = display_syscall(&frame, process);
    if (!rc && !usercopy_from(request, HOST_REQUEST_ADDRESS, size)) {
        return -SEYRIX_ERR_FAULT;
    }
    return rc;
}

static int host_display_start(uint64_t *output_handle, uint64_t *session_handle,
                              uint64_t *mode_generation, uint64_t *buffer_handle)
{
    struct display_enum_mode mode = {
        .header = {sizeof(mode), DISPLAY_ABI_VERSION, 0},
        .index = 0
    };
    CHECK(host_display_call(&host_process, DISPLAY_ENUM_MODES, *output_handle,
                            &mode, sizeof(mode)) == 0);
    CHECK(mode.handle && mode.mode_generation == 1 && mode.width == 64 && mode.height == 64);

    struct display_session_acquire acquire = {
        .header = {sizeof(acquire), DISPLAY_ABI_VERSION, 0},
        .mode_handle = mode.handle,
        .mode_generation = mode.mode_generation
    };
    CHECK(host_display_call(&host_process, DISPLAY_SESSION_ACQUIRE, *output_handle,
                            &acquire, sizeof(acquire)) == 0);
    CHECK(acquire.session_handle != 0);

    struct display_buffer_create create = {
        .header = {sizeof(create), DISPLAY_ABI_VERSION, 0},
        .width = 64,
        .height = 64,
        .stride = 64u * 4u,
        .format = DISPLAY_FORMAT_XRGB8888
    };
    CHECK(host_display_call(&host_process, DISPLAY_BUFFER_CREATE, acquire.session_handle,
                            &create, sizeof(create)) == 0);
    CHECK(create.buffer_handle != 0 && create.byte_size == UINT64_C(64) * 64 * 4);

    memset(host_user + (size_t)(HOST_SOURCE_ADDRESS - HOST_USER_BASE), 0x5a,
           (size_t)create.byte_size);
    struct display_buffer_copy copy = {
        .header = {sizeof(copy), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = create.buffer_handle,
        .source_address = HOST_SOURCE_ADDRESS,
        .byte_size = create.byte_size
    };
    CHECK(host_display_call(&host_process, DISPLAY_BUFFER_COPY, acquire.session_handle,
                            &copy, sizeof(copy)) == 0);

    *session_handle = acquire.session_handle;
    *mode_generation = mode.mode_generation;
    *buffer_handle = create.buffer_handle;
    return 0;
}

static int64_t atomic_dummy_validate(void *context, uint64_t output, uint64_t mode,
                                    const struct display_mode_spec *spec)
{ (void)context; (void)output; (void)mode; (void)spec; return 0; }
static int64_t atomic_dummy_prepare(void *context, uint64_t output, uint32_t width,
                                   uint32_t height, uint32_t stride, uint32_t format,
                                   uint64_t bytes)
{ (void)context; (void)output; (void)width; (void)height; (void)stride; (void)format; (void)bytes; return 0; }
static int64_t atomic_dummy_submit(void *context, const struct display_submit_request *request)
{ (void)context; (void)request; return 0; }
static int64_t atomic_dummy_quiesce(void *context, uint64_t session)
{ (void)context; (void)session; return 0; }

__declspec(dllexport) int virtio_gpu_display_host_registration_atomic_validate(void)
{
    boot_info.hhdm = (uint64_t)(uintptr_t)host_memory - PAGE_SIZE;
    boot_info.count = 1;
    boot_info.regions[0] = (struct memory_region){
        .base = PAGE_SIZE, .length = sizeof(host_memory), .type = MEMORY_USABLE
    };
    pmm_init();
    display_init();
    const struct display_backend_ops dummy_ops = {
        .validate_mode = atomic_dummy_validate,
        .prepare_buffer = atomic_dummy_prepare,
        .submit = atomic_dummy_submit,
        .quiesce_session = atomic_dummy_quiesce
    };
    struct display_device_spec dummy_device = {
        .stable_id = UINT64_C(0x44554d4d59000001),
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .backend_type = DISPLAY_BACKEND_VIRTIO_GPU,
        .name = "Atomic registration capacity fixture"
    };
    uint64_t dummy_handle = 0;
    if (display_register_device(&dummy_device, &dummy_ops, 0, &dummy_handle) || !dummy_handle) {
        return __LINE__;
    }
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
        struct display_output_spec output = {
            .stable_id = UINT64_C(0x44554d4d59000100) + i,
            .capabilities = DISPLAY_CAP_COPY_SUBMIT,
            .mode_count = 1,
            .modes = {{
                .width = 64, .height = 64, .stride = 256,
                .format = DISPLAY_FORMAT_XRGB8888,
                .refresh_num = 0, .refresh_den = 0
            }}
        };
        uint64_t output_handle = 0;
        if (display_register_output(dummy_handle, &output, &output_handle) || !output_handle) {
            return __LINE__;
        }
    }
    begin_driver();
    uint64_t output_handle = UINT64_C(0xdeadbeef);
    if (virtio_gpu_driver_host_register_display(&output_handle) ||
        output_handle != UINT64_C(0xdeadbeef)) { return __LINE__; }
    uint32_t devices = 0, outputs = 0;
    display_test_registration_counts(&devices, &outputs);
    if (devices != 1 || outputs != DISPLAY_MAX_OUTPUTS) { return __LINE__; }
    return 0;
}

__declspec(dllexport) int virtio_gpu_display_host_validate(uint32_t scenario)
{
    if (scenario > HOST_FAULT_PROCESS_EXIT) { return __LINE__; }
    boot_info.hhdm = (uint64_t)(uintptr_t)host_memory - PAGE_SIZE;
    boot_info.count = 1;
    boot_info.regions[0] = (struct memory_region){
        .base = PAGE_SIZE, .length = sizeof(host_memory), .type = MEMORY_USABLE
    };
    pmm_init();
    display_init();
    memset(host_user, 0, sizeof(host_user));
    host_process.terminated = false;
    uint64_t baseline = pmm_free_count();

    begin_driver();
    if (!virtio_gpu_driver_host_start()) { return __LINE__; }
    uint64_t output_handle = 0, session_handle = 0, mode_generation = 0, buffer_handle = 0;
    if (!virtio_gpu_driver_host_register_display(&output_handle) || !output_handle) {
        return __LINE__;
    }
    int start_rc = host_display_start(&output_handle, &session_handle,
                                      &mode_generation, &buffer_handle);
    if (start_rc) { return start_rc; }
    if (pmm_free_count() != baseline - 39 || dma_live_pages() != 35 ||
        dma_pinned_pages() != 35 || dma_quarantined_pages()) { return __LINE__; }

    fault = (enum host_fault)scenario;
    struct display_present present = {
        .header = {sizeof(present), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = buffer_handle,
        .mode_generation = mode_generation,
        .sync_policy = DISPLAY_SYNC_IMMEDIATE
    };
    int64_t present_rc = host_display_call(&host_process, DISPLAY_PRESENT, session_handle,
                                           &present, sizeof(present));
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (scenario == HOST_FAULT_NONE) {
        if (present_rc || snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE ||
            dma_live_pages() != 35 || dma_pinned_pages() != 35 ||
            dma_quarantined_pages() || pmm_free_count() != baseline - 39) {
            return __LINE__;
        }
        host_process.terminated = true;
        display_cleanup(host_process.pid);
        if (!display_reap(host_process.pid)) { return __LINE__; }
        virtio_gpu_driver_host_snapshot(&snapshot);
        if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published ||
            dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages() ||
            pmm_free_count() != baseline) { return __LINE__; }

        host_process.terminated = false;
        uint64_t second_session = 0, second_generation = 0, second_buffer = 0;
        start_rc = host_display_start(&output_handle, &second_session,
                                      &second_generation, &second_buffer);
        if (start_rc) { return start_rc; }
        present = (struct display_present){
            .header = {sizeof(present), DISPLAY_ABI_VERSION, 0},
            .buffer_handle = second_buffer,
            .mode_generation = second_generation,
            .sync_policy = DISPLAY_SYNC_IMMEDIATE
        };
        if (host_display_call(&host_process, DISPLAY_PRESENT, second_session,
                              &present, sizeof(present)) ||
            pmm_free_count() != baseline - 39 || dma_live_pages() != 35 ||
            dma_pinned_pages() != 35 || dma_quarantined_pages()) { return __LINE__; }
        host_process.terminated = true;
        display_cleanup(host_process.pid);
        if (!display_reap(host_process.pid)) { return __LINE__; }
        virtio_gpu_driver_host_snapshot(&snapshot);
        if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published ||
            dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages() ||
            pmm_free_count() != baseline) { return __LINE__; }
        return 0;
    }

    if (present_rc != -DISPLAY_ERR_UNCERTAIN ||
        snapshot.lifecycle != VGPU_LIFECYCLE_FAILED || snapshot.backing_count != 4 ||
        snapshot.backing_ownership != DMA_OWNERSHIP_QUARANTINED ||
        dma_live_pages() != 35 || dma_pinned_pages() != 39 ||
        dma_quarantined_pages() != 4 || pmm_free_count() != baseline - 39) {
        return __LINE__;
    }
    struct display_backend_completion duplicate = {
        .session_handle = session_handle,
        .buffer_handle = buffer_handle,
        .mode_generation = mode_generation,
        .sequence = 1,
        .status = -DISPLAY_ERR_UNCERTAIN,
        .active = false,
        .safe_to_reuse = true
    };
    uint64_t free_before_duplicate = pmm_free_count();
    if (display_backend_complete(&duplicate) != -DISPLAY_ERR_STALE ||
        pmm_free_count() != free_before_duplicate || dma_live_pages() != 35 ||
        dma_pinned_pages() != 39 || dma_quarantined_pages() != 4) {
        return __LINE__;
    }
    if (scenario == HOST_FAULT_PROCESS_EXIT && !host_process_cleanup_during_attach) {
        return __LINE__;
    }
    if (scenario == HOST_FAULT_HOLD_ATTACH || scenario == HOST_FAULT_PROCESS_EXIT) {
        uint32_t commands_before_late = host_commands;
        uint64_t free_before_late = pmm_free_count();
        if (!virtio_gpu_driver_host_deliver_late() || host_commands != commands_before_late ||
            pmm_free_count() != free_before_late) { return __LINE__; }
    }

    host_process.terminated = true;
    display_cleanup(host_process.pid);
    reset_timeout = true;
    if (display_reap(host_process.pid)) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_QUARANTINED || !snapshot.queue_published ||
        snapshot.ring_ownership != DMA_OWNERSHIP_QUARANTINED ||
        snapshot.command_ownership != DMA_OWNERSHIP_QUARANTINED ||
        snapshot.response_ownership != DMA_OWNERSHIP_QUARANTINED ||
        snapshot.backing_ownership != DMA_OWNERSHIP_QUARANTINED ||
        (host_pci_command & UINT16_C(0x0004)) == 0 ||
        dma_live_pages() != 35 || dma_pinned_pages() != 39 ||
        dma_quarantined_pages() != 39 || pmm_free_count() != baseline - 39) {
        return __LINE__;
    }
    uint64_t free_before_attempt = pmm_free_count();
    if (!pmm_free_page(snapshot.ring_physical) ||
        !pmm_free_page(snapshot.backing_first_physical) ||
        pmm_free_count() != free_before_attempt) { return __LINE__; }
    if ((scenario == HOST_FAULT_HOLD_ATTACH || scenario == HOST_FAULT_PROCESS_EXIT)) {
        uint32_t commands_before_duplicate = host_commands;
        if (!virtio_gpu_driver_host_deliver_duplicate_late() ||
            host_commands != commands_before_duplicate ||
            pmm_free_count() != free_before_attempt || dma_live_pages() != 35 ||
            dma_pinned_pages() != 39 || dma_quarantined_pages() != 39) {
            return __LINE__;
        }
    }
    return 0;
}
#endif
