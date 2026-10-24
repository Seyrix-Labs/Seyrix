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
#include <seyrix/virtio_gpu_auth.h>
#include "virtio_gpu_driver_host.h"
#include <seyrix/vmm.h>

#define HOST_PAGE_COUNT 2304u
#define SESSION_HANDLE UINT64_C(0x5345535300000001)
#define OUTPUT_HANDLE UINT64_C(0x5647505500000001)
#define BUFFER_HANDLE UINT64_C(0x4255464600000001)
#define HOST_COMMAND_DMA_PAGES 33u
#define HOST_TRACE_CAPACITY 256u
#define CHECK(expression) do { if (!(expression)) { return __LINE__; } } while (0)

struct boot_info boot_info;
static _Alignas(PAGE_SIZE) uint8_t host_memory[HOST_PAGE_COUNT * PAGE_SIZE];
static struct vgpu_common_cfg host_common;
static _Alignas(PAGE_SIZE) uint8_t host_notify[PAGE_SIZE];
static _Atomic uint64_t host_ticks;
static uint64_t host_serial_arrival_tick = UINT64_MAX;
static bool host_serial_input_consumed = true;
static uint16_t host_pci_command;
static uint32_t pci_write_count, host_commands;
static struct virtio_gpu_driver_host_trace host_trace[HOST_TRACE_CAPACITY];
static uint32_t host_trace_count, host_queue_serial_violations;
static struct virtio_gpu_driver_host_fault_plan_entry
    host_fault_plan[VGPU_HOST_FAULT_PLAN_CAPACITY];
static uint32_t host_fault_plan_count;
static uint32_t host_fault_plan_matches[VGPU_HOST_FAULT_PLAN_CAPACITY];
static bool host_fault_plan_triggered[VGPU_HOST_FAULT_PLAN_CAPACITY];
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
static _Atomic bool two_output_overlap_enabled;
static _Atomic bool two_output_first_step;
static _Atomic bool two_output_waiter_observed;
static _Atomic uint32_t two_output_waiter_yields;
static uint64_t two_output_handles[2], two_output_sessions[2];
static uint64_t two_output_generations[2], two_output_buffers[2];
static uint64_t two_output_extra_buffers[2];
static struct display_present two_output_presents[2];
static int64_t two_output_present_results[2];
static uint64_t two_output_baseline;
#endif
#ifndef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
static uint32_t completions;
static struct display_backend_completion last_completion;
#endif
static bool reset_timeout;

void virtio_gpu_driver_host_serial_schedule(uint64_t tick)
{
    host_serial_arrival_tick = tick;
    host_serial_input_consumed = false;
}

void virtio_gpu_driver_host_serial_clear(void)
{
    host_serial_arrival_tick = UINT64_MAX;
    host_serial_input_consumed = true;
}

enum host_fault {
    HOST_FAULT_NONE = 0,
    HOST_FAULT_HOLD_ATTACH,
    HOST_FAULT_BAD_FENCE_ATTACH,
    HOST_FAULT_BAD_ID_ATTACH,
    HOST_FAULT_DOUBLE_ATTACH,
    HOST_FAULT_PROCESS_EXIT,
    HOST_FAULT_INVALID_RESOURCE_ID,
    HOST_FAULT_BAD_RESPONSE_TYPE,
    HOST_FAULT_BAD_RESPONSE_LENGTH,
    HOST_FAULT_MALFORMED_RESPONSE_HEADER,
    HOST_FAULT_RESOURCE_EXHAUSTION,
    HOST_FAULT_QUEUE_CORRUPTION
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
    uint32_t request_type;
} late_completion;

static enum virtio_gpu_driver_host_fault_kind host_take_planned_fault(uint32_t command_type)
{
    for (uint32_t i = 0; i < host_fault_plan_count; ++i) {
        if (host_fault_plan[i].kind == VGPU_HOST_FAULT_NONE ||
            host_fault_plan[i].command_type != command_type) { continue; }
        if (++host_fault_plan_matches[i] == host_fault_plan[i].occurrence) {
            enum virtio_gpu_driver_host_fault_kind kind = host_fault_plan[i].kind;
            host_fault_plan[i].kind = VGPU_HOST_FAULT_NONE;
            host_fault_plan_triggered[i] = true;
            return kind;
        }
    }
    return VGPU_HOST_FAULT_NONE;
}

static void *physical_pointer(uint64_t hhdm, uint64_t physical);

static void host_trace_request(const struct vgpu_ctrl_hdr *request,
                              uint16_t available_index, uint16_t used_index)
{
    if (host_trace_count == HOST_TRACE_CAPACITY) { return; }
    struct virtio_gpu_driver_host_trace *entry = &host_trace[host_trace_count++];
    *entry = (struct virtio_gpu_driver_host_trace){
        .type = request->type,
        .output_index = UINT32_MAX,
        .available_index = available_index,
        .used_index = used_index,
        .fence_id = request->fence_id
    };
    switch (request->type) {
    case VGPU_CMD_RESOURCE_CREATE_2D: {
        const struct vgpu_resource_create_2d *create =
            (const struct vgpu_resource_create_2d *)request;
        uint32_t output_index = 0;
        entry->resource_id = create->resource_id;
        entry->format = create->format;
        entry->width = create->width;
        entry->height = create->height;
        for (uint32_t i = 0; i + 1u < host_trace_count; ++i) {
            if (host_trace[i].type == VGPU_CMD_RESOURCE_CREATE_2D) { ++output_index; }
        }
        entry->output_index = output_index;
        break;
    }
    case VGPU_CMD_RESOURCE_UNREF:
        entry->resource_id = ((const struct vgpu_resource_unref *)request)->resource_id;
        break;
    case VGPU_CMD_SET_SCANOUT: {
        const struct vgpu_set_scanout *scanout = (const struct vgpu_set_scanout *)request;
        entry->scanout_id = scanout->scanout_id;
        entry->resource_id = scanout->resource_id;
        entry->rect_x = scanout->rect.x;
        entry->rect_y = scanout->rect.y;
        entry->rect_width = scanout->rect.width;
        entry->rect_height = scanout->rect.height;
        entry->output_index = scanout->scanout_id;
        break;
    }
    case VGPU_CMD_GET_EDID:
        entry->scanout_id = ((const struct vgpu_get_edid *)request)->scanout;
        break;
    case VGPU_CMD_RESOURCE_FLUSH: {
        const struct vgpu_resource_flush *flush =
            (const struct vgpu_resource_flush *)request;
        entry->resource_id = flush->resource_id;
        entry->rect_x = flush->rect.x;
        entry->rect_y = flush->rect.y;
        entry->rect_width = flush->rect.width;
        entry->rect_height = flush->rect.height;
        break;
    }
    case VGPU_CMD_TRANSFER_TO_HOST_2D: {
        const struct vgpu_transfer_to_host_2d *transfer =
            (const struct vgpu_transfer_to_host_2d *)request;
        entry->resource_id = transfer->resource_id;
        entry->rect_x = transfer->rect.x;
        entry->rect_y = transfer->rect.y;
        entry->rect_width = transfer->rect.width;
        entry->rect_height = transfer->rect.height;
        entry->offset = transfer->offset;
        break;
    }
    case VGPU_CMD_RESOURCE_ATTACH_BACKING: {
        const struct vgpu_resource_attach_backing *attach =
            (const struct vgpu_resource_attach_backing *)request;
        entry->resource_id = attach->resource_id;
        entry->nr_entries = attach->nr_entries;
        break;
    }
    case VGPU_CMD_RESOURCE_DETACH_BACKING:
        entry->resource_id = ((const struct vgpu_resource_detach_backing *)request)->resource_id;
        break;
    default:
        break;
    }
    if (entry->output_index == UINT32_MAX && entry->resource_id) {
        for (uint32_t i = 0; i + 1u < host_trace_count; ++i) {
            if (host_trace[i].type == VGPU_CMD_RESOURCE_CREATE_2D &&
                host_trace[i].resource_id == entry->resource_id) {
                entry->output_index = host_trace[i].output_index;
                break;
            }
        }
    }
}

static void host_trace_completion(volatile struct vgpu_virtq_used *used,
                                  uint16_t old_used_index,
                                  uint64_t response_address, uint64_t hhdm)
{
    if (!host_trace_count || !used) { return; }
    struct virtio_gpu_driver_host_trace *entry = &host_trace[host_trace_count - 1];
    entry->completed = (uint16_t)(used->idx - old_used_index) == 1;
    const struct vgpu_ctrl_hdr *response =
        (const struct vgpu_ctrl_hdr *)physical_pointer(hhdm, response_address);
    entry->fence_matched = entry->completed && response &&
        (response->flags & VGPU_FLAG_FENCE) && response->fence_id == entry->fence_id;
}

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

bool arch_serial_try_read(uint8_t *value)
{
    if (!value || host_serial_input_consumed ||
        kernel_ticks() < host_serial_arrival_tick) { return false; }
    host_serial_input_consumed = true;
    *value = UINT8_C(0x5a);
    return true;
}

irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state flags) { (void)flags; }
void log_text(const char *text) { (void)text; }
void log_hex(const char *text, uint64_t value) { (void)text; (void)value; }
_Noreturn void kernel_panic(const char *reason) { (void)reason; __builtin_trap(); }
void thread_yield(void)
{
    atomic_fetch_add_explicit(&host_ticks, 1, memory_order_relaxed);
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    if (atomic_load_explicit(&two_output_overlap_enabled, memory_order_relaxed) &&
        atomic_load_explicit(&two_output_first_step, memory_order_relaxed)) {
        atomic_fetch_add_explicit(&two_output_waiter_yields, 1, memory_order_relaxed);
    }
#endif
}
uint64_t kernel_ticks(void) { return atomic_load_explicit(&host_ticks, memory_order_relaxed); }
uint64_t timer_period_ns(void) { return UINT64_C(10000000); }
uint64_t kernel_time_ns(void) { return kernel_ticks() * timer_period_ns(); }

static void *physical_pointer(uint64_t hhdm, uint64_t physical)
{
    if (physical > UINT64_MAX - hhdm) { return 0; }
    return (void *)(uintptr_t)(hhdm + physical);
}

static void deliver_response(volatile struct vgpu_virtq_used *used,
                             uint64_t response_address, uint64_t fence_id,
                             uint16_t used_index, uint64_t hhdm,
                             enum host_fault current_fault, uint32_t request_type)
{
    struct vgpu_ctrl_hdr *response = physical_pointer(hhdm, response_address);
    if (!response) { return; }
    memset(response, 0, sizeof(*response));
    response->type = VGPU_RESP_OK_NODATA;
    if (current_fault == HOST_FAULT_INVALID_RESOURCE_ID) {
        response->type = VGPU_RESP_ERR_INVALID_RESOURCE_ID;
    } else if (current_fault == HOST_FAULT_RESOURCE_EXHAUSTION) {
        response->type = VGPU_RESP_ERR_OUT_OF_MEMORY;
    } else if (current_fault == HOST_FAULT_BAD_RESPONSE_TYPE) {
        response->type = VGPU_RESP_OK_EDID;
    }
    response->flags = current_fault == HOST_FAULT_MALFORMED_RESPONSE_HEADER ? 0 : VGPU_FLAG_FENCE;
    response->fence_id = current_fault == HOST_FAULT_BAD_FENCE_ATTACH ? fence_id - 1 : fence_id;
    uint32_t id = current_fault == HOST_FAULT_BAD_ID_ATTACH ? 1u : 0u;
    uint32_t length = current_fault == HOST_FAULT_BAD_RESPONSE_LENGTH ?
        (uint32_t)sizeof(*response) - 1u : (uint32_t)sizeof(*response);
    used->ring[used_index % VGPU_QUEUE_SIZE] = (struct vgpu_virtq_used_elem){id, length};
    (void)request_type;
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
    uint16_t available_delta = (uint16_t)(available->idx - fake_seen_available);
    uint16_t outstanding = (uint16_t)(available->idx - used->idx);
    if (available_delta != 1 || outstanding != 1) { ++host_queue_serial_violations; }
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
    uint16_t used_before = used->idx;
    host_trace_request(request, available->idx, used_before);
    enum virtio_gpu_driver_host_fault_kind planned_fault =
        host_take_planned_fault(request->type);
    if (request->type == VGPU_CMD_GET_DISPLAY_INFO) {
        struct vgpu_resp_display_info *response = physical_pointer(hhdm, second.addr);
        if (!response) { return; }
        memset(response, 0, sizeof(*response));
        response->hdr.type = VGPU_RESP_OK_DISPLAY_INFO;
        response->hdr.flags = VGPU_FLAG_FENCE;
        response->hdr.fence_id = request->fence_id;
        response->scanouts[0] = (struct vgpu_display_one){
            .rect = {.width = 64, .height = 64}, .enabled = 1
        };
        response->scanouts[1] = (struct vgpu_display_one){
            .rect = {.width = 80, .height = 48}, .enabled = 1
        };
        used->ring[used_before % VGPU_QUEUE_SIZE] =
            (struct vgpu_virtq_used_elem){0, sizeof(*response)};
        used->idx = (uint16_t)(used_before + 1);
        host_trace_completion(used, used_before, second.addr, hhdm);
        return;
    }
    if (request->type == VGPU_CMD_GET_EDID) {
        const struct vgpu_get_edid *get_edid = (const struct vgpu_get_edid *)request;
        struct vgpu_resp_edid *response = physical_pointer(hhdm, second.addr);
        if (!response) { return; }
        memset(response, 0, sizeof(*response));
        response->hdr.type = VGPU_RESP_OK_EDID;
        response->hdr.flags = VGPU_FLAG_FENCE;
        response->hdr.fence_id = request->fence_id;
        response->size = 128;
        response->edid[0] = 0x00;
        memset(&response->edid[1], 0xff, 6);
        response->edid[7] = 0x00;
        response->edid[127] = 6;
        uint32_t response_length = sizeof(*response);
        if (get_edid->scanout == 1 && host_trace_count == 3) { response_length -= 1; }
        used->ring[used_before % VGPU_QUEUE_SIZE] =
            (struct vgpu_virtq_used_elem){0, response_length};
        used->idx = (uint16_t)(used_before + 1);
        host_trace_completion(used, used_before, second.addr, hhdm);
        return;
    }
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    if (atomic_load_explicit(&two_output_overlap_enabled, memory_order_relaxed) &&
        !atomic_exchange_explicit(&two_output_first_step, true, memory_order_acq_rel)) {
        for (uint32_t spin = 0; spin < UINT32_C(50000000); ++spin) {
            if (atomic_load_explicit(&two_output_waiter_yields, memory_order_acquire)) {
                atomic_store_explicit(&two_output_waiter_observed, true, memory_order_release);
                break;
            }
            __asm__ volatile ("pause");
        }
    }
#endif
    if (fault == HOST_FAULT_QUEUE_CORRUPTION ||
        planned_fault == VGPU_HOST_FAULT_QUEUE_CORRUPTION) {
        fault = HOST_FAULT_NONE;
        used->idx = (uint16_t)(used->idx + VGPU_QUEUE_SIZE + 1u);
        return;
    }
    if (planned_fault == VGPU_HOST_FAULT_TIMEOUT) {
        late_completion.active = true;
        late_completion.used = used;
        late_completion.response_address = second.addr;
        late_completion.fence_id = request->fence_id;
        late_completion.used_index = used->idx;
        late_completion.request_type = request->type;
        late_completion.delivered = false;
        return;
    }
    if (planned_fault != VGPU_HOST_FAULT_NONE) {
        enum host_fault response_fault = HOST_FAULT_NONE;
        switch (planned_fault) {
        case VGPU_HOST_FAULT_DEVICE_ERROR:
            response_fault = HOST_FAULT_INVALID_RESOURCE_ID;
            break;
        case VGPU_HOST_FAULT_BAD_FENCE:
            response_fault = HOST_FAULT_BAD_FENCE_ATTACH;
            break;
        case VGPU_HOST_FAULT_BAD_USED_ID:
            response_fault = HOST_FAULT_BAD_ID_ATTACH;
            break;
        case VGPU_HOST_FAULT_DOUBLE_USED:
            response_fault = HOST_FAULT_DOUBLE_ATTACH;
            break;
        case VGPU_HOST_FAULT_BAD_USED_LENGTH:
            response_fault = HOST_FAULT_BAD_RESPONSE_LENGTH;
            break;
        case VGPU_HOST_FAULT_BAD_RESPONSE_TYPE:
            response_fault = HOST_FAULT_BAD_RESPONSE_TYPE;
            break;
        case VGPU_HOST_FAULT_MALFORMED_RESPONSE_HEADER:
            response_fault = HOST_FAULT_MALFORMED_RESPONSE_HEADER;
            break;
        default:
            break;
        }
        deliver_response(used, second.addr, request->fence_id, used->idx, hhdm,
                         response_fault, request->type);
        host_trace_completion(used, used_before, second.addr, hhdm);
        return;
    }
    bool attach_fault = request->type == VGPU_CMD_RESOURCE_ATTACH_BACKING &&
        fault >= HOST_FAULT_HOLD_ATTACH && fault <= HOST_FAULT_PROCESS_EXIT;
    bool resource_fault =
        (request->type == VGPU_CMD_TRANSFER_TO_HOST_2D && fault == HOST_FAULT_INVALID_RESOURCE_ID) ||
        (request->type == VGPU_CMD_RESOURCE_CREATE_2D && fault == HOST_FAULT_RESOURCE_EXHAUSTION) ||
        (request->type == VGPU_CMD_RESOURCE_ATTACH_BACKING &&
         (fault == HOST_FAULT_BAD_RESPONSE_TYPE || fault == HOST_FAULT_BAD_RESPONSE_LENGTH ||
          fault == HOST_FAULT_MALFORMED_RESPONSE_HEADER));
    if (attach_fault || resource_fault) {
        enum host_fault current_fault = fault;
        fault = HOST_FAULT_NONE;
        if (current_fault == HOST_FAULT_HOLD_ATTACH ||
            current_fault == HOST_FAULT_PROCESS_EXIT) {
            late_completion.active = true;
            late_completion.used = used;
            late_completion.response_address = second.addr;
            late_completion.fence_id = request->fence_id;
            late_completion.used_index = used->idx;
            late_completion.request_type = request->type;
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
                         current_fault, request->type);
        host_trace_completion(used, used_before, second.addr, hhdm);
        return;
    }
    deliver_response(used, second.addr, request->fence_id, used->idx, hhdm,
                     HOST_FAULT_NONE, request->type);
    host_trace_completion(used, used_before, second.addr, hhdm);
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
    host_trace_count = 0;
    host_queue_serial_violations = 0;
    memset(host_trace, 0, sizeof(host_trace));
#ifndef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    completions = 0;
    memset(&last_completion, 0, sizeof(last_completion));
#endif
    reset_timeout = false;
    fault = HOST_FAULT_NONE;
    virtio_gpu_driver_host_clear_fault_plan();
    fake_seen_available = 0;
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    host_process_cleanup_during_attach = false;
    atomic_store_explicit(&two_output_overlap_enabled, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_first_step, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_waiter_observed, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_waiter_yields, 0, memory_order_relaxed);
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
    host_trace_count = 0;
    host_queue_serial_violations = 0;
    memset(host_trace, 0, sizeof(host_trace));
    reset_timeout = false;
    fault = HOST_FAULT_NONE;
    virtio_gpu_driver_host_clear_fault_plan();
    fake_seen_available = 0;
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
    host_process_cleanup_during_attach = false;
    atomic_store_explicit(&two_output_overlap_enabled, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_first_step, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_waiter_observed, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_waiter_yields, 0, memory_order_relaxed);
#endif
    memset(&late_completion, 0, sizeof(late_completion));
    memset(&host_common, 0, sizeof(host_common));
    host_common.num_queues = 1;
    host_common.queue_select = VGPU_QUEUE_CONTROL;
    host_common.queue_size = VGPU_QUEUE_SIZE;
    host_common.device_status = VGPU_STATUS_DRIVER_OK;
    memset(host_notify, 0, sizeof(host_notify));
}

void virtio_gpu_driver_host_clear_fault_plan(void)
{
    memset(host_fault_plan, 0, sizeof(host_fault_plan));
    memset(host_fault_plan_matches, 0, sizeof(host_fault_plan_matches));
    memset(host_fault_plan_triggered, 0, sizeof(host_fault_plan_triggered));
    host_fault_plan_count = 0;
}

bool virtio_gpu_driver_host_add_fault_plan(
    const struct virtio_gpu_driver_host_fault_plan_entry *entry)
{
    if (!entry || !entry->command_type || entry->kind <= VGPU_HOST_FAULT_NONE ||
        entry->kind > VGPU_HOST_FAULT_QUEUE_CORRUPTION || !entry->occurrence ||
        host_fault_plan_count >= VGPU_HOST_FAULT_PLAN_CAPACITY) { return false; }
    host_fault_plan[host_fault_plan_count] = *entry;
    host_fault_plan_matches[host_fault_plan_count] = 0;
    ++host_fault_plan_count;
    return true;
}

uint32_t virtio_gpu_driver_host_trace_count(void)
{
    return host_trace_count;
}

bool virtio_gpu_driver_host_trace_get(uint32_t index,
                                      struct virtio_gpu_driver_host_trace *trace)
{
    if (!trace || index >= host_trace_count) { return false; }
    *trace = host_trace[index];
    return true;
}

static int host_two_output_validate_success_trace(void)
{
    static const uint32_t expected_types[16] = {
        VGPU_CMD_RESOURCE_CREATE_2D, VGPU_CMD_RESOURCE_ATTACH_BACKING,
        VGPU_CMD_TRANSFER_TO_HOST_2D, VGPU_CMD_SET_SCANOUT, VGPU_CMD_RESOURCE_FLUSH,
        VGPU_CMD_RESOURCE_CREATE_2D, VGPU_CMD_RESOURCE_ATTACH_BACKING,
        VGPU_CMD_TRANSFER_TO_HOST_2D, VGPU_CMD_SET_SCANOUT, VGPU_CMD_RESOURCE_FLUSH,
        VGPU_CMD_SET_SCANOUT, VGPU_CMD_SET_SCANOUT,
        VGPU_CMD_RESOURCE_DETACH_BACKING, VGPU_CMD_RESOURCE_DETACH_BACKING,
        VGPU_CMD_RESOURCE_UNREF, VGPU_CMD_RESOURCE_UNREF
    };
    uint32_t resource_ids[2] = {0};
    CHECK(host_trace_count == 16 && host_queue_serial_violations == 0);
    for (uint32_t i = 0; i < 16; ++i) {
        const struct virtio_gpu_driver_host_trace *entry = &host_trace[i];
        CHECK(entry->type == expected_types[i] && entry->completed && entry->fence_matched &&
              entry->available_index == (uint16_t)(i + 1u) &&
              entry->used_index == (uint16_t)i && entry->fence_id == i + 1u);
        if (i == 0 || i == 5) {
            uint32_t output = i == 0 ? 0u : 1u;
            CHECK(entry->output_index == output && entry->resource_id &&
                  entry->format == VGPU_FORMAT_B8G8R8X8_UNORM &&
                  entry->width == 64 && entry->height == 64);
            resource_ids[output] = entry->resource_id;
        } else if (i == 1 || i == 6) {
            uint32_t output = i == 1 ? 0u : 1u;
            CHECK(entry->output_index == output && entry->resource_id == resource_ids[output] &&
                  entry->nr_entries == 4);
        } else if (i == 2 || i == 7) {
            uint32_t output = i == 2 ? 0u : 1u;
            CHECK(entry->output_index == output && entry->resource_id == resource_ids[output] &&
                  entry->offset == 0 && entry->rect_x == 0 && entry->rect_y == 0 &&
                  entry->rect_width == 64 && entry->rect_height == 64);
        } else if (i == 3 || i == 8) {
            uint32_t output = i == 3 ? 0u : 1u;
            CHECK(entry->output_index == output && entry->scanout_id == output &&
                  entry->resource_id == resource_ids[output] && entry->rect_x == 0 &&
                  entry->rect_y == 0 && entry->rect_width == 64 && entry->rect_height == 64);
        } else if (i == 4 || i == 9) {
            uint32_t output = i == 4 ? 0u : 1u;
            CHECK(entry->output_index == output && entry->resource_id == resource_ids[output] &&
                  entry->rect_x == 0 && entry->rect_y == 0 &&
                  entry->rect_width == 64 && entry->rect_height == 64);
        } else if (i == 10 || i == 11) {
            uint32_t output = i - 10u;
            CHECK(entry->output_index == output && entry->scanout_id == output &&
                  entry->resource_id == 0 && !entry->rect_x && !entry->rect_y &&
                  !entry->rect_width && !entry->rect_height);
        } else {
            uint32_t output = i == 12 || i == 14 ? 0u : 1u;
            CHECK(entry->output_index == output && entry->resource_id == resource_ids[output]);
        }
    }
    CHECK(resource_ids[0] != resource_ids[1]);
    return 0;
}

__declspec(dllexport) int virtio_gpu_driver_host_two_output_execution_validate(
    uint32_t command0, uint32_t fault0, uint32_t occurrence0,
    uint32_t command1, uint32_t fault1, uint32_t occurrence1,
    uint32_t authorization_flags, uint32_t age_ms, uint32_t reset_timeout_enabled)
{
    boot_info.hhdm = (uint64_t)(uintptr_t)host_memory - PAGE_SIZE;
    boot_info.count = 1;
    boot_info.regions[0] = (struct memory_region){
        .base = PAGE_SIZE, .length = sizeof(host_memory), .type = MEMORY_USABLE
    };
    pmm_init();
    uint64_t free_before_start = pmm_free_count();
    virtio_gpu_driver_host_reset_model();
    virtio_gpu_driver_host_begin_two(&host_common, host_notify, 64, 64, 64, 64);
    CHECK(virtio_gpu_driver_host_start());
    uint64_t free_baseline = pmm_free_count();

    if (command0) {
        struct virtio_gpu_driver_host_fault_plan_entry entry = {
            .command_type = command0,
            .kind = (enum virtio_gpu_driver_host_fault_kind)fault0,
            .occurrence = occurrence0
        };
        CHECK(virtio_gpu_driver_host_add_fault_plan(&entry));
    }
    if (command1) {
        struct virtio_gpu_driver_host_fault_plan_entry entry = {
            .command_type = command1,
            .kind = (enum virtio_gpu_driver_host_fault_kind)fault1,
            .occurrence = occurrence1
        };
        CHECK(virtio_gpu_driver_host_add_fault_plan(&entry));
    }
    reset_timeout = reset_timeout_enabled != 0;
    CHECK(virtio_gpu_driver_host_two_output_authorize_fixture(authorization_flags, age_ms) == 0);
    int execute_result = virtio_gpu_driver_host_two_output_execute_fixture();
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    bool planned_failure = command0 || command1;
    bool start_ack_rejected = !(authorization_flags & 8u) ||
        (authorization_flags & (16u | 32u | 64u | 128u | 256u | 512u)) != 0;
    bool rejected_before_mutation = !(authorization_flags & 1u) ||
        !(authorization_flags & 2u) || start_ack_rejected ||
        age_ms > VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS;
    bool start_ack_rejected_after_valid_preflight = (authorization_flags & 3u) == 3u &&
        start_ack_rejected && age_ms <= VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS;
    if (planned_failure && !rejected_before_mutation) {
        uint32_t plan_index = 0;
        if (command0) { CHECK(host_fault_plan_triggered[plan_index++]); }
        if (command1) { CHECK(host_fault_plan_triggered[plan_index]); }
    }
    if (execute_result == 0) {
        CHECK(!planned_failure && authorization_flags == 15u &&
              age_ms <= VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS);
        CHECK(host_two_output_validate_success_trace() == 0);
        CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_ACTIVE && snapshot.queue_published &&
              snapshot.resource_count == 0);
        CHECK(!snapshot.output_resource_count[0] && !snapshot.output_resource_count[1] &&
              !snapshot.output_backing_count[0] && !snapshot.output_backing_count[1] &&
              !snapshot.output_resource_bytes[0] && !snapshot.output_resource_bytes[1] &&
              !snapshot.output_active_resource_id[0] && !snapshot.output_active_resource_id[1] &&
              !snapshot.output_failed[0] && !snapshot.output_failed[1]);
        CHECK(dma_live_pages() == 35 && dma_pinned_pages() == 35 && !dma_quarantined_pages());
        CHECK(pmm_free_count() == free_baseline);
        CHECK(virtio_gpu_driver_host_quiesce(0) == 0);
        CHECK(dma_live_pages() == 0 && dma_pinned_pages() == 0 &&
              dma_quarantined_pages() == 0 && pmm_free_count() == free_before_start);
        return 0;
    }

    CHECK(execute_result != 0);
    if (rejected_before_mutation) {
        CHECK(!host_trace_count && snapshot.resource_count == 0 &&
              !snapshot.output_backing_count[0] && !snapshot.output_backing_count[1] &&
              !snapshot.output_active_resource_id[0] && !snapshot.output_active_resource_id[1]);
        if (start_ack_rejected_after_valid_preflight) {
            CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_STOPPED && !snapshot.queue_published &&
                  dma_live_pages() == 0 && dma_pinned_pages() == 0 &&
                  dma_quarantined_pages() == 0 && pmm_free_count() == free_before_start);
        } else {
            CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_ACTIVE && snapshot.queue_published);
            CHECK(virtio_gpu_driver_host_quiesce(0) == 0);
            CHECK(dma_live_pages() == 0 && dma_pinned_pages() == 0 &&
                  dma_quarantined_pages() == 0 && pmm_free_count() == free_before_start);
        }
        return 0;
    }
    if (reset_timeout_enabled) {
        CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_QUARANTINED && snapshot.queue_published &&
              dma_live_pages() && dma_pinned_pages() && dma_quarantined_pages());
        return 0;
    }
    CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_STOPPED && !snapshot.queue_published &&
          !snapshot.resource_count && !snapshot.output_backing_count[0] &&
          !snapshot.output_backing_count[1] && !snapshot.output_active_resource_id[0] &&
          !snapshot.output_active_resource_id[1] && dma_live_pages() == 0 &&
          dma_pinned_pages() == 0 && dma_quarantined_pages() == 0 &&
          pmm_free_count() == free_before_start);
    return 0;
}

bool virtio_gpu_driver_host_deliver_late(void)
{
    if (!late_completion.active || !late_completion.used) { return false; }
    deliver_response(late_completion.used, late_completion.response_address,
                     late_completion.fence_id, late_completion.used_index,
                     boot_info.hhdm, HOST_FAULT_NONE, late_completion.request_type);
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
                     boot_info.hhdm, HOST_FAULT_NONE, late_completion.request_type);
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
int64_t display_register_device_outputs(const struct display_device_spec *device,
                                       const struct display_backend_ops *ops, void *context,
                                       const struct display_output_spec *outputs,
                                       uint32_t output_count, uint64_t *device_handle,
                                       uint64_t *output_handles)
{
    (void)device; (void)ops; (void)context; (void)outputs;
    if (!output_count || output_count > 2 || !output_handles) { return -1; }
    if (device_handle) { *device_handle = 1; }
    for (uint32_t i = 0; i < output_count; ++i) { output_handles[i] = OUTPUT_HANDLE + i; }
    return 0;
}
int64_t display_backend_complete(const struct display_backend_completion *completion)
{
    if (!completion) { return -1; }
    last_completion = *completion; ++completions; return 0;
}
int64_t display_backend_output_changed(uint64_t output_handle, bool connected)
{ (void)output_handle; (void)connected; return 0; }
int64_t display_backend_device_failed(uint64_t device_handle)
{ (void)device_handle; return 0; }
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

static int submit_with_pages(const uint64_t pages[4], uint64_t sequence,
                             uint64_t buffer_handle)
{
    uint32_t completions_before = completions;
    const struct display_submit_request request = {
        .session_handle = SESSION_HANDLE,
        .output_handle = OUTPUT_HANDLE,
        .buffer_handle = buffer_handle,
        .mode_generation = 1,
        .sequence = sequence,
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

static int submit_one(uint64_t pages[4])
{
    for (uint32_t i = 0; i < 4; ++i) {
        pages[i] = pmm_alloc_page();
        if (!pages[i]) { return __LINE__; }
    }
    return submit_with_pages(pages, 1, BUFFER_HANDLE);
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
    for (uint64_t i = 2; i <= 16; ++i) {
        if (submit_with_pages(pages, i, BUFFER_HANDLE + i)) { return __LINE__; }
        virtio_gpu_driver_host_snapshot(&snapshot);
        if (snapshot.resource_count != 1 || snapshot.backing_count ||
            dma_pinned_pages() != 35 || dma_quarantined_pages()) { return __LINE__; }
    }
    if (virtio_gpu_driver_host_quiesce(SESSION_HANDLE) ||
        (host_pci_command & UINT16_C(0x0004)) == 0) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published ||
        snapshot.resource_count || snapshot.backing_count ||
        dma_live_pages() != 35 || dma_pinned_pages() != 35 || dma_quarantined_pages()) {
        return __LINE__;
    }
    if (virtio_gpu_driver_host_quiesce(0) || host_pci_command != 0) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published) { return __LINE__; }
    if (dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages()) { return __LINE__; }
    if (pmm_free_count() != baseline - 4) { return __LINE__; }
    for (uint32_t i = 0; i < 4; ++i) { if (!pmm_free_page(pages[i])) { return __LINE__; } }
    if (pmm_free_count() != baseline) { return __LINE__; }
    begin_driver();
    if (!virtio_gpu_driver_host_start()) { return __LINE__; }
    if (submit_one(pages)) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published ||
        dma_live_pages() != 35 || dma_pinned_pages() != 35) { return __LINE__; }
    if (virtio_gpu_driver_host_quiesce(SESSION_HANDLE) ||
        (host_pci_command & UINT16_C(0x0004)) == 0) { return __LINE__; }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published ||
        snapshot.resource_count || snapshot.backing_count || dma_live_pages() != 35 ||
        dma_pinned_pages() != 35 || dma_quarantined_pages()) { return __LINE__; }
    if (virtio_gpu_driver_host_quiesce(0) || host_pci_command != 0) { return __LINE__; }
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
    if (virtio_gpu_driver_host_quiesce(SESSION_HANDLE) != 0) {
        return __LINE__;
    }
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published ||
        snapshot.resource_count || snapshot.backing_count || dma_live_pages() != 35 ||
        dma_pinned_pages() != 35 || dma_quarantined_pages()) { return __LINE__; }
    reset_timeout = true;
    if (virtio_gpu_driver_host_quiesce(0) != -DISPLAY_ERR_UNCERTAIN) { return __LINE__; }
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

static int test_faulted_submit(enum host_fault injected_fault, bool malformed_dma,
                               bool expect_backing_quarantine)
{
    uint64_t baseline_free = pmm_free_count();
    uint64_t baseline_live = dma_live_pages();
    uint64_t baseline_pinned = dma_pinned_pages();
    uint64_t baseline_quarantined = dma_quarantined_pages();
    uint64_t pages[4];
    for (uint32_t i = 0; i < 4; ++i) {
        pages[i] = pmm_alloc_page();
        if (!pages[i]) { return __LINE__; }
    }
    begin_driver();
    if (!virtio_gpu_driver_host_start()) { return __LINE__; }
    struct display_submit_request request = {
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
    uint64_t submitted_pages[4];
    memcpy(submitted_pages, pages, sizeof(submitted_pages));
    if (malformed_dma) { submitted_pages[1] |= 1u; }
    request.page_physical = submitted_pages;
    bool output_local = malformed_dma || injected_fault == HOST_FAULT_RESOURCE_EXHAUSTION ||
                        injected_fault == HOST_FAULT_INVALID_RESOURCE_ID;
    if (expect_backing_quarantine && !output_local) { reset_timeout = true; }
    fault = injected_fault;
    int64_t rc = virtio_gpu_driver_host_submit(&request);
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (output_local) {
        if (rc != -SEYRIX_ERR_IO || last_completion.status != -SEYRIX_ERR_IO ||
            !last_completion.safe_to_reuse || snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE ||
            !snapshot.queue_published || snapshot.resource_count || snapshot.backing_count ||
            dma_live_pages() != baseline_live + 35 ||
            dma_pinned_pages() != baseline_pinned + 35 ||
            dma_quarantined_pages() != baseline_quarantined) { return __LINE__; }
        if (virtio_gpu_driver_host_quiesce(0) ||
            dma_live_pages() != baseline_live || dma_pinned_pages() != baseline_pinned ||
            dma_quarantined_pages() != baseline_quarantined ||
            pmm_free_count() != baseline_free - 4) { return __LINE__; }
        for (uint32_t i = 0; i < 4; ++i) {
            if (!pmm_free_page(pages[i])) { return __LINE__; }
        }
        return pmm_free_count() == baseline_free ? 0 : __LINE__;
    }
    if (rc != -DISPLAY_ERR_UNCERTAIN || last_completion.status != -DISPLAY_ERR_UNCERTAIN) {
        return __LINE__;
    }
    if (expect_backing_quarantine) {
        if (snapshot.lifecycle != VGPU_LIFECYCLE_QUARANTINED || !snapshot.queue_published) {
            return __LINE__;
        }
    } else if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published) {
        return __LINE__;
    }

    int64_t quiesce_rc = virtio_gpu_driver_host_quiesce(SESSION_HANDLE);
    virtio_gpu_driver_host_snapshot(&snapshot);
    if (!expect_backing_quarantine) {
        if (quiesce_rc || snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED ||
            snapshot.queue_published || snapshot.backing_count ||
            dma_live_pages() != baseline_live || dma_pinned_pages() != baseline_pinned ||
            dma_quarantined_pages() != baseline_quarantined ||
            pmm_free_count() != baseline_free - 4) { return __LINE__; }
        for (uint32_t i = 0; i < 4; ++i) {
            if (!pmm_free_page(pages[i])) { return __LINE__; }
        }
        return pmm_free_count() == baseline_free ? 0 : __LINE__;
    }

    if (quiesce_rc != -DISPLAY_ERR_UNCERTAIN ||
        snapshot.lifecycle != VGPU_LIFECYCLE_QUARANTINED || !snapshot.queue_published) {
        return __LINE__;
    }
    if (snapshot.backing_count != 4 || snapshot.backing_ownership != DMA_OWNERSHIP_QUARANTINED) {
        return __LINE__;
    }
    if (snapshot.ring_ownership != DMA_OWNERSHIP_QUARANTINED ||
        snapshot.command_ownership != DMA_OWNERSHIP_QUARANTINED ||
        snapshot.response_ownership != DMA_OWNERSHIP_QUARANTINED) { return __LINE__; }
    if (dma_live_pages() != baseline_live + 35 || dma_pinned_pages() != baseline_pinned + 39 ||
        dma_quarantined_pages() != baseline_quarantined + 39 ||
        pmm_free_count() != baseline_free - 39) { return __LINE__; }
    for (uint32_t i = 0; i < 4; ++i) {
        uint64_t free_before = pmm_free_count();
        if (!pmm_free_page(pages[i]) || pmm_free_count() != free_before) { return __LINE__; }
    }
    return 0;
}

__declspec(dllexport) int virtio_gpu_driver_host_phase9g5e_fault_validate(void)
{
    { int result = test_faulted_submit(HOST_FAULT_RESOURCE_EXHAUSTION, false, false); if (result) { return result; } }
    { int result = test_faulted_submit(HOST_FAULT_NONE, true, false); if (result) { return result; } }
    { int result = test_faulted_submit(HOST_FAULT_QUEUE_CORRUPTION, false, false); if (result) { return result; } }
    { int result = test_faulted_submit(HOST_FAULT_INVALID_RESOURCE_ID, false, true); if (result) { return result; } }
    { int result = test_faulted_submit(HOST_FAULT_BAD_RESPONSE_TYPE, false, true); if (result) { return result; } }
    { int result = test_faulted_submit(HOST_FAULT_BAD_RESPONSE_LENGTH, false, true); if (result) { return result; } }
    { int result = test_faulted_submit(HOST_FAULT_MALFORMED_RESPONSE_HEADER, false, true); if (result) { return result; } }
    return 0;
}

static int test_shared_transport_edid_failure(void)
{
    int result = virtio_gpu_driver_host_edid_failure_run();
    if (result) { return result; }
    if (host_commands != 3 || host_trace_count != 3 ||
        host_trace[0].type != VGPU_CMD_GET_DISPLAY_INFO ||
        host_trace[1].type != VGPU_CMD_GET_EDID || host_trace[1].scanout_id != 0 ||
        host_trace[2].type != VGPU_CMD_GET_EDID || host_trace[2].scanout_id != 1) {
        return __LINE__;
    }
    for (uint32_t i = 0; i < host_trace_count; ++i) {
        if (!host_trace[i].completed || !host_trace[i].fence_matched) { return __LINE__; }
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
    { int result = test_shared_transport_edid_failure(); if (result) { return result; } }
    CHECK(test_reset_timeout_quarantine() == 0);
    return 0;
}
#else
static int64_t host_display_call_at(struct process *process, uint64_t operation,
                                    uint64_t primary, void *request, size_t size,
                                    uint64_t request_address)
{
    if (!request || size > DISPLAY_MAX_STRUCT_BYTES ||
        !usercopy_to(request_address, request, size)) {
        return -SEYRIX_ERR_FAULT;
    }
    struct syscall_frame frame = {.rdi = operation, .rsi = primary,
                                  .rdx = request_address};
    int64_t rc = display_syscall(&frame, process);
    if (rc >= 0 && !usercopy_from(request, request_address, size)) {
        return -SEYRIX_ERR_FAULT;
    }
    return rc;
}

static int64_t host_display_call(struct process *process, uint64_t operation,
                                 uint64_t primary, void *request, size_t size)
{
    return host_display_call_at(process, operation, primary, request, size,
                                HOST_REQUEST_ADDRESS);
}

static int host_display_start_for_output(uint64_t output_handle,
                                         uint32_t width, uint32_t height,
                                         uint64_t request_address,
                                         uint64_t *session_handle,
                                         uint64_t *mode_generation,
                                         uint64_t *buffer_handle)
{
    struct display_enum_mode mode = {
        .header = {sizeof(mode), DISPLAY_ABI_VERSION, 0},
        .index = 0
    };
    CHECK(host_display_call_at(&host_process, DISPLAY_ENUM_MODES, output_handle,
                               &mode, sizeof(mode), request_address) == 0);
    CHECK(mode.handle && mode.width == width && mode.height == height &&
          mode.mode_generation != 0);
    struct display_session_acquire acquire = {
        .header = {sizeof(acquire), DISPLAY_ABI_VERSION, 0},
        .mode_handle = mode.handle,
        .mode_generation = mode.mode_generation
    };
    CHECK(host_display_call_at(&host_process, DISPLAY_SESSION_ACQUIRE, output_handle,
                               &acquire, sizeof(acquire), request_address) == 0);
    CHECK(acquire.session_handle != 0);
    struct display_buffer_create create = {
        .header = {sizeof(create), DISPLAY_ABI_VERSION, 0},
        .width = width,
        .height = height,
        .stride = width * 4u,
        .format = DISPLAY_FORMAT_XRGB8888
    };
    CHECK(host_display_call_at(&host_process, DISPLAY_BUFFER_CREATE, acquire.session_handle,
                               &create, sizeof(create), request_address) == 0);
    CHECK(create.buffer_handle != 0 && create.byte_size == (uint64_t)width * height * 4u);
    memset(host_user + (size_t)(HOST_SOURCE_ADDRESS - HOST_USER_BASE), 0x5a,
           (size_t)create.byte_size);
    struct display_buffer_copy copy = {
        .header = {sizeof(copy), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = create.buffer_handle,
        .source_address = HOST_SOURCE_ADDRESS,
        .byte_size = create.byte_size
    };
    CHECK(host_display_call_at(&host_process, DISPLAY_BUFFER_COPY, acquire.session_handle,
                               &copy, sizeof(copy), request_address) == 0);
    *session_handle = acquire.session_handle;
    *mode_generation = mode.mode_generation;
    *buffer_handle = create.buffer_handle;
    return 0;
}

static int host_display_start(uint64_t *output_handle, uint64_t *session_handle,
                              uint64_t *mode_generation, uint64_t *buffer_handle)
{
    return host_display_start_for_output(*output_handle, 64, 64, HOST_REQUEST_ADDRESS,
                                         session_handle, mode_generation, buffer_handle);
}

static int host_display_create_ready_buffer(uint64_t session_handle,
                                            uint32_t width, uint32_t height,
                                            uint64_t request_address,
                                            uint64_t *buffer_handle)
{
    struct display_buffer_create create = {
        .header = {sizeof(create), DISPLAY_ABI_VERSION, 0},
        .width = width,
        .height = height,
        .stride = width * 4u,
        .format = DISPLAY_FORMAT_XRGB8888
    };
    CHECK(host_display_call_at(&host_process, DISPLAY_BUFFER_CREATE, session_handle,
                               &create, sizeof(create), request_address) == 0);
    CHECK(create.buffer_handle && create.byte_size == (uint64_t)width * height * 4u);
    memset(host_user + (size_t)(HOST_SOURCE_ADDRESS - HOST_USER_BASE), 0xa5,
           (size_t)create.byte_size);
    struct display_buffer_copy copy = {
        .header = {sizeof(copy), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = create.buffer_handle,
        .source_address = HOST_SOURCE_ADDRESS,
        .byte_size = create.byte_size
    };
    CHECK(host_display_call_at(&host_process, DISPLAY_BUFFER_COPY, session_handle,
                               &copy, sizeof(copy), request_address) == 0);
    *buffer_handle = create.buffer_handle;
    return 0;
}

static void host_display_trace_reset(void)
{
    host_trace_count = 0;
    host_queue_serial_violations = 0;
    memset(host_trace, 0, sizeof(host_trace));
}

static int host_display_query_output(uint64_t handle, struct display_query_output *query)
{
    *query = (struct display_query_output){
        .header = {sizeof(*query), DISPLAY_ABI_VERSION, 0},
        .handle = handle
    };
    return (int)host_display_call(&host_process, DISPLAY_QUERY_OUTPUT, handle,
                                  query, sizeof(*query));
}

static int host_display_submit(uint32_t index, uint64_t buffer_handle)
{
    struct display_present present = {
        .header = {sizeof(present), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = buffer_handle,
        .mode_generation = two_output_generations[index],
        .sync_policy = DISPLAY_SYNC_IMMEDIATE
    };
    const uint64_t request_address = HOST_REQUEST_ADDRESS + UINT64_C(0x100) * (index + 1u);
    int64_t rc = host_display_call_at(&host_process, DISPLAY_PRESENT,
                                      two_output_sessions[index], &present,
                                      sizeof(present), request_address);
    two_output_presents[index] = present;
    two_output_present_results[index] = rc;
    return (int)rc;
}

static int host_display_verify_present(uint32_t index, uint64_t buffer_handle,
                                       uint64_t expected_sequence)
{
    struct display_buffer_query query = {
        .header = {sizeof(query), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = buffer_handle
    };
    CHECK(host_display_call_at(&host_process, DISPLAY_BUFFER_QUERY,
                               two_output_sessions[index], &query, sizeof(query),
                               HOST_REQUEST_ADDRESS + UINT64_C(0x100) * (index + 1u)) == 0);
    CHECK(query.state == DISPLAY_BUFFER_ACTIVE && query.sequence == expected_sequence);
    bool completion_seen = false;
    for (uint32_t attempt = 0; attempt < 4 && !completion_seen; ++attempt) {
        struct display_event event = {
            .header = {sizeof(event), DISPLAY_ABI_VERSION, 0}
        };
        int64_t event_rc = host_display_call_at(&host_process, DISPLAY_EVENT_POLL,
                                                two_output_sessions[index], &event,
                                                sizeof(event), HOST_REQUEST_ADDRESS +
                                                UINT64_C(0x100) * (index + 1u));
        CHECK(event_rc == 1 && event.output_handle == two_output_handles[index]);
        if (event.type == DISPLAY_EVENT_PRESENT_COMPLETE) {
            CHECK(!event.status && event.buffer_handle == buffer_handle &&
                  event.presentation_sequence == expected_sequence);
            completion_seen = true;
        } else {
            CHECK(event.type == DISPLAY_EVENT_BUFFER_RELEASED);
        }
    }
    CHECK(completion_seen);
    return 0;
}

static int host_display_release_session(uint32_t index)
{
    struct display_session_release release = {
        .header = {sizeof(release), DISPLAY_ABI_VERSION, 0}
    };
    return (int)host_display_call_at(&host_process, DISPLAY_SESSION_RELEASE,
                                     two_output_sessions[index], &release,
                                     sizeof(release), HOST_REQUEST_ADDRESS +
                                     UINT64_C(0x100) * (index + 1u));
}

__declspec(dllexport) int virtio_gpu_display_host_two_output_prepare(void)
{
    boot_info.hhdm = (uint64_t)(uintptr_t)host_memory - PAGE_SIZE;
    boot_info.count = 1;
    boot_info.regions[0] = (struct memory_region){
        .base = PAGE_SIZE, .length = sizeof(host_memory), .type = MEMORY_USABLE
    };
    pmm_init();
    display_init();
    memset(host_user, 0, sizeof(host_user));
    host_process.terminated = false;
    two_output_baseline = pmm_free_count();
    memset(two_output_handles, 0, sizeof(two_output_handles));
    memset(two_output_sessions, 0, sizeof(two_output_sessions));
    memset(two_output_generations, 0, sizeof(two_output_generations));
    memset(two_output_buffers, 0, sizeof(two_output_buffers));
    memset(two_output_extra_buffers, 0, sizeof(two_output_extra_buffers));
    memset(two_output_present_results, 0, sizeof(two_output_present_results));
    virtio_gpu_driver_host_reset_model();
    virtio_gpu_driver_host_begin_two(&host_common, host_notify, 64, 64, 80, 48);
    if (!virtio_gpu_driver_host_start()) { return __LINE__; }
    uint64_t output_zero = 0;
    if (!virtio_gpu_driver_host_register_display(&output_zero) || !output_zero) {
        return __LINE__;
    }
    struct display_enum_device device = {
        .header = {sizeof(device), DISPLAY_ABI_VERSION, 0},
        .index = 0
    };
    CHECK(host_display_call(&host_process, DISPLAY_ENUM_DEVICES, 0,
                            &device, sizeof(device)) == 0);
    CHECK(device.total == 1 && device.handle && device.output_count == 2);
    for (uint32_t i = 0; i < 2; ++i) {
        struct display_enum_output output = {
            .header = {sizeof(output), DISPLAY_ABI_VERSION, 0},
            .device_handle = device.handle,
            .index = i
        };
        CHECK(host_display_call(&host_process, DISPLAY_ENUM_OUTPUTS, device.handle,
                                &output, sizeof(output)) == 0);
        CHECK(output.total == 2 && output.handle && output.state == DISPLAY_STATE_READY &&
              output.width == (i ? 80u : 64u) && output.height == (i ? 48u : 64u));
        two_output_handles[i] = output.handle;
    }
    CHECK(two_output_handles[0] == output_zero &&
          two_output_handles[0] != two_output_handles[1]);
    CHECK(host_display_start_for_output(two_output_handles[0], 64, 64,
                                        HOST_REQUEST_ADDRESS + UINT64_C(0x100),
                                        &two_output_sessions[0], &two_output_generations[0],
                                        &two_output_buffers[0]) == 0);
    CHECK(host_display_start_for_output(two_output_handles[1], 80, 48,
                                        HOST_REQUEST_ADDRESS + UINT64_C(0x200),
                                        &two_output_sessions[1], &two_output_generations[1],
                                        &two_output_buffers[1]) == 0);
    CHECK(two_output_sessions[0] && two_output_sessions[1] &&
          two_output_sessions[0] != two_output_sessions[1]);
    struct display_buffer_query cross_query = {
        .header = {sizeof(cross_query), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = two_output_buffers[1]
    };
    CHECK(host_display_call(&host_process, DISPLAY_BUFFER_QUERY, two_output_sessions[0],
                            &cross_query, sizeof(cross_query)) == -SEYRIX_ERR_ACCESS);
    cross_query.buffer_handle = two_output_buffers[0];
    CHECK(host_display_call(&host_process, DISPLAY_BUFFER_QUERY, two_output_sessions[1],
                            &cross_query, sizeof(cross_query)) == -SEYRIX_ERR_ACCESS);
    struct display_present stale_present = {
        .header = {sizeof(stale_present), DISPLAY_ABI_VERSION, 0},
        .buffer_handle = two_output_buffers[0],
        .mode_generation = two_output_generations[0] + 1u,
        .sync_policy = DISPLAY_SYNC_IMMEDIATE
    };
    uint32_t commands_before_stale = host_commands;
    CHECK(host_display_call_at(&host_process, DISPLAY_PRESENT, two_output_sessions[0],
                               &stale_present, sizeof(stale_present),
                               HOST_REQUEST_ADDRESS + UINT64_C(0x100)) == -DISPLAY_ERR_STALE);
    CHECK(host_commands == commands_before_stale);
    uint64_t bytes0 = 0, bytes1 = 0;
    CHECK(display_test_output_bytes(two_output_handles[0], &bytes0) &&
          display_test_output_bytes(two_output_handles[1], &bytes1) &&
          bytes0 == 4u * PAGE_SIZE && bytes1 == 4u * PAGE_SIZE);
    if (pmm_free_count() != two_output_baseline - 43 || dma_live_pages() != 35 ||
        dma_pinned_pages() != 35 || dma_quarantined_pages()) { return __LINE__; }
    host_display_trace_reset();
    atomic_store_explicit(&two_output_first_step, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_waiter_observed, false, memory_order_relaxed);
    atomic_store_explicit(&two_output_waiter_yields, 0, memory_order_relaxed);
    atomic_store_explicit(&two_output_overlap_enabled, true, memory_order_release);
    return 0;
}

__declspec(dllexport) int64_t virtio_gpu_display_host_two_output_submit(uint32_t index)
{
    if (index >= 2 || !atomic_load_explicit(&two_output_overlap_enabled, memory_order_acquire)) {
        return -SEYRIX_ERR_INVAL;
    }
    return host_display_submit(index, two_output_buffers[index]);
}

__declspec(dllexport) int virtio_gpu_display_host_two_output_finish(void)
{
    atomic_store_explicit(&two_output_overlap_enabled, false, memory_order_release);
    CHECK(two_output_present_results[0] == 0 && two_output_present_results[1] == 0);
    CHECK(atomic_load_explicit(&two_output_waiter_observed, memory_order_acquire));
    CHECK(host_queue_serial_violations == 0 && host_trace_count == 12);
    uint32_t create_count = 0, attach_count = 0, transfer_count = 0;
    uint32_t scanout_count = 0, flush_count = 0, detach_count = 0;
    uint32_t resource_ids[2] = {0};
    uint32_t scanout_resource[2] = {0};
    for (uint32_t i = 0; i < host_trace_count; ++i) {
        const struct virtio_gpu_driver_host_trace *entry = &host_trace[i];
        CHECK(entry->completed && entry->fence_matched &&
              entry->available_index == (uint16_t)(i + 1) &&
              entry->used_index == (uint16_t)i && entry->fence_id == i + 1u);
        switch (entry->type) {
        case VGPU_CMD_RESOURCE_CREATE_2D:
            CHECK(create_count < 2 && entry->resource_id);
            resource_ids[create_count++] = entry->resource_id;
            break;
        case VGPU_CMD_RESOURCE_ATTACH_BACKING: ++attach_count; break;
        case VGPU_CMD_TRANSFER_TO_HOST_2D: ++transfer_count; break;
        case VGPU_CMD_SET_SCANOUT:
            CHECK(entry->scanout_id < 2 && entry->resource_id &&
                  !scanout_resource[entry->scanout_id]);
            scanout_resource[entry->scanout_id] = entry->resource_id;
            ++scanout_count;
            break;
        case VGPU_CMD_RESOURCE_FLUSH: ++flush_count; break;
        case VGPU_CMD_RESOURCE_DETACH_BACKING: ++detach_count; break;
        default: return __LINE__;
        }
    }
    CHECK(create_count == 2 && resource_ids[0] != resource_ids[1] &&
          scanout_count == 2 && scanout_resource[0] && scanout_resource[1] &&
          scanout_resource[0] != scanout_resource[1] && attach_count == 2 &&
          transfer_count == 2 && flush_count == 2 && detach_count == 2);
    CHECK(host_display_verify_present(0, two_output_buffers[0], two_output_presents[0].sequence) == 0);
    CHECK(host_display_verify_present(1, two_output_buffers[1], two_output_presents[1].sequence) == 0);
    struct virtio_gpu_driver_host_snapshot snapshot;
    virtio_gpu_driver_host_snapshot(&snapshot);
    CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_ACTIVE && snapshot.queue_published &&
          snapshot.resource_count == 2 && snapshot.output_resource_count[0] == 1 &&
          snapshot.output_resource_count[1] == 1 &&
          snapshot.output_resource_bytes[0] == UINT64_C(64) * 64 * 4 &&
          snapshot.output_resource_bytes[1] == UINT64_C(80) * 48 * 4 &&
          snapshot.output_backing_count[0] == 0 && snapshot.output_backing_count[1] == 0 &&
          snapshot.output_backing_ownership[0] == DMA_OWNERSHIP_NONE &&
          snapshot.output_backing_ownership[1] == DMA_OWNERSHIP_NONE &&
          snapshot.output_active_resource_id[0] == scanout_resource[0] &&
          snapshot.output_active_resource_id[1] == scanout_resource[1] &&
          snapshot.output_session_handle[0] == two_output_sessions[0] &&
          snapshot.output_session_handle[1] == two_output_sessions[1] &&
          snapshot.output_handle[0] == two_output_handles[0] &&
          snapshot.output_handle[1] == two_output_handles[1] &&
          !snapshot.output_failed[0] && !snapshot.output_failed[1]);

    CHECK(host_display_create_ready_buffer(two_output_sessions[0], 64, 64,
              HOST_REQUEST_ADDRESS + UINT64_C(0x300), &two_output_extra_buffers[0]) == 0);
    CHECK(host_display_create_ready_buffer(two_output_sessions[1], 80, 48,
              HOST_REQUEST_ADDRESS + UINT64_C(0x400), &two_output_extra_buffers[1]) == 0);
    host_display_trace_reset();
    fault = HOST_FAULT_INVALID_RESOURCE_ID;
    int64_t local_error = host_display_submit(0, two_output_extra_buffers[0]);
    CHECK(local_error == -SEYRIX_ERR_IO);
    virtio_gpu_driver_host_snapshot(&snapshot);
    CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_ACTIVE && snapshot.queue_published &&
          snapshot.output_failed[0] && !snapshot.output_failed[1] &&
          snapshot.output_resource_count[0] == 1 && snapshot.output_resource_count[1] == 1 &&
          snapshot.output_active_resource_id[1] == scanout_resource[1] &&
          snapshot.output_session_handle[1] == two_output_sessions[1]);
    CHECK(host_queue_serial_violations == 0 && host_trace_count >= 5);
    for (uint32_t i = 0; i < host_trace_count; ++i) {
        CHECK(host_trace[i].completed && host_trace[i].fence_matched);
    }
    struct display_query_output output_query;
    CHECK(host_display_query_output(two_output_handles[0], &output_query) == 0 &&
          output_query.state == DISPLAY_STATE_DISCONNECTED);
    CHECK(host_display_query_output(two_output_handles[1], &output_query) == 0 &&
          output_query.state == DISPLAY_STATE_READY);
    CHECK(host_display_submit(1, two_output_extra_buffers[1]) == 0);
    CHECK(host_display_verify_present(1, two_output_extra_buffers[1],
                                      two_output_presents[1].sequence) == 0);
    virtio_gpu_driver_host_snapshot(&snapshot);
    uint32_t output_zero_resource = (uint32_t)snapshot.output_active_resource_id[0];
    CHECK(output_zero_resource != 0 && snapshot.output_resource_count[0] == 1);
    host_display_trace_reset();
    CHECK(host_display_release_session(0) == 0);
    virtio_gpu_driver_host_snapshot(&snapshot);
    uint64_t output_bytes = UINT64_MAX;
    CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_ACTIVE && snapshot.queue_published &&
          snapshot.output_resource_count[0] == 0 && !snapshot.output_resource_bytes[0] &&
          !snapshot.output_active_resource_id[0] && !snapshot.output_session_handle[0] &&
          snapshot.output_failed[0] && snapshot.output_resource_count[1] == 1 &&
          snapshot.output_session_handle[1] == two_output_sessions[1] &&
          display_test_output_bytes(two_output_handles[0], &output_bytes) && !output_bytes);
    CHECK(host_queue_serial_violations == 0 && host_trace_count == 2 &&
          host_trace[0].completed && host_trace[0].fence_matched &&
          host_trace[0].type == VGPU_CMD_SET_SCANOUT && host_trace[0].scanout_id == 0 &&
          !host_trace[0].resource_id && host_trace[1].completed &&
          host_trace[1].fence_matched && host_trace[1].type == VGPU_CMD_RESOURCE_UNREF &&
          host_trace[1].resource_id == output_zero_resource);

    CHECK(host_display_release_session(1) == 0);
    CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_ACTIVE);
    CHECK(host_display_start_for_output(two_output_handles[1], 80, 48,
              HOST_REQUEST_ADDRESS + UINT64_C(0x500), &two_output_sessions[1],
              &two_output_generations[1], &two_output_buffers[1]) == 0);
    CHECK(host_display_create_ready_buffer(two_output_sessions[1], 80, 48,
              HOST_REQUEST_ADDRESS + UINT64_C(0x600), &two_output_extra_buffers[1]) == 0);
    struct display_query_output before_failure[2];
    CHECK(host_display_query_output(two_output_handles[0], &before_failure[0]) == 0 &&
          host_display_query_output(two_output_handles[1], &before_failure[1]) == 0);
    host_display_trace_reset();
    fault = HOST_FAULT_QUEUE_CORRUPTION;
    CHECK(host_display_submit(1, two_output_extra_buffers[1]) == -DISPLAY_ERR_UNCERTAIN);
    virtio_gpu_driver_host_snapshot(&snapshot);
    CHECK(snapshot.lifecycle == VGPU_LIFECYCLE_STOPPED && !snapshot.queue_published &&
          snapshot.resource_count == 0 && snapshot.output_resource_count[0] == 0 &&
          snapshot.output_resource_count[1] == 0 && snapshot.output_backing_count[0] == 0 &&
          snapshot.output_backing_count[1] == 0 &&
          snapshot.output_failed[0] && snapshot.output_failed[1] &&
          dma_live_pages() == 0 && dma_pinned_pages() == 0 && dma_quarantined_pages() == 0);
    CHECK(host_display_query_output(two_output_handles[0], &output_query) == 0 &&
          output_query.state == DISPLAY_STATE_UNCERTAIN &&
          output_query.mode_generation > before_failure[0].mode_generation);
    CHECK(host_display_query_output(two_output_handles[1], &output_query) == 0 &&
          output_query.state == DISPLAY_STATE_UNCERTAIN &&
          output_query.mode_generation > before_failure[1].mode_generation);
    host_process.terminated = true;
    display_cleanup(host_process.pid);
    CHECK(display_reap(host_process.pid));
    CHECK(pmm_free_count() == two_output_baseline && dma_live_pages() == 0 &&
          dma_pinned_pages() == 0 && dma_quarantined_pages() == 0);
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
    reset_timeout = scenario != HOST_FAULT_NONE;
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
        uint64_t output_bytes = UINT64_MAX;
        if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published ||
            snapshot.resource_count || snapshot.backing_count ||
            dma_live_pages() != 35 || dma_pinned_pages() != 35 || dma_quarantined_pages() ||
            !display_test_output_bytes(output_handle, &output_bytes) || output_bytes ||
            pmm_free_count() != baseline - 35) { return __LINE__; }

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
        if (snapshot.lifecycle != VGPU_LIFECYCLE_ACTIVE || !snapshot.queue_published ||
            snapshot.resource_count || snapshot.backing_count ||
            dma_live_pages() != 35 || dma_pinned_pages() != 35 || dma_quarantined_pages() ||
            pmm_free_count() != baseline - 35) { return __LINE__; }
        if (virtio_gpu_driver_host_quiesce(0)) { return __LINE__; }
        virtio_gpu_driver_host_snapshot(&snapshot);
        if (snapshot.lifecycle != VGPU_LIFECYCLE_STOPPED || snapshot.queue_published ||
            dma_live_pages() || dma_pinned_pages() || dma_quarantined_pages() ||
            pmm_free_count() != baseline) { return __LINE__; }
        return 0;
    }

    if (present_rc != -DISPLAY_ERR_UNCERTAIN ||
        snapshot.lifecycle != VGPU_LIFECYCLE_QUARANTINED || !snapshot.queue_published ||
        snapshot.backing_count != 4 ||
        snapshot.backing_ownership != DMA_OWNERSHIP_QUARANTINED ||
        dma_live_pages() != 35 || dma_pinned_pages() != 39 ||
        dma_quarantined_pages() != 39 || pmm_free_count() != baseline - 39) {
        return __LINE__;
    }
    struct display_backend_completion duplicate = {
        .session_handle = session_handle,
        .output_handle = output_handle,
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
        dma_pinned_pages() != 39 || dma_quarantined_pages() != 39) {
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
