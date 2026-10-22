#include <seyrix/abi.h>
#include <seyrix/boot.h>
#include <seyrix/dma.h>
#include <seyrix/display.h>
#include <seyrix/log.h>
#include <seyrix/memory.h>
#include <seyrix/pci.h>
#include <seyrix/pci_mapping.h>
#include <seyrix/pmm.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/time.h>
#include <seyrix/virtio_gpu.h>
#include <seyrix/virtio_gpu_protocol.h>
#include <seyrix/vmm.h>
#include <stddef.h>
#ifdef SEYRIX_VGPU_HOST_TEST
#include "virtio_gpu_driver_host.h"
#endif

#define VGPU_MMIO_BASE UINT64_C(0xffffffffb1000000)
#define VGPU_MMIO_STRIDE UINT64_C(0x10000)
#define VGPU_COMMAND_DMA_PAGES ((VGPU_ATTACH_REQUEST_MAX_BYTES + PAGE_SIZE - 1) / PAGE_SIZE)
#define VGPU_RESPONSE_DMA_PAGES 1u
#define VGPU_RING_DMA_PAGES 1u
#define VGPU_COMMAND_TIMEOUT_NS UINT64_C(5000000000)
#define VGPU_SCRATCH_RESOURCE_COUNT 8u
#define PCI_COMMAND_MEMORY UINT16_C(0x0002)
#define PCI_COMMAND_BUS_MASTER UINT16_C(0x0004)
#define PCI_COMMAND_INTX_DISABLE UINT16_C(0x0400)

_Static_assert(VGPU_MAX_BACKING_PAGES == DISPLAY_V2_MAX_BUFFER_BYTES / PAGE_SIZE,
               "VirtIO-GPU backing ledger covers one ABI v2 maximum buffer");
_Static_assert(VGPU_COMMAND_DMA_PAGES * PAGE_SIZE >= VGPU_ATTACH_REQUEST_MAX_BYTES &&
               (VGPU_COMMAND_DMA_PAGES - 1) * PAGE_SIZE < VGPU_ATTACH_REQUEST_MAX_BYTES,
               "VirtIO-GPU command DMA exactly covers maximum attach request");

struct virtio_gpu_state {
    struct pci_device pci;
    struct pci_bar bars[6];
    struct vgpu_pci_cap caps[5];
    uint32_t notify_multiplier;
    struct pci_mapping mappings[5];
    volatile struct vgpu_common_cfg *common;
    volatile uint8_t *notify;
    volatile uint8_t *isr;
    volatile uint8_t *device_config;
    struct dma_region ring_dma, command_dma, response_dma;
    struct dma_sg_entry backing_entries[VGPU_MAX_BACKING_PAGES];
    struct dma_sg_list backing_dma;
    volatile struct vgpu_virtq_desc *descriptors;
    volatile struct vgpu_virtq_avail *available;
    volatile struct vgpu_virtq_used *used;
    uint16_t available_index, used_index;
    uint16_t original_pci_command;
    uint64_t next_fence;
    uint32_t next_resource_id;
    uint32_t scanout_id, width, height, stride;
    uint32_t resources[VGPU_SCRATCH_RESOURCE_COUNT];
    uint32_t resource_count, active_resource_id;
    uint64_t active_buffer_handle, session_handle, device_handle, output_handle;
    enum virtio_gpu_lifecycle lifecycle;
    bool pci_command_saved, pci_command_changed, status_accessible, queue_published;
    bool bar_valid[6], feature_edid;
};

static struct virtio_gpu_state gpu;

#ifdef SEYRIX_VGPU_HOST_TEST
static volatile struct vgpu_common_cfg *host_common;
#endif

static void memory_barrier(void)
{
    __asm__ volatile ("mfence" ::: "memory");
}

static bool wait_ticks_ns(uint64_t timeout_ns, bool (*condition)(void *), void *context)
{
    uint64_t period = timer_period_ns();
    if (!period || !condition) { return false; }
    uint64_t ticks = timeout_ns / period + (timeout_ns % period != 0);
    if (!ticks) { ticks = 1; }
    uint64_t now = kernel_ticks();
    if (ticks > UINT64_MAX - now) { return false; }
    uint64_t deadline = now + ticks;
    for (;;) {
        if (condition(context)) { return true; }
        if (kernel_ticks() >= deadline) { return condition(context); }
        thread_yield();
#ifdef SEYRIX_VGPU_HOST_TEST
        if (host_common) {
            virtio_gpu_driver_host_step(host_common, gpu.descriptors, gpu.available,
                                        gpu.used, boot_info.hhdm);
        }
#endif
    }
}

static void write_device_status(struct virtio_gpu_state *state, uint8_t status)
{
#ifdef SEYRIX_VGPU_HOST_TEST
    virtio_gpu_driver_host_status_write(state->common, status);
#else
    state->common->device_status = status;
#endif
    memory_barrier();
}

static void lifecycle_fail(struct virtio_gpu_state *state)
{
    if (state->lifecycle != VGPU_LIFECYCLE_QUARANTINED) {
        state->lifecycle = VGPU_LIFECYCLE_FAILED;
    }
}

static bool lifecycle_transport_ready(const struct virtio_gpu_state *state)
{
    return state->lifecycle == VGPU_LIFECYCLE_ACTIVE ||
           state->lifecycle == VGPU_LIFECYCLE_QUIESCING;
}

static bool status_is_zero(void *context)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    memory_barrier();
    return state->common && state->common->device_status == 0;
}

static bool reset_device(struct virtio_gpu_state *state)
{
    if (!state->status_accessible || !state->common) {
        if (state->queue_published) { return false; }
        state->lifecycle = VGPU_LIFECYCLE_STOPPED;
        return true;
    }
    state->lifecycle = VGPU_LIFECYCLE_RESETTING;
    write_device_status(state, 0);
    if (!wait_ticks_ns(VGPU_COMMAND_TIMEOUT_NS, status_is_zero, state)) { return false; }
    state->queue_published = false;
    state->resource_count = 0;
    state->active_resource_id = 0;
    state->active_buffer_handle = 0;
    state->session_handle = 0;
    state->lifecycle = VGPU_LIFECYCLE_STOPPED;
    return true;
}

static bool qemu_tcg_environment(void)
{
    uint32_t eax, ebx, ecx, edx;
    __asm__ volatile ("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                      : "a"(1u), "c"(0u));
    if (!(ecx & (UINT32_C(1) << 31))) { return false; }
    __asm__ volatile ("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                      : "a"(UINT32_C(0x40000000)), "c"(0u));
    if (eax < UINT32_C(0x40000000)) { return false; }
    const char expected[12] = {'T','C','G','T','C','G','T','C','G','T','C','G'};
    const uint32_t words[3] = {ebx, ecx, edx};
    for (uint32_t i = 0; i < 12; ++i) {
        if (((const uint8_t *)&words[i / 4])[i % 4] != (uint8_t)expected[i]) { return false; }
    }
    return true;
}

static bool find_gpu(struct pci_device device, uint32_t class_code, void *context)
{
    (void)class_code;
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    if (device.vendor_id != VGPU_PCI_VENDOR_ID || device.device_id != VGPU_PCI_DEVICE_ID) { return true; }
    if (state->pci.vendor_id) { lifecycle_fail(state); return false; }
    state->pci = device;
    return true;
}

static bool parse_pci_capabilities(struct virtio_gpu_state *state)
{
    uint16_t status;
    uint8_t at;
    bool visited[256] = {false};
    if (!pci_config_read16(state->pci, 6, &status) || !(status & UINT16_C(0x10)) ||
        !pci_config_read8(state->pci, 0x34, &at)) { return false; }
    for (uint32_t seen = 0; at; ++seen) {
        uint8_t id, next;
        if (seen >= 48 || at < 0x40 || at > 0xfc || (at & 3) || visited[at] ||
            !pci_config_read8(state->pci, at, &id) ||
            !pci_config_read8(state->pci, (unsigned int)at + 1, &next)) { return false; }
        visited[at] = true;
        if (id == VGPU_PCI_CAP_VENDOR) {
            uint8_t length, type;
            if (!pci_config_read8(state->pci, (unsigned int)at + 2, &length) ||
                !pci_config_read8(state->pci, (unsigned int)at + 3, &type) ||
                length < 4 || length > 256u - at) { return false; }
            if (type >= VGPU_PCI_CAP_COMMON && type <= VGPU_PCI_CAP_DEVICE) {
                if (!state->caps[type].cap_vndr) {
                    uint8_t bar, cap_id;
                    uint32_t offset, region_length, notify_multiplier = 0;
                    uint8_t minimum = type == VGPU_PCI_CAP_NOTIFY ? 20 : 16;
                    if (length >= minimum &&
                        pci_config_read8(state->pci, (unsigned int)at + 4, &bar) && bar < 6 &&
                        pci_config_read8(state->pci, (unsigned int)at + 5, &cap_id) &&
                        pci_config_read32(state->pci, (unsigned int)at + 8, &offset) &&
                        pci_config_read32(state->pci, (unsigned int)at + 12, &region_length)) {
                        if (!state->bar_valid[bar]) {
                            state->bar_valid[bar]=pci_probe_bar_size(state->pci,bar,&state->bars[bar]);
                        }
                        const struct pci_bar *pci_bar=&state->bars[bar];
                        bool region_supported = state->bar_valid[bar] && !pci_bar->io &&
                            offset <= pci_bar->size && region_length <= pci_bar->size - offset;
                        if (region_supported && type == VGPU_PCI_CAP_NOTIFY) {
                            region_supported = pci_config_read32(
                                state->pci, (unsigned int)at + 16, &notify_multiplier);
                        }
                        if (region_supported) {
                            const struct vgpu_pci_cap candidate = {
                                .cap_vndr = id,
                                .cap_next = next,
                                .cap_len = length,
                                .cfg_type = type,
                                .bar = bar,
                                .id = cap_id,
                                .offset = offset,
                                .length = region_length
                            };
                            (void)vgpu_select_pci_cap(state->caps,
                                &state->notify_multiplier, &candidate, notify_multiplier);
                        }
                    }
                }
            }
        }
        at = next;
    }
    for (uint32_t type = VGPU_PCI_CAP_COMMON; type <= VGPU_PCI_CAP_DEVICE; ++type) {
        if (!state->caps[type].cap_vndr) { return false; }
    }
    if (state->caps[VGPU_PCI_CAP_COMMON].length < 56 ||
        state->caps[VGPU_PCI_CAP_NOTIFY].length < 2 ||
        state->caps[VGPU_PCI_CAP_ISR].length < 1 ||
        state->caps[VGPU_PCI_CAP_DEVICE].length < sizeof(struct vgpu_config)) { return false; }
    return true;
}

static bool disable_bus_master_for_probe(struct virtio_gpu_state *state)
{
    uint16_t command;
    if (!pci_config_read16(state->pci,4,&command)) { return false; }
    state->original_pci_command=command;
    state->pci_command_saved=true;
    if (!(command & PCI_COMMAND_BUS_MASTER)) { return true; }
    /* The isolated QEMU test path owns this device before active BAR sizing.
     * Clear inherited mastering and verify it stayed clear. */
    state->pci_command_changed=true;
    uint16_t verify;
    if (!pci_config_write16(state->pci,4,(uint16_t)(command & ~PCI_COMMAND_BUS_MASTER)) ||
        !pci_config_read16(state->pci,4,&verify) || (verify & PCI_COMMAND_BUS_MASTER)) { return false; }
    return true;
}

static bool map_cap(struct virtio_gpu_state *state, uint32_t type)
{
    const struct vgpu_pci_cap *cap = &state->caps[type];
    if (cap->bar>=6 || !state->bar_valid[cap->bar]) { return false; }
    const struct pci_bar *bar=&state->bars[cap->bar];
    if (bar->io || cap->offset > bar->size || cap->length > bar->size - cap->offset) { return false; }
    uint64_t virtual_base = VGPU_MMIO_BASE + (uint64_t)type * VGPU_MMIO_STRIDE;
    if (!pci_map_bar(state->pci,cap->bar,bar,cap->offset,cap->length,virtual_base,&state->mappings[type])) {
        return false;
    }
    return true;
}

static bool map_device_regions(struct virtio_gpu_state *state)
{
    for (uint32_t type = VGPU_PCI_CAP_COMMON; type <= VGPU_PCI_CAP_DEVICE; ++type) {
        if (!map_cap(state, type)) { return false; }
    }
    state->common = (volatile struct vgpu_common_cfg *)state->mappings[VGPU_PCI_CAP_COMMON].pointer;
    state->isr = state->mappings[VGPU_PCI_CAP_ISR].pointer;
    state->device_config = state->mappings[VGPU_PCI_CAP_DEVICE].pointer;
    return true;
}

static uint64_t read_device_features(struct virtio_gpu_state *state)
{
    state->common->device_feature_select = 0;
    memory_barrier();
    uint64_t features = state->common->device_feature;
    state->common->device_feature_select = 1;
    memory_barrier();
    features |= (uint64_t)state->common->device_feature << 32;
    return features;
}

static bool write_driver_features(struct virtio_gpu_state *state, uint64_t features)
{
    state->common->driver_feature_select = 0;
    state->common->driver_feature = (uint32_t)features;
    state->common->driver_feature_select = 1;
    state->common->driver_feature = (uint32_t)(features >> 32);
    memory_barrier();
    return true;
}

static bool allocate_queue_memory(struct virtio_gpu_state *state)
{
    if (!dma_alloc_pages(&state->ring_dma, VGPU_RING_DMA_PAGES) ||
        !dma_alloc_pages(&state->command_dma, VGPU_COMMAND_DMA_PAGES) ||
        !dma_alloc_pages(&state->response_dma, VGPU_RESPONSE_DMA_PAGES)) { return false; }
    if (!dma_device_publish(&state->ring_dma) || !dma_device_publish(&state->command_dma) ||
        !dma_device_publish(&state->response_dma)) { return false; }
    state->descriptors = (volatile struct vgpu_virtq_desc *)state->ring_dma.address;
    state->available = (volatile struct vgpu_virtq_avail *)((uint8_t *)state->ring_dma.address + 32);
    state->used = (volatile struct vgpu_virtq_used *)((uint8_t *)state->ring_dma.address + 40);
    state->available_index = 0;
    state->used_index = 0;
    return true;
}

static bool configure_queue(struct virtio_gpu_state *state)
{
    state->common->queue_select = VGPU_QUEUE_CONTROL;
    memory_barrier();
    if (state->common->num_queues < 1 || state->common->queue_enable != 0 ||
        !vgpu_split_queue_max_valid(state->common->queue_size) ||
        !allocate_queue_memory(state)) { return false; }
    uint64_t relative = (uint64_t)state->common->queue_notify_off * state->notify_multiplier;
    if ((relative & 1) || relative > state->caps[VGPU_PCI_CAP_NOTIFY].length - 2) { return false; }
    state->notify = state->mappings[VGPU_PCI_CAP_NOTIFY].pointer + relative;
    state->common->queue_size = VGPU_QUEUE_SIZE;
    state->common->queue_msix_vector = UINT16_MAX;
    state->common->queue_desc = state->ring_dma.device_address;
    state->common->queue_driver = state->ring_dma.device_address + 32;
    state->common->queue_device = state->ring_dma.device_address + 40;
    memory_barrier();
    state->queue_published = true;
    state->common->queue_enable = 1;
    memory_barrier();
    return state->common->queue_enable == 1;
}

static bool set_device_status(struct virtio_gpu_state *state, uint8_t status)
{
    write_device_status(state, status);
    return state->common->device_status == status;
}

static void fill_header(struct vgpu_ctrl_hdr *header, uint32_t type)
{
    *header = (struct vgpu_ctrl_hdr){.type=type};
}

static bool command_wait_complete(void *context)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    memory_barrier();
    return state->used->idx != state->used_index;
}

static bool issue_command(struct virtio_gpu_state *state, size_t request_length,
                          uint32_t response_type, size_t response_length,
                          uint32_t *device_error)
{
    if (!lifecycle_transport_ready(state) || !state->descriptors ||
        request_length < sizeof(struct vgpu_ctrl_hdr) ||
        request_length > (size_t)state->command_dma.pages * PAGE_SIZE ||
        response_length < sizeof(struct vgpu_ctrl_hdr) ||
        response_length > (size_t)state->response_dma.pages * PAGE_SIZE ||
        state->next_fence == UINT64_MAX) { return false; }
    uint64_t fence_id = state->next_fence++;
    struct vgpu_ctrl_hdr *request = (struct vgpu_ctrl_hdr *)state->command_dma.address;
    request->flags = VGPU_FLAG_FENCE;
    request->fence_id = fence_id;
    request->ctx_id = 0;
    request->ring_idx = 0;
    request->padding[0] = request->padding[1] = request->padding[2] = 0;
    memset(state->response_dma.address, 0, (size_t)state->response_dma.pages * PAGE_SIZE);
    if (state->used->idx != state->used_index) { lifecycle_fail(state); return false; }

    struct vgpu_virtq_desc chain[2];
    if (!vgpu_build_control_chain(chain, state->command_dma.device_address,
                                  (uint32_t)request_length, state->response_dma.device_address,
                                  (uint32_t)((size_t)state->response_dma.pages * PAGE_SIZE))) {
        lifecycle_fail(state);
        return false;
    }
    state->descriptors[0] = chain[0];
    state->descriptors[1] = chain[1];
    state->available->flags = VGPU_AVAIL_F_NO_INTERRUPT;
    state->available->ring[state->available_index % VGPU_QUEUE_SIZE] = 0;
    memory_barrier();
    ++state->available_index;
    state->available->idx = state->available_index;
    memory_barrier();
    *(volatile uint16_t *)state->notify = VGPU_QUEUE_CONTROL;
    memory_barrier();
    if (!wait_ticks_ns(VGPU_COMMAND_TIMEOUT_NS, command_wait_complete, state)) {
        lifecycle_fail(state);
        return false;
    }
    uint16_t device_index = state->used->idx;
    memory_barrier();
    if ((uint16_t)(device_index - state->used_index) != 1) { lifecycle_fail(state); return false; }
    struct vgpu_virtq_used_elem used = state->used->ring[state->used_index % VGPU_QUEUE_SIZE];
    state->used_index = device_index;
    if (used.id != 0 || used.len > (uint32_t)((size_t)state->response_dma.pages * PAGE_SIZE)) {
        lifecycle_fail(state);
        return false;
    }
    if (state->common->device_status & VGPU_STATUS_DEVICE_NEEDS_RESET) {
        lifecycle_fail(state);
        return false;
    }
    uint32_t actual_type = 0;
    enum vgpu_response_result result = vgpu_validate_response(
        state->response_dma.address,
        (size_t)state->response_dma.pages * PAGE_SIZE,
        used.len, response_length, response_type, fence_id, &actual_type);
    if (result == VGPU_RESPONSE_DEVICE_ERROR) {
        if (device_error) { *device_error = actual_type; }
        lifecycle_fail(state);
        return false;
    }
    if (result != VGPU_RESPONSE_OK) { lifecycle_fail(state); return false; }
    if (device_error) { *device_error = 0; }
    return true;
}

static bool command_timeout_status(void *context)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    return state->common && (state->common->device_status & VGPU_STATUS_DEVICE_NEEDS_RESET);
}

static bool resource_create(struct virtio_gpu_state *state, uint32_t *id)
{
    if (!id || state->next_resource_id == UINT32_MAX ||
        state->resource_count >= VGPU_SCRATCH_RESOURCE_COUNT) { return false; }
    uint32_t resource_id = state->next_resource_id++;
    uint32_t format;
    if (!vgpu_display_format(DISPLAY_FORMAT_XRGB8888, &format)) { return false; }
    struct vgpu_resource_create_2d *request = (struct vgpu_resource_create_2d *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_CREATE_2D);
    request->resource_id = resource_id;
    request->format = format;
    request->width = state->width; request->height = state->height;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0)) { return false; }
    state->resources[state->resource_count++] = resource_id;
    *id = resource_id;
    return true;
}

static bool resource_unref(struct virtio_gpu_state *state, uint32_t resource_id)
{
    struct vgpu_resource_unref *request = (struct vgpu_resource_unref *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_UNREF);
    request->resource_id = resource_id;
    return issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                         sizeof(struct vgpu_ctrl_hdr), 0);
}

static void forget_resource(struct virtio_gpu_state *state, uint32_t resource_id)
{
    for (uint32_t i = 0; i < state->resource_count; ++i) {
        if (state->resources[i] == resource_id) {
            --state->resource_count;
            state->resources[i] = state->resources[state->resource_count];
            state->resources[state->resource_count] = 0;
            return;
        }
    }
}

static bool attach_backing(struct virtio_gpu_state *state, uint32_t resource_id,
                           const struct display_submit_request *submit,bool *device_exposed)
{
    if (device_exposed) { *device_exposed=false; }
    if (!submit->page_physical || !submit->page_count ||
        submit->page_count > VGPU_MAX_BACKING_PAGES ||
        !submit->byte_size ||
        submit->page_count != 1u+(submit->byte_size-1u)/PAGE_SIZE ||
        VGPU_ATTACH_REQUEST_MAX_BYTES > (size_t)state->command_dma.pages * PAGE_SIZE) { return false; }
    if (state->backing_dma.ownership!=DMA_OWNERSHIP_NONE || state->backing_dma.count) { return false; }
    for (uint32_t i=0;i<submit->page_count;++i) {
        state->backing_entries[i]=(struct dma_sg_entry){.physical_address=submit->page_physical[i]};
    }
    if (!dma_sg_pin_pages(&state->backing_dma,submit->page_count,UINT64_MAX)) { return false; }
    uint8_t *memory = (uint8_t *)state->command_dma.address;
    struct vgpu_resource_attach_backing *request = (struct vgpu_resource_attach_backing *)memory;
    memset(memory, 0, VGPU_ATTACH_REQUEST_MAX_BYTES);
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_ATTACH_BACKING);
    request->resource_id = resource_id;
    request->nr_entries = submit->page_count;
    struct vgpu_mem_entry *entries = (struct vgpu_mem_entry *)(memory + sizeof(*request));
    for (uint32_t i = 0; i < submit->page_count; ++i) {
        entries[i] = (struct vgpu_mem_entry){
            .addr = state->backing_entries[i].device_address, .length = (uint32_t)PAGE_SIZE
        };
    }
    size_t request_bytes = sizeof(*request) + (size_t)submit->page_count * sizeof(*entries);
    if (!dma_sg_device_publish(&state->backing_dma)) {
        if (state->backing_dma.ownership!=DMA_OWNERSHIP_QUARANTINED) { (void)dma_sg_unpin(&state->backing_dma); }
        return false;
    }
    if (device_exposed) { *device_exposed=true; }
    return issue_command(state, request_bytes, VGPU_RESP_OK_NODATA,
                         sizeof(struct vgpu_ctrl_hdr), 0);
}

static bool transfer_to_host(struct virtio_gpu_state *state, uint32_t resource_id)
{
    struct vgpu_transfer_to_host_2d *request =
        (struct vgpu_transfer_to_host_2d *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_TRANSFER_TO_HOST_2D);
    request->rect.width = state->width; request->rect.height = state->height;
    request->resource_id = resource_id;
    return issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                         sizeof(struct vgpu_ctrl_hdr), 0);
}

static bool set_scanout(struct virtio_gpu_state *state, uint32_t resource_id)
{
    struct vgpu_set_scanout *request = (struct vgpu_set_scanout *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_SET_SCANOUT);
    if (resource_id) {
        request->rect.width = state->width; request->rect.height = state->height;
    }
    request->scanout_id = state->scanout_id;
    request->resource_id = resource_id;
    return issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                         sizeof(struct vgpu_ctrl_hdr), 0);
}

static bool resource_flush(struct virtio_gpu_state *state, uint32_t resource_id)
{
    struct vgpu_resource_flush *request = (struct vgpu_resource_flush *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_FLUSH);
    request->rect.width = state->width; request->rect.height = state->height;
    request->resource_id = resource_id;
    return issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                         sizeof(struct vgpu_ctrl_hdr), 0);
}

static bool detach_backing(struct virtio_gpu_state *state, uint32_t resource_id)
{
    struct vgpu_resource_detach_backing *request =
        (struct vgpu_resource_detach_backing *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_DETACH_BACKING);
    request->resource_id = resource_id;
    return issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                         sizeof(struct vgpu_ctrl_hdr), 0);
}

static int64_t backend_validate_mode(void *context, uint64_t output_handle,
                                     uint64_t mode_handle,
                                     const struct display_mode_spec *mode)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    (void)mode_handle;
    if (!state || !mode || output_handle != state->output_handle ||
        mode->width != state->width || mode->height != state->height ||
        mode->stride != state->stride || mode->format != DISPLAY_FORMAT_XRGB8888) {
        return -DISPLAY_ERR_NOTSUP;
    }
    return 0;
}

static int64_t backend_prepare_buffer(void *context, uint64_t output_handle,
                                      uint32_t width, uint32_t height,
                                      uint32_t stride, uint32_t format,
                                      uint64_t byte_size)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    if (!state || output_handle != state->output_handle || width != state->width ||
        height != state->height || format != DISPLAY_FORMAT_XRGB8888 ||
        stride != state->stride || stride != width * 4u ||
        byte_size != (uint64_t)stride * height ||
        byte_size > DISPLAY_V2_MAX_BUFFER_BYTES) { return -DISPLAY_ERR_NOTSUP; }
    return 0;
}

static int64_t backend_submit(void *context, const struct display_submit_request *submit)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    if (!state || !submit || submit->output_handle != state->output_handle ||
        submit->width != state->width || submit->height != state->height ||
        submit->stride != state->stride || submit->format != DISPLAY_FORMAT_XRGB8888 ||
        submit->stride != submit->width * 4u ||
        submit->byte_size != (uint64_t)submit->stride * submit->height ||
        submit->byte_size > DISPLAY_V2_MAX_BUFFER_BYTES ||
        !submit->page_physical || !submit->page_count ||
        submit->page_count > VGPU_MAX_BACKING_PAGES) { return -DISPLAY_ERR_NOTSUP; }
    if (state->session_handle && state->session_handle != submit->session_handle) {
        return -DISPLAY_ERR_STALE;
    }
    if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE) {
        struct display_backend_completion completion = {
            .session_handle = submit->session_handle,
            .buffer_handle = submit->buffer_handle,
            .mode_generation = submit->mode_generation,
            .sequence = submit->sequence,
            .status = -DISPLAY_ERR_UNCERTAIN,
            .active = false,
            .safe_to_reuse = true
        };
        (void)display_backend_complete(&completion);
        return -DISPLAY_ERR_UNCERTAIN;
    }
    state->session_handle = submit->session_handle;
    uint32_t new_resource = 0;
    bool backing_exposed = false;
    uint64_t old_buffer = state->active_buffer_handle;
    uint32_t old_resource = state->active_resource_id;

    if (!resource_create(state, &new_resource)) { goto uncertain; }
    /* ATTACH_BACKING may make every listed guest page device-accessible. Keep
     * those pages pinned until a fenced DETACH_BACKING succeeds. */
    if (!attach_backing(state, new_resource, submit,&backing_exposed) || !transfer_to_host(state, new_resource) ||
        !set_scanout(state, new_resource) || !resource_flush(state, new_resource) ||
        !detach_backing(state, new_resource)) { goto uncertain; }
    if (!dma_sg_device_complete(&state->backing_dma) || !dma_sg_unpin(&state->backing_dma)) { goto uncertain; }

    /* DETACH_BACKING completion proves this guest allocation is no longer the
     * source for this resource. SET_SCANOUT completion above switches scanout
     * state; neither fence represents physical VBlank. Destroying the prior
     * host resource is tracked separately from releasing its guest pages. */
    state->active_resource_id = new_resource;
    state->active_buffer_handle = submit->buffer_handle;
    if (old_resource && !resource_unref(state, old_resource)) {
        /* The old resource has no guest backing and is no longer selected.
         * Retain its host ID for reset cleanup, but release the detached pages. */
        log_text("VirtIO-GPU: inactive host resource retained until device reset.\n");
    } else if (old_resource) {
        forget_resource(state, old_resource);
    }
    struct display_backend_completion completion = {
        .session_handle = submit->session_handle,
        .buffer_handle = submit->buffer_handle,
        .released_buffer_handle = old_buffer,
        .mode_generation = submit->mode_generation,
        .sequence = submit->sequence,
        .status = 0,
        .active = true,
        .safe_to_reuse = false
    };
    int64_t complete_rc = display_backend_complete(&completion);
    if (complete_rc) { lifecycle_fail(state); return complete_rc; }
    return 0;

uncertain: {
        lifecycle_fail(state);
        if (state->backing_dma.count) { dma_sg_quarantine(&state->backing_dma); }
        struct display_backend_completion completion = {
            .session_handle = submit->session_handle,
            .buffer_handle = submit->buffer_handle,
            .mode_generation = submit->mode_generation,
            .sequence = submit->sequence,
            .status = -DISPLAY_ERR_UNCERTAIN,
            .active = false,
            .safe_to_reuse = !backing_exposed
        };
        (void)display_backend_complete(&completion);
        return -DISPLAY_ERR_UNCERTAIN;
    }
}

static bool issue_display_info(struct virtio_gpu_state *state,
                               struct vgpu_resp_display_info **response,
                               uint32_t num_scanouts)
{
    struct vgpu_ctrl_hdr *request = (struct vgpu_ctrl_hdr *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(request, VGPU_CMD_GET_DISPLAY_INFO);
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_DISPLAY_INFO,
                       sizeof(struct vgpu_resp_display_info), 0)) { return false; }
    *response = (struct vgpu_resp_display_info *)state->response_dma.address;
    return vgpu_validate_display_info(*response, VGPU_DISPLAY_INFO_RESPONSE_BYTES,
                                      state->next_fence - 1, num_scanouts);
}

static bool issue_edid(struct virtio_gpu_state *state, uint32_t scanout,
                       uint32_t *readable_bound_out)
{
    struct vgpu_get_edid *request = (struct vgpu_get_edid *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_GET_EDID);
    request->scanout = scanout;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_EDID,
                       sizeof(struct vgpu_resp_edid), 0)) { return false; }
    struct vgpu_resp_edid *response = (struct vgpu_resp_edid *)state->response_dma.address;
    if (!vgpu_validate_edid(response, VGPU_EDID_RESPONSE_BYTES, state->next_fence - 1)) {
        log_text("VirtIO-GPU EDID rejected; size/padding/extension count: ");
        log_hex("", ((uint64_t)response->size << 32) | response->padding);
        log_text("VirtIO-GPU EDID signature: ");
        log_hex("", *(const uint64_t *)response->edid);
        log_text("VirtIO-GPU EDID checksum byte/block: ");
        log_hex("", ((uint64_t)response->edid[127] << 32) | response->edid[126]);
        return false;
    }
    *readable_bound_out = response->size;
    return true;
}

static bool stable_config(struct virtio_gpu_state *state, struct vgpu_config *config)
{
    volatile struct vgpu_config *device = (volatile struct vgpu_config *)state->device_config;
    for (uint32_t attempt = 0; attempt < 16; ++attempt) {
        uint8_t before = state->common->config_generation;
        memory_barrier();
        config->events_read = device->events_read;
        config->events_clear = device->events_clear;
        config->num_scanouts = device->num_scanouts;
        config->num_capsets = device->num_capsets;
        config->blob_alignment = device->blob_alignment;
        memory_barrier();
        if (before == state->common->config_generation) {
            return config->num_scanouts >= 1 && config->num_scanouts <= VGPU_MAX_SCANOUTS;
        }
    }
    return false;
}

static bool negotiate_and_start(struct virtio_gpu_state *state)
{
    uint16_t command;
    if (!pci_config_read16(state->pci, 4, &command)) { return false; }
    if (!state->pci_command_saved) {
        state->original_pci_command=command;
        state->pci_command_saved=true;
    }
    uint16_t enabled = (uint16_t)(command | PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER |
                                  PCI_COMMAND_INTX_DISABLE);
    if (!pci_config_write16(state->pci, 4, enabled)) { return false; }
    state->pci_command_changed = true;
    state->status_accessible = true;
    if (!reset_device(state)) { return false; }
    state->lifecycle = VGPU_LIFECYCLE_INITIALIZING;
    if (!set_device_status(state, VGPU_STATUS_ACKNOWLEDGE) ||
        !set_device_status(state, VGPU_STATUS_ACKNOWLEDGE | VGPU_STATUS_DRIVER)) { return false; }

    uint64_t offered = read_device_features(state);
    if (!(offered & VIRTIO_F_VERSION_1)) { return false; }
    uint64_t accepted;
    if (!vgpu_negotiate_features(offered, &accepted)) { return false; }
    state->feature_edid = (accepted & VGPU_F_EDID) != 0;
    if (!write_driver_features(state, accepted) ||
        !set_device_status(state, VGPU_STATUS_ACKNOWLEDGE | VGPU_STATUS_DRIVER |
                                  VGPU_STATUS_FEATURES_OK) ||
        !(state->common->device_status & VGPU_STATUS_FEATURES_OK)) { return false; }
    state->common->config_msix_vector = UINT16_MAX;
    if (!configure_queue(state)) { return false; }
    if (!set_device_status(state, VGPU_STATUS_ACKNOWLEDGE | VGPU_STATUS_DRIVER |
                                  VGPU_STATUS_FEATURES_OK | VGPU_STATUS_DRIVER_OK)) { return false; }
    state->lifecycle = VGPU_LIFECYCLE_ACTIVE;
    state->next_fence = 1;
    state->next_resource_id = 1;
    if (command_timeout_status(state)) { lifecycle_fail(state); return false; }
    return true;
}

static bool initialize_output(struct virtio_gpu_state *state, uint32_t *edid_readable_bound)
{
    struct vgpu_config config;
    if (!stable_config(state, &config)) { return false; }
    struct vgpu_resp_display_info *info;
    if (!issue_display_info(state, &info, config.num_scanouts)) { return false; }
    uint32_t scanout = VGPU_MAX_SCANOUTS;
    for (uint32_t i = 0; i < config.num_scanouts; ++i) {
        if (info->scanouts[i].enabled) { scanout = i; break; }
    }
    if (scanout == VGPU_MAX_SCANOUTS) { return false; }
    uint32_t width = info->scanouts[scanout].rect.width;
    uint32_t height = info->scanouts[scanout].rect.height;
    if (!width || width > DISPLAY_V2_MAX_WIDTH || !height || height > DISPLAY_V2_MAX_HEIGHT ||
        width > UINT32_MAX / 4u || (uint64_t)width * height * 4u > DISPLAY_V2_MAX_BUFFER_BYTES) {
        return false;
    }
    state->scanout_id = scanout;
    state->width = width; state->height = height; state->stride = width * 4u;
    log_text("VirtIO-GPU enabled scanout: "); log_hex("width ", width); log_hex("height ", height);
    if (state->feature_edid) {
        if (!issue_edid(state, scanout, edid_readable_bound)) { return false; }
    } else {
        *edid_readable_bound = 0;
    }

    return true;
}

static bool unmap_regions(struct virtio_gpu_state *state)
{
    bool ok = true;
    /* Release borrowed subrange views before mappings that own the leaf PTEs. */
    for (unsigned int borrowed=1; borrowed<=2; ++borrowed) {
        for (uint32_t type = VGPU_PCI_CAP_COMMON; type <= VGPU_PCI_CAP_DEVICE; ++type) {
            struct pci_mapping *mapping=&state->mappings[type];
            if (mapping->active && mapping->borrowed==(borrowed==1) &&
                !pci_unmap_bar(mapping)) { ok = false; }
        }
    }
    if (ok) {
        state->common = 0; state->notify = 0; state->isr = 0; state->device_config = 0;
        state->descriptors = 0; state->available = 0; state->used = 0;
    }
    return ok;
}

static void quarantine_queue_memory(struct virtio_gpu_state *state)
{
    dma_quarantine(&state->response_dma);
    dma_quarantine(&state->command_dma);
    dma_quarantine(&state->ring_dma);
    dma_sg_quarantine(&state->backing_dma);
    state->lifecycle = VGPU_LIFECYCLE_QUARANTINED;
}

static bool gpu_quiesce(uint64_t session_handle)
{
    struct virtio_gpu_state *state = &gpu;
    if (state->session_handle && session_handle && state->session_handle != session_handle) { return false; }
    if ((state->lifecycle == VGPU_LIFECYCLE_NEW ||
         state->lifecycle == VGPU_LIFECYCLE_STOPPED) && !state->status_accessible) {
        if (!unmap_regions(state)) { return false; }
        if (state->pci_command_changed) {
            if (!pci_config_write16(state->pci, 4, state->original_pci_command)) { return false; }
            state->pci_command_changed = false;
        }
        return true;
    }
    if (state->lifecycle == VGPU_LIFECYCLE_ACTIVE) {
        state->lifecycle = VGPU_LIFECYCLE_QUIESCING;
        if (state->active_resource_id && !set_scanout(state, 0)) {
            lifecycle_fail(state);
        }
        if (state->lifecycle == VGPU_LIFECYCLE_QUIESCING) {
            while (state->resource_count) {
                uint32_t resource_id = state->resources[state->resource_count - 1];
                if (!resource_unref(state, resource_id)) { lifecycle_fail(state); break; }
                forget_resource(state, resource_id);
            }
        }
    }
    if (!reset_device(state)) {
        quarantine_queue_memory(state);
        return false;
    }

    if (state->pci.vendor_id) {
        uint16_t command;
        if (!pci_config_read16(state->pci,4,&command) ||
            !pci_config_write16(state->pci,4,(uint16_t)(command&~PCI_COMMAND_BUS_MASTER)) ||
            !pci_config_read16(state->pci,4,&command) || (command&PCI_COMMAND_BUS_MASTER)) {
            quarantine_queue_memory(state);
            return false;
        }
    }

    if (state->backing_dma.count) {
        if (!dma_sg_device_quiesced(&state->backing_dma) || !dma_sg_unpin(&state->backing_dma)) {
            quarantine_queue_memory(state);
            return false;
        }
    }

    bool released = true;
    struct dma_region *regions[]={&state->response_dma,&state->command_dma,&state->ring_dma};
    for (unsigned int i=0;i<3;++i) {
        if (regions[i]->physical && regions[i]->ownership==DMA_OWNERSHIP_DEVICE &&
            !dma_device_quiesced(regions[i])) { released=false; }
    }
    if (released) {
        for (unsigned int i=0;i<3;++i) {
            if (regions[i]->physical && !dma_release(regions[i])) { released=false; }
        }
    }
    if (!released) {
        quarantine_queue_memory(state);
        return false;
    }
    state->status_accessible = false;
    if (!unmap_regions(state)) { lifecycle_fail(state); return false; }
    if (state->pci_command_changed) {
        if (!pci_config_write16(state->pci, 4, state->original_pci_command)) {
            lifecycle_fail(state); return false;
        }
        state->pci_command_changed = false;
    }
    state->lifecycle = VGPU_LIFECYCLE_STOPPED;
    return true;
}

static int64_t backend_quiesce_session(void *context, uint64_t session_handle)
{
    if (context != &gpu || !gpu_quiesce(session_handle)) { return -DISPLAY_ERR_UNCERTAIN; }
    return 0;
}

static const struct display_backend_ops gpu_backend_ops = {
    .validate_mode = backend_validate_mode,
    .prepare_buffer = backend_prepare_buffer,
    .submit = backend_submit,
    .quiesce_session = backend_quiesce_session
};

#ifdef SEYRIX_VGPU_HOST_TEST
void virtio_gpu_driver_host_begin(volatile struct vgpu_common_cfg *common,
                                  volatile uint8_t *notify,
                                  uint32_t width, uint32_t height)
{
    memset(&gpu, 0, sizeof(gpu));
    host_common = common;
    gpu.common = common;
    gpu.notify = notify;
    gpu.mappings[VGPU_PCI_CAP_NOTIFY].pointer = notify;
    gpu.caps[VGPU_PCI_CAP_NOTIFY].length = 2;
    gpu.pci.vendor_id = VGPU_PCI_VENDOR_ID;
    gpu.pci.device_id = VGPU_PCI_DEVICE_ID;
    gpu.pci_command_saved = true;
    gpu.pci_command_changed = true;
    gpu.original_pci_command = 0;
    gpu.status_accessible = true;
    gpu.width = width;
    gpu.height = height;
    gpu.stride = width * 4u;
    gpu.output_handle = UINT64_C(0x5647505500000001);
    gpu.backing_dma.entries = gpu.backing_entries;
    gpu.backing_dma.capacity = VGPU_MAX_BACKING_PAGES;
    common->num_queues = 1;
    common->queue_select = VGPU_QUEUE_CONTROL;
    common->queue_size = VGPU_QUEUE_SIZE;
    common->queue_enable = 0;
    common->device_status = VGPU_STATUS_DRIVER_OK;
}

bool virtio_gpu_driver_host_start(void)
{
    gpu.lifecycle = VGPU_LIFECYCLE_INITIALIZING;
    if (!gpu.common || !configure_queue(&gpu)) { return false; }
    gpu.lifecycle = VGPU_LIFECYCLE_ACTIVE;
    gpu.next_fence = 1;
    gpu.next_resource_id = 1;
    return true;
}

int64_t virtio_gpu_driver_host_submit(const struct display_submit_request *request)
{ return backend_submit(&gpu, request); }

int64_t virtio_gpu_driver_host_quiesce(uint64_t session_handle)
{ return backend_quiesce_session(&gpu, session_handle); }

#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
bool virtio_gpu_driver_host_register_display(uint64_t *output_handle)
{
    if (!output_handle) { return false; }
    struct display_device_spec device = {
        .stable_id = UINT64_C(0x5647505500000042),
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .backend_type = DISPLAY_BACKEND_VIRTIO_GPU,
        .name = "VirtIO-GPU host fault fixture"
    };
    if (display_register_device(&device, &gpu_backend_ops, &gpu, &gpu.device_handle)) {
        return false;
    }
    struct display_output_spec output = {
        .stable_id = device.stable_id ^ 1u,
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .mode_count = 1,
        .modes = {{
            .width = gpu.width,
            .height = gpu.height,
            .stride = gpu.stride,
            .format = DISPLAY_FORMAT_XRGB8888,
            .refresh_num = 0,
            .refresh_den = 0
        }}
    };
    if (display_register_output(gpu.device_handle, &output, &gpu.output_handle)) {
        return false;
    }
    *output_handle = gpu.output_handle;
    return true;
}
#endif

void virtio_gpu_driver_host_snapshot(struct virtio_gpu_driver_host_snapshot *snapshot)
{
    if (!snapshot) { return; }
    *snapshot = (struct virtio_gpu_driver_host_snapshot){
        .lifecycle = gpu.lifecycle,
        .queue_published = gpu.queue_published,
        .ring_ownership = gpu.ring_dma.ownership,
        .command_ownership = gpu.command_dma.ownership,
        .response_ownership = gpu.response_dma.ownership,
        .backing_ownership = gpu.backing_dma.ownership,
        .backing_count = gpu.backing_dma.count,
        .resource_count = gpu.resource_count,
        .ring_physical = gpu.ring_dma.physical,
        .command_physical = gpu.command_dma.physical,
        .response_physical = gpu.response_dma.physical,
        .backing_first_physical = gpu.backing_dma.count ?
                                  gpu.backing_entries[0].physical_address : 0
    };
}
#endif

bool virtio_gpu_test_boot(void)
{
    memset(&gpu, 0, sizeof(gpu));
    gpu.backing_dma.entries=gpu.backing_entries;
    gpu.backing_dma.capacity=VGPU_MAX_BACKING_PAGES;
    if (!qemu_tcg_environment()) {
        log_text("VirtIO-GPU test profile refused: QEMU TCG hypervisor identity is absent.\n");
        return false;
    }
    /* Include the PCI mapping page tables and transport DMA in teardown
     * accounting. VMM retains empty page-table frames after BAR unmapping. */
    uint64_t pmm_before = pmm_free_count();
    uint64_t tables_before = vmm_table_allocations();
    uint64_t dma_before = dma_live_pages();
    uint64_t quarantine_before = dma_quarantined_pages();
    uint64_t mappings_before = pci_bar_mapping_pages();
    pci_enumerate(find_gpu, &gpu);
    if (gpu.lifecycle == VGPU_LIFECYCLE_FAILED || !gpu.pci.vendor_id) {
        log_text("VirtIO-GPU test profile failed PCI discovery.\n");
        (void)gpu_quiesce(0);
        return false;
    }
    gpu.lifecycle = VGPU_LIFECYCLE_DISCOVERED;
    if (!disable_bus_master_for_probe(&gpu)) {
        log_text("VirtIO-GPU test profile could not disable inherited PCI bus mastering.\n");
        (void)gpu_quiesce(0);
        return false;
    }
    if (!parse_pci_capabilities(&gpu)) {
        log_text("VirtIO-GPU test profile rejected the PCI capability chain.\n");
        (void)gpu_quiesce(0);
        return false;
    }
    gpu.lifecycle = VGPU_LIFECYCLE_VALIDATED;
    if (!map_device_regions(&gpu)) {
        log_text("VirtIO-GPU test profile could not map the PCI capability regions.\n");
        (void)gpu_quiesce(0);
        return false;
    }
    gpu.lifecycle = VGPU_LIFECYCLE_ACQUIRED;
    if (!negotiate_and_start(&gpu)) {
        log_text("VirtIO-GPU test profile failed modern transport negotiation or queue setup.\n");
        (void)gpu_quiesce(0);
        return false;
    }
    uint32_t edid_readable_bound = 0;
    if (!gpu.feature_edid || !initialize_output(&gpu, &edid_readable_bound)) {
        log_text("VirtIO-GPU test profile failed display-info or EDID validation.\n");
        (void)gpu_quiesce(0);
        return false;
    }
    log_text("VirtIO-GPU 2D output initialized; EDID response readable bound: ");
    log_hex("", edid_readable_bound);

    struct display_device_spec device = {
        .stable_id = UINT64_C(0x5647505500000000) |
                     ((uint64_t)gpu.pci.bus << 16) |
                     ((uint64_t)gpu.pci.device << 8) | gpu.pci.function,
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .backend_type = DISPLAY_BACKEND_VIRTIO_GPU,
        .name = "VirtIO-GPU 2D"
    };
    if (display_register_device(&device, &gpu_backend_ops, &gpu, &gpu.device_handle)) {
        (void)gpu_quiesce(0);
        return false;
    }
    struct display_output_spec output = {
        .stable_id = device.stable_id ^ ((uint64_t)gpu.scanout_id + 1),
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .mode_count = 1,
        .modes = {{
            .width = gpu.width,
            .height = gpu.height,
            .stride = gpu.stride,
            .format = DISPLAY_FORMAT_XRGB8888,
            .refresh_num = 0,
            .refresh_den = 0
        }}
    };
    if (!output.stable_id || display_register_output(gpu.device_handle, &output, &gpu.output_handle)) {
        (void)gpu_quiesce(0);
        return false;
    }

    int64_t rc = display_virtio_gpu_test_run(gpu.output_handle);
    if (rc) {
        if (gpu.lifecycle == VGPU_LIFECYCLE_ACTIVE) { (void)gpu_quiesce(gpu.session_handle); }
        log_text("VirtIO-GPU Display Core lifecycle test failed.\n");
        return false;
    }
    uint64_t table_delta = vmm_table_allocations() - tables_before;
    if (pmm_free_count() + table_delta != pmm_before ||
        dma_live_pages() != dma_before || dma_quarantined_pages() != quarantine_before ||
        pci_bar_mapping_pages() != mappings_before) {
        log_text("VirtIO-GPU teardown accounting pmm/expected: ");
        log_hex("", pmm_free_count() + table_delta);
        log_hex("expected ", pmm_before);
        log_text("VirtIO-GPU teardown accounting DMA live/quarantined/BAR pages: ");
        log_hex("", dma_live_pages());
        log_hex("quarantined ", dma_quarantined_pages());
        log_hex("BAR ", pci_bar_mapping_pages());
        log_text("VirtIO-GPU test failed PMM, DMA, quarantine, or BAR mapping recovery.\n");
        return false;
    }
    return true;
}
