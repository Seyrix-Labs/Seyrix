#include <seyrix/abi.h>
#include <seyrix/arch.h>
#include <seyrix/boot.h>
#include <seyrix/dma.h>
#include <seyrix/display.h>
#include <seyrix/framebuffer.h>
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
#include <seyrix/virtio_gpu_auth.h>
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
#define VGPU_DRIVER_OUTPUT_COUNT 2u
#define PCI_COMMAND_MEMORY UINT16_C(0x0002)
#define PCI_COMMAND_BUS_MASTER UINT16_C(0x0004)
#define PCI_COMMAND_INTX_DISABLE UINT16_C(0x0400)
#define GPU_FW_CFG_ENABLE "opt/org.seyrix/virtio-gpu/enable"
#define GPU_FW_CFG_RUN_ID "opt/org.seyrix/virtio-gpu/run-id"
#define GPU_FW_CFG_PROFILE "opt/org.seyrix/virtio-gpu/profile"
#define GPU_FW_CFG_AUTH_SCOPE "opt/org.seyrix/virtio-gpu/authorization-scope"
#define GPU_PROFILE_ID "bios-pc-q35-9.2-tcg-rdrand-v2"
#define GPU_EXPECTED_BDF_BUS 0u
#define GPU_EXPECTED_BDF_DEVICE 3u
#define GPU_EXPECTED_VGA_DEVICE 2u
#define GPU_EXPECTED_VGA_VENDOR UINT16_C(0x1234)
#define GPU_EXPECTED_VGA_ID UINT16_C(0x1111)
#define GPU_EXPECTED_VGA_BAR0 UINT64_C(0x00000000fd000000)
#define GPU_EXPECTED_VGA_BAR0_SIZE UINT64_C(0x01000000)
#define GPU_EXPECTED_BAR1 UINT64_C(0x00000000febf1000)
#define GPU_EXPECTED_BAR1_SIZE UINT64_C(0x1000)
#define GPU_EXPECTED_BAR4 UINT64_C(0x00000000fe000000)
#define GPU_EXPECTED_BAR4_SIZE UINT64_C(0x4000)
#define GPU_EXPECTED_FRAMEBUFFER_SIZE UINT64_C(4096000)
#define GPU_EXPECTED_WIDTH 1280u
#define GPU_EXPECTED_HEIGHT 800u
#define GPU_EXPECTED_STRIDE 5120u
#define GPU_GATE_TIMEOUT_NS UINT64_C(30000000000)
#define GPU_SCANOUT_TOKEN_TIMEOUT_NS UINT64_C(30000000000)
#define GPU_TWO_OUTPUT_ACK_DRAIN_NS UINT64_C(100000000)
#define GPU_TEST_RESOURCE_WIDTH 64u
#define GPU_TEST_RESOURCE_HEIGHT 64u
#define GPU_TEST_RESOURCE_PAGES 4u
#define GPU_TEST_RESOURCE_BYTES (GPU_TEST_RESOURCE_WIDTH * GPU_TEST_RESOURCE_HEIGHT * 4u)
#define GPU_TWO_OUTPUT_MAX_TRANSFERS 1u
#define GPU_TWO_OUTPUT_MAX_FLUSHES 1u
#define GPU_TWO_OUTPUT_MAX_SCANOUT_COMMANDS 3u
#define GPU_TWO_OUTPUT_MAX_CLEANUP_ATTEMPTS 2u
#define GPU_AUTH_MAGIC "SYRA"
#define FW_CFG_SELECTOR_PORT UINT16_C(0x510)
#define FW_CFG_DATA_PORT UINT16_C(0x511)
#define FW_CFG_FILE_DIR UINT16_C(0x0019)

_Static_assert(VGPU_MAX_BACKING_PAGES == DISPLAY_V2_MAX_BUFFER_BYTES / PAGE_SIZE,
               "VirtIO-GPU backing ledger covers one ABI v2 maximum buffer");
_Static_assert(VGPU_COMMAND_DMA_PAGES * PAGE_SIZE >= VGPU_ATTACH_REQUEST_MAX_BYTES &&
               (VGPU_COMMAND_DMA_PAGES - 1) * PAGE_SIZE < VGPU_ATTACH_REQUEST_MAX_BYTES,
               "VirtIO-GPU command DMA exactly covers maximum attach request");

struct virtio_gpu_resource_record {
    uint32_t id, width, height, owner_output;
    bool backing_attached;
};

enum two_output_execution_phase {
    TWO_OUTPUT_PHASE_IDLE = 0,
    TWO_OUTPUT_PHASE_CREATED,
    TWO_OUTPUT_PHASE_ATTACHED,
    TWO_OUTPUT_PHASE_TRANSFERRED,
    TWO_OUTPUT_PHASE_SCANOUT_ATTEMPTED,
    TWO_OUTPUT_PHASE_SELECTED,
    TWO_OUTPUT_PHASE_FLUSHED,
    TWO_OUTPUT_PHASE_CLEARED,
    TWO_OUTPUT_PHASE_DETACHED,
    TWO_OUTPUT_PHASE_DESTROYED
};

struct virtio_gpu_output_state {
    uint32_t output_index, scanout_id, x, y, width, height, stride;
    struct virtio_gpu_resource_record resources[VGPU_SCRATCH_RESOURCE_COUNT];
    uint32_t resource_count, active_resource_id;
    uint8_t authorized_successful_transfers, authorized_successful_flushes;
    bool authorized_scanout_selected, two_output_scanout_cleared;
    bool two_output_backing_exposed;
    uint8_t two_output_phase;
    uint64_t resource_bytes;
    struct dma_region two_output_buffer;
    uint32_t two_output_resource_id;
    uint64_t active_buffer_handle, session_handle, output_handle;
    struct dma_sg_entry backing_entries[VGPU_MAX_BACKING_PAGES];
    struct dma_sg_list backing_dma;
    bool discovered, failed, edid_valid;
};

struct virtio_gpu_state {
    struct pci_device pci;
    struct pci_device vga;
    struct pci_bar bars[6];
    struct vgpu_pci_cap caps[5];
    uint32_t notify_multiplier;
    struct pci_mapping mappings[5];
    volatile struct vgpu_common_cfg *common;
    volatile uint8_t *notify;
    volatile uint8_t *isr;
    volatile uint8_t *device_config;
    struct dma_region ring_dma, command_dma, response_dma;
    volatile struct vgpu_virtq_desc *descriptors;
    volatile struct vgpu_virtq_avail *available;
    volatile struct vgpu_virtq_used *used;
    uint16_t available_index, used_index;
    uint16_t original_pci_command;
    uint64_t next_fence;
    uint32_t next_resource_id;
    struct virtio_gpu_output_state outputs[VGPU_DRIVER_OUTPUT_COUNT];
    uint32_t output_count;
    uint32_t last_device_error;
    uint64_t last_completed_fence;
    uint32_t pci_device_count, display_device_count, virtio_device_count;
    uint64_t device_handle;
    enum virtio_gpu_lifecycle lifecycle;
    bool pci_command_saved, pci_command_changed, status_accessible, queue_published;
    bool bar_valid[6], feature_edid;
    /* Sticky after a v2 grant: generic Display Core callbacks stay disabled for this boot. */
    bool scoped_test_active, scanout_preflight_approved;
    bool two_output_v3, two_output_host_preflight_approved;
    bool two_output_execution_active, two_output_cleanup_mode;
    uint32_t scanout_test_resource_id;
    uint32_t scanout_test_output;
    char run_id[33];
    uint16_t requested_protocol_version;
    uint8_t requested_operation;
    uint8_t gate_challenge[32];
    uint64_t gate_challenge_time_ns;
    struct vgpu_auth_claims authorization;
    struct vgpu_auth_session authorization_session;
    struct vgpu_auth_claims mutation_authorization;
    struct vgpu_auth_session mutation_authorization_session;
    uint8_t two_output_command_counts[VGPU_AUTH_TWO_OUTPUT_COUNT][7];
};

static struct virtio_gpu_state gpu;
static atomic_flag gpu_command_gate = ATOMIC_FLAG_INIT;
#ifdef SEYRIX_VGPU_HOST_TEST
static bool host_two_output_cleanup_ack;
static bool host_two_output_start_ack;
static bool host_two_output_commit_ack;
static bool host_two_output_ack_expire_after_start;
static bool host_two_output_commit_duplicate;
static uint8_t host_two_output_start_frame[8u + VGPU_AUTH_SIGNATURE_BYTES];
static uint8_t host_two_output_commit_frame[8u + VGPU_AUTH_SIGNATURE_BYTES];
static const uint8_t host_two_output_test_seed[32] = {
    0x9d,0x61,0xb1,0x9d,0xef,0xfd,0x5a,0x60,0xba,0x84,0x4a,0xf4,0x92,0xec,0x2c,0xc4,
    0x44,0x49,0xc5,0x69,0x7b,0x32,0x69,0x19,0x70,0x3b,0xac,0x03,0x1c,0xae,0x7f,0x60
};
extern void vgpu_auth_host_sign(const uint8_t seed[32], const uint8_t *message,
                                size_t message_bytes, uint8_t signature[64]);
#define VGPU_HOST_UNUSED __attribute__((unused))
#else
#define VGPU_HOST_UNUSED
#endif

static void gpu_command_lock(void)
{
    while (atomic_flag_test_and_set_explicit(&gpu_command_gate, memory_order_acquire)) {
        thread_yield();
    }
}

static void gpu_command_unlock(void)
{
    atomic_flag_clear_explicit(&gpu_command_gate, memory_order_release);
}

static struct virtio_gpu_output_state *output_for_handle(struct virtio_gpu_state *state,
                                                          uint64_t handle)
{
    if (!state || !handle) { return 0; }
    for (uint32_t i = 0; i < VGPU_DRIVER_OUTPUT_COUNT; ++i) {
        if (state->outputs[i].discovered && state->outputs[i].output_handle == handle) {
            return &state->outputs[i];
        }
    }
    return 0;
}

#ifdef SEYRIX_VGPU_HOST_TEST
static volatile struct vgpu_common_cfg *host_common;
static volatile uint8_t *host_notify;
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

static struct virtio_gpu_resource_record *resource_record(
    struct virtio_gpu_output_state *output, uint32_t resource_id);
static bool rect_in_resource(const struct vgpu_rect *rect, uint32_t width,
                             uint32_t height);

static bool authorized_for_resource_ops(const struct virtio_gpu_state *state)
{
    if (state && state->two_output_v3) {
        return state->two_output_host_preflight_approved &&
            state->mutation_authorization_session.accepted &&
            state->mutation_authorization.verifier_result == VGPU_AUTH_RESULT_VERIFIED &&
            state->mutation_authorization.protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
            state->mutation_authorization.operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS;
    }
    return state && state->authorization_session.accepted &&
        state->authorization.verifier_result == VGPU_AUTH_RESULT_VERIFIED &&
        state->authorization.protocol_version == VGPU_AUTH_SCOPED_VERSION &&
        (state->authorization.operation == VGPU_AUTH_OPERATION_GPU_RESOURCE_2D ||
         state->authorization.operation == VGPU_AUTH_OPERATION_GPU_SCANOUT);
}

static bool authorized_for_scanout(const struct virtio_gpu_state *state)
{
    return authorized_for_resource_ops(state) &&
        ((state->two_output_v3 &&
          state->mutation_authorization.operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS) ||
         (!state->two_output_v3 &&
          state->authorization.operation == VGPU_AUTH_OPERATION_GPU_SCANOUT));
}

static bool scanout_stage_authorized(const struct virtio_gpu_state *state)
{
    if (!authorized_for_scanout(state)) { return false; }
    if (state->two_output_v3) { return true; }
#if defined(SEYRIX_VGPU_HOST_TEST) || defined(SEYRIX_VIRTIO_GPU_TEST)
    return true;
#else
    return state->scanout_preflight_approved && state->scanout_test_resource_id;
#endif
}

static uint32_t two_output_command_bit(uint32_t command, uint32_t *index_out)
{
    uint32_t index;
    switch (command) {
    case VGPU_CMD_RESOURCE_CREATE_2D: index = 0; break;
    case VGPU_CMD_RESOURCE_ATTACH_BACKING: index = 1; break;
    case VGPU_CMD_TRANSFER_TO_HOST_2D: index = 2; break;
    case VGPU_CMD_RESOURCE_FLUSH: index = 3; break;
    case VGPU_CMD_SET_SCANOUT: index = 4; break;
    case VGPU_CMD_RESOURCE_DETACH_BACKING: index = 5; break;
    case VGPU_CMD_RESOURCE_UNREF: index = 6; break;
    default: return 0;
    }
    if (index_out) { *index_out = index; }
    return UINT32_C(1) << index;
}

static bool two_output_grant_fresh(const struct virtio_gpu_state *state)
{
    uint64_t now = kernel_time_ns();
    if (!state || now < state->gate_challenge_time_ns) { return false; }
    return (now - state->gate_challenge_time_ns) <=
        (uint64_t)state->mutation_authorization.two_output.max_age_ms * UINT64_C(1000000);
}

static bool two_output_command_authorized(struct virtio_gpu_state *state,
                                          uint32_t command, uint32_t output_index,
                                          size_t request_length)
{
    uint32_t command_index = 0;
    uint32_t command_bit = two_output_command_bit(command, &command_index);
    struct vgpu_ctrl_hdr *header;
    if (!command_bit || !state || !state->two_output_execution_active ||
        output_index >= VGPU_AUTH_TWO_OUTPUT_COUNT ||
        !authorized_for_resource_ops(state) ||
        !(state->mutation_authorization.two_output.command_mask & command_bit)) {
        return false;
    }
    header = (struct vgpu_ctrl_hdr *)state->command_dma.address;
    const struct vgpu_auth_two_output_claim *scope =
        &state->mutation_authorization.two_output;
    switch (command) {
    case VGPU_CMD_RESOURCE_CREATE_2D:
        if (request_length != sizeof(struct vgpu_resource_create_2d) ||
            state->outputs[output_index].two_output_phase != TWO_OUTPUT_PHASE_IDLE) {
            return false;
        }
        break;
    case VGPU_CMD_RESOURCE_ATTACH_BACKING: {
        if (request_length < sizeof(struct vgpu_resource_attach_backing)) { return false; }
        const struct vgpu_resource_attach_backing *request =
            (const struct vgpu_resource_attach_backing *)header;
        if (request->nr_entries > scope->per_output_max_pages[output_index] ||
            request_length != sizeof(*request) +
                (size_t)request->nr_entries * sizeof(struct vgpu_mem_entry) ||
            state->outputs[output_index].two_output_phase != TWO_OUTPUT_PHASE_CREATED) {
            return false;
        }
        break;
    }
    case VGPU_CMD_TRANSFER_TO_HOST_2D:
        if (request_length != sizeof(struct vgpu_transfer_to_host_2d) ||
            state->outputs[output_index].two_output_phase != TWO_OUTPUT_PHASE_ATTACHED) {
            return false;
        }
        break;
    case VGPU_CMD_RESOURCE_FLUSH:
        if (request_length != sizeof(struct vgpu_resource_flush) ||
            state->outputs[output_index].two_output_phase != TWO_OUTPUT_PHASE_SELECTED) {
            return false;
        }
        break;
    case VGPU_CMD_SET_SCANOUT:
        if (request_length != sizeof(struct vgpu_set_scanout)) { return false; }
        break;
    case VGPU_CMD_RESOURCE_DETACH_BACKING:
        if (request_length != sizeof(struct vgpu_resource_detach_backing)) { return false; }
        break;
    case VGPU_CMD_RESOURCE_UNREF:
        if (request_length != sizeof(struct vgpu_resource_unref)) { return false; }
        break;
    default:
        return false;
    }
    bool cleanup_after_expiry = command == VGPU_CMD_RESOURCE_DETACH_BACKING ||
        command == VGPU_CMD_RESOURCE_UNREF ||
        (command == VGPU_CMD_SET_SCANOUT &&
         ((struct vgpu_set_scanout *)header)->resource_id == 0);
    if (!two_output_grant_fresh(state) && !cleanup_after_expiry) { return false; }
    const uint8_t per_output_limits[7] = {
        (uint8_t)scope->per_output_max_resources[output_index],
        (uint8_t)scope->per_output_max_resources[output_index],
        GPU_TWO_OUTPUT_MAX_TRANSFERS, GPU_TWO_OUTPUT_MAX_FLUSHES,
        GPU_TWO_OUTPUT_MAX_SCANOUT_COMMANDS,
        GPU_TWO_OUTPUT_MAX_CLEANUP_ATTEMPTS,
        GPU_TWO_OUTPUT_MAX_CLEANUP_ATTEMPTS
    };
    if (state->two_output_command_counts[output_index][command_index] >=
        per_output_limits[command_index]) { return false; }

    struct virtio_gpu_output_state *output = &state->outputs[output_index];
    if (!output->discovered || output->failed ||
        output->scanout_id != scope->scanout_ids[output_index]) { return false; }

    switch (command) {
    case VGPU_CMD_RESOURCE_CREATE_2D: {
        struct vgpu_resource_create_2d *request = (struct vgpu_resource_create_2d *)header;
        uint32_t total_resources = state->outputs[0].resource_count + state->outputs[1].resource_count;
        uint64_t total_bytes = state->outputs[0].resource_bytes + state->outputs[1].resource_bytes;
        uint32_t total_pages = total_resources * scope->per_output_max_pages[0];
        if (request->format != scope->resource_format ||
            request->width != GPU_TEST_RESOURCE_WIDTH ||
            request->height != GPU_TEST_RESOURCE_HEIGHT ||
            output->resource_count >= scope->per_output_max_resources[output_index] ||
            output->resource_bytes > scope->per_output_max_bytes[output_index] - GPU_TEST_RESOURCE_BYTES ||
            total_resources >= scope->aggregate_max_resources ||
            total_bytes > scope->aggregate_max_bytes - GPU_TEST_RESOURCE_BYTES ||
            total_pages > scope->aggregate_max_pages - scope->per_output_max_pages[output_index]) {
            return false;
        }
        break;
    }
    case VGPU_CMD_RESOURCE_ATTACH_BACKING: {
        struct vgpu_resource_attach_backing *request =
            (struct vgpu_resource_attach_backing *)header;
        struct virtio_gpu_resource_record *resource = resource_record(output, request->resource_id);
        if (!resource || resource->backing_attached ||
            resource->width != GPU_TEST_RESOURCE_WIDTH ||
            resource->height != GPU_TEST_RESOURCE_HEIGHT || request->nr_entries !=
                scope->per_output_max_pages[output_index]) { return false; }
        break;
    }
    case VGPU_CMD_TRANSFER_TO_HOST_2D:
    case VGPU_CMD_RESOURCE_FLUSH: {
        uint32_t resource_id;
        struct vgpu_rect *rect;
        if (command == VGPU_CMD_TRANSFER_TO_HOST_2D) {
            struct vgpu_transfer_to_host_2d *request =
                (struct vgpu_transfer_to_host_2d *)header;
            resource_id = request->resource_id;
            rect = &request->rect;
        } else {
            struct vgpu_resource_flush *request =
                (struct vgpu_resource_flush *)header;
            resource_id = request->resource_id;
            rect = &request->rect;
        }
        struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
        if (!resource || !resource->backing_attached ||
            resource->width != GPU_TEST_RESOURCE_WIDTH ||
            resource->height != GPU_TEST_RESOURCE_HEIGHT ||
            !rect_in_resource(rect, resource->width, resource->height) ||
            rect->x != 0 || rect->y != 0 ||
            rect->width != GPU_TEST_RESOURCE_WIDTH ||
            rect->height != GPU_TEST_RESOURCE_HEIGHT) { return false; }
        break;
    }
    case VGPU_CMD_SET_SCANOUT: {
        struct vgpu_set_scanout *request = (struct vgpu_set_scanout *)header;
        bool expired = !two_output_grant_fresh(state);
        if (request->scanout_id != scope->scanout_ids[output_index]) { return false; }
        if (request->resource_id) {
            if (expired || output->active_resource_id || output->authorized_scanout_selected ||
                output->two_output_phase != TWO_OUTPUT_PHASE_TRANSFERRED ||
                !output->authorized_successful_transfers) { return false; }
            struct virtio_gpu_resource_record *resource =
                resource_record(output, request->resource_id);
            if (!resource || !resource->backing_attached ||
                request->resource_id != output->two_output_resource_id ||
                resource->width != GPU_TEST_RESOURCE_WIDTH ||
                resource->height != GPU_TEST_RESOURCE_HEIGHT ||
                request->rect.x || request->rect.y ||
                request->rect.width != GPU_TEST_RESOURCE_WIDTH ||
                request->rect.height != GPU_TEST_RESOURCE_HEIGHT) { return false; }
            output->two_output_phase = TWO_OUTPUT_PHASE_SCANOUT_ATTEMPTED;
        } else if ((!output->active_resource_id && !output->authorized_scanout_selected) ||
                   request->rect.x || request->rect.y || request->rect.width ||
                   request->rect.height ||
                   !state->two_output_cleanup_mode ||
                   (output->two_output_phase != TWO_OUTPUT_PHASE_SCANOUT_ATTEMPTED &&
                    output->two_output_phase != TWO_OUTPUT_PHASE_SELECTED &&
                    output->two_output_phase != TWO_OUTPUT_PHASE_FLUSHED)) {
            return false;
        }
        break;
    }
    case VGPU_CMD_RESOURCE_DETACH_BACKING: {
        struct vgpu_resource_detach_backing *request =
            (struct vgpu_resource_detach_backing *)header;
        struct virtio_gpu_resource_record *resource = resource_record(output, request->resource_id);
        if (!resource || !resource->backing_attached || output->active_resource_id ||
            (!state->two_output_cleanup_mode &&
             output->two_output_phase != TWO_OUTPUT_PHASE_CLEARED) ||
            (state->two_output_cleanup_mode &&
             output->two_output_phase != TWO_OUTPUT_PHASE_CREATED &&
             output->two_output_phase != TWO_OUTPUT_PHASE_ATTACHED &&
             output->two_output_phase != TWO_OUTPUT_PHASE_TRANSFERRED &&
             output->two_output_phase != TWO_OUTPUT_PHASE_CLEARED)) { return false; }
        break;
    }
    case VGPU_CMD_RESOURCE_UNREF: {
        struct vgpu_resource_unref *request = (struct vgpu_resource_unref *)header;
        struct virtio_gpu_resource_record *resource = resource_record(output, request->resource_id);
        if (!resource || resource->backing_attached || output->active_resource_id ||
            (!state->two_output_cleanup_mode &&
             output->two_output_phase != TWO_OUTPUT_PHASE_DETACHED) ||
            (state->two_output_cleanup_mode &&
             output->two_output_phase != TWO_OUTPUT_PHASE_CREATED &&
             output->two_output_phase != TWO_OUTPUT_PHASE_DETACHED)) { return false; }
        break;
    }
    default:
        return false;
    }
    if (command == VGPU_CMD_SET_SCANOUT &&
        ((struct vgpu_set_scanout *)header)->resource_id != 0) {
        /* Consume the one selection before submission so even a failed device
         * response cannot turn the retry budget into a second presentation. */
        output->authorized_scanout_selected = true;
        output->two_output_scanout_cleared = false;
    }
    ++state->two_output_command_counts[output_index][command_index];
    return true;
}

#ifdef SEYRIX_VGPU_HOST_TEST
static void host_two_output_gate_state_init(struct virtio_gpu_state *state,
                                            struct vgpu_set_scanout *request)
{
    memset(state, 0, sizeof(*state));
    memset(request, 0, sizeof(*request));
    state->two_output_v3 = true;
    state->two_output_host_preflight_approved = true;
    state->two_output_execution_active = true;
    state->two_output_cleanup_mode = true;
    state->gate_challenge_time_ns = kernel_time_ns();
    state->mutation_authorization_session.accepted = true;
    state->mutation_authorization.verifier_result = VGPU_AUTH_RESULT_VERIFIED;
    state->mutation_authorization.protocol_version = VGPU_AUTH_TWO_OUTPUT_VERSION;
    state->mutation_authorization.operation = VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS;
    state->mutation_authorization.two_output.max_age_ms = VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS;
    state->mutation_authorization.two_output.scanout_ids[0] = 0;
    state->mutation_authorization.two_output.command_mask = (UINT32_C(1) << 3) |
        (UINT32_C(1) << 4);
    state->command_dma.address = (uint8_t *)request;
    state->outputs[0].discovered = true;
    state->outputs[0].scanout_id = 0;
    state->outputs[0].resource_count = 1;
    state->outputs[0].resources[0] = (struct virtio_gpu_resource_record){
        .id = 1, .width = GPU_TEST_RESOURCE_WIDTH, .height = GPU_TEST_RESOURCE_HEIGHT,
        .owner_output = 0, .backing_attached = true
    };
    state->outputs[0].two_output_resource_id = 1;
    state->outputs[0].two_output_phase = TWO_OUTPUT_PHASE_TRANSFERRED;
    state->outputs[0].authorized_successful_transfers = 1;
    *request = (struct vgpu_set_scanout){
        .scanout_id = 0, .resource_id = 1,
        .rect = {0, 0, GPU_TEST_RESOURCE_WIDTH, GPU_TEST_RESOURCE_HEIGHT}
    };
}

__declspec(dllexport) int virtio_gpu_driver_host_two_output_gate_validate(void)
{
    static struct virtio_gpu_state state;
    static struct vgpu_set_scanout request;
    static struct vgpu_resource_flush flush;

    /* A completed transfer is sufficient for selection; flush can follow it. */
    host_two_output_gate_state_init(&state, &request);
    state.outputs[0].authorized_successful_transfers = 0;
    if (two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request)) ||
        state.outputs[0].authorized_scanout_selected ||
        state.two_output_command_counts[0][4] != 0) { return __LINE__; }
    host_two_output_gate_state_init(&state, &request);
    if (!two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request)) ||
        !state.outputs[0].authorized_scanout_selected ||
        state.two_output_command_counts[0][4] != 1) { return __LINE__; }
    state.outputs[0].two_output_phase = TWO_OUTPUT_PHASE_SELECTED;
    memset(&flush, 0, sizeof(flush));
    flush.resource_id = 1;
    flush.rect = (struct vgpu_rect){0, 0, GPU_TEST_RESOURCE_WIDTH, GPU_TEST_RESOURCE_HEIGHT};
    state.command_dma.address = (uint8_t *)&flush;
    if (!two_output_command_authorized(&state, VGPU_CMD_RESOURCE_FLUSH, 0, sizeof(flush))) {
        return __LINE__;
    }
    if (two_output_command_authorized(&state, VGPU_CMD_RESOURCE_FLUSH, 0, sizeof(flush)) ||
        state.two_output_command_counts[0][3] != 1) { return __LINE__; }
    state.command_dma.address = (uint8_t *)&request;

    /* A successful clear cannot reset the one-selection latch. */
    state.outputs[0].active_resource_id = 1;
    request.resource_id = 0;
    memset(&request.rect, 0, sizeof(request.rect));
    if (!two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request))) {
        return __LINE__;
    }
    state.outputs[0].active_resource_id = 0;
    request.resource_id = 1;
    request.rect = (struct vgpu_rect){0, 0, GPU_TEST_RESOURCE_WIDTH, GPU_TEST_RESOURCE_HEIGHT};
    if (two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request)) ||
        state.two_output_command_counts[0][4] != 2) { return __LINE__; }

    /* One selection plus two bounded clear retries fits the command cap. */
    host_two_output_gate_state_init(&state, &request);
    if (!two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request))) {
        return __LINE__;
    }
    state.outputs[0].active_resource_id = 1;
    request.resource_id = 0;
    memset(&request.rect, 0, sizeof(request.rect));
    if (!two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request)) ||
        !two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request)) ||
        two_output_command_authorized(&state, VGPU_CMD_SET_SCANOUT, 0, sizeof(request)) ||
        state.two_output_command_counts[0][4] != GPU_TWO_OUTPUT_MAX_SCANOUT_COMMANDS) {
        return __LINE__;
    }
    return 0;
}
#endif

static bool command_authorized(struct virtio_gpu_state *state, uint32_t command,
                               uint32_t output_index, size_t request_length)
{
    switch (command) {
    case VGPU_CMD_GET_DISPLAY_INFO:
    case VGPU_CMD_GET_EDID:
        if (state && state->two_output_v3) {
            return (state->authorization_session.accepted &&
                    state->authorization.protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
                    state->authorization.operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY) ||
                   (state->mutation_authorization_session.accepted &&
                    state->mutation_authorization.protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
                    state->mutation_authorization.operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS);
        }
        return state && state->authorization_session.accepted &&
            state->authorization.verifier_result == VGPU_AUTH_RESULT_VERIFIED &&
            ((state->authorization.protocol_version == VGPU_AUTH_VERSION &&
              state->authorization.operation == VGPU_AUTH_OPERATION_GPU_INIT_2D) ||
             (state->authorization.protocol_version == VGPU_AUTH_SCOPED_VERSION &&
              (state->authorization.operation == VGPU_AUTH_OPERATION_GPU_RESOURCE_2D ||
               state->authorization.operation == VGPU_AUTH_OPERATION_GPU_SCANOUT)));
    case VGPU_CMD_RESOURCE_CREATE_2D:
    case VGPU_CMD_RESOURCE_UNREF:
    case VGPU_CMD_RESOURCE_ATTACH_BACKING:
    case VGPU_CMD_RESOURCE_DETACH_BACKING:
    case VGPU_CMD_TRANSFER_TO_HOST_2D:
    case VGPU_CMD_RESOURCE_FLUSH:
        if (state && state->two_output_v3) {
            return two_output_command_authorized(state, command, output_index, request_length);
        }
        return authorized_for_resource_ops(state);
    case VGPU_CMD_SET_SCANOUT:
        if (state && state->two_output_v3) {
            return two_output_command_authorized(state, command, output_index, request_length) &&
                authorized_for_scanout(state);
        }
        return scanout_stage_authorized(state);
    default:
        return false;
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
    for (uint32_t i = 0; i < VGPU_DRIVER_OUTPUT_COUNT; ++i) {
        struct virtio_gpu_output_state *output = &state->outputs[i];
        output->resource_count = 0;
        output->resource_bytes = 0;
        memset(output->resources, 0, sizeof(output->resources));
        output->active_resource_id = 0;
        output->active_buffer_handle = 0;
        output->session_handle = 0;
        output->failed = true;
    }
    state->last_device_error = 0;
    state->scanout_preflight_approved = false;
    state->scanout_test_resource_id = 0;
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
    ++state->pci_device_count;
    if (device.vendor_id == GPU_EXPECTED_VGA_VENDOR && device.device_id == GPU_EXPECTED_VGA_ID) {
        if (state->vga.vendor_id) { lifecycle_fail(state); return false; }
        state->vga = device;
    }
    if (device.class_code == 0x03) { ++state->display_device_count; }
    if (device.vendor_id == UINT16_C(0x1af4)) { ++state->virtio_device_count; }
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
                          uint32_t *device_error, uint32_t output_index)
{
    state->last_device_error = 0;
    if (device_error) { *device_error = 0; }
    if (!lifecycle_transport_ready(state) || !state->descriptors ||
        request_length < sizeof(struct vgpu_ctrl_hdr) ||
        request_length > (size_t)state->command_dma.pages * PAGE_SIZE ||
        response_length < sizeof(struct vgpu_ctrl_hdr) ||
        response_length > (size_t)state->response_dma.pages * PAGE_SIZE ||
        state->next_fence == UINT64_MAX) { return false; }
    struct vgpu_ctrl_hdr *request = (struct vgpu_ctrl_hdr *)state->command_dma.address;
    if (!command_authorized(state, request->type, output_index, request_length)) { return false; }
    uint64_t fence_id = state->next_fence++;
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
        state->last_device_error = actual_type;
        return false;
    }
    if (result != VGPU_RESPONSE_OK) { lifecycle_fail(state); return false; }
    state->last_completed_fence = fence_id;
    if (device_error) { *device_error = 0; }
    return true;
}

static bool command_timeout_status(void *context)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    return state->common && (state->common->device_status & VGPU_STATUS_DEVICE_NEEDS_RESET);
}

static bool valid_resource_extent(uint32_t width, uint32_t height)
{
    return width && width <= DISPLAY_V2_MAX_WIDTH && height &&
        height <= DISPLAY_V2_MAX_HEIGHT && width <= UINT32_MAX / 4u &&
        (uint64_t)width * height * 4u <= DISPLAY_V2_MAX_BUFFER_BYTES;
}

static bool rect_in_resource(const struct vgpu_rect *rect, uint32_t width,
                             uint32_t height)
{
    return rect && rect->width && rect->height && rect->x < width && rect->y < height &&
        rect->width <= width - rect->x && rect->height <= height - rect->y;
}

static bool resource_create(struct virtio_gpu_state *state,
                            struct virtio_gpu_output_state *output, uint32_t *id,
                            uint32_t width, uint32_t height)
{
    if (!valid_resource_extent(width, height)) { return false; }
    uint64_t bytes = (uint64_t)width * height * 4u;
    if (!state || !output || !id || state->next_resource_id == UINT32_MAX ||
        output->resource_count >= VGPU_SCRATCH_RESOURCE_COUNT ||
        bytes > DISPLAY_V2_MAX_OUTPUT_BYTES ||
        output->resource_bytes > DISPLAY_V2_MAX_OUTPUT_BYTES - bytes) { return false; }
    uint32_t resource_id = state->next_resource_id++;
    uint32_t format;
    if (!vgpu_display_format(DISPLAY_FORMAT_XRGB8888, &format)) { return false; }
    struct vgpu_resource_create_2d *request = (struct vgpu_resource_create_2d *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_CREATE_2D);
    request->resource_id = resource_id;
    request->format = format;
    request->width = width; request->height = height;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0, output->output_index)) { return false; }
    output->resources[output->resource_count++] = (struct virtio_gpu_resource_record){
        .id = resource_id, .width = width, .height = height,
        .owner_output = output->output_index
    };
    output->resource_bytes += bytes;
    if (state->two_output_v3) {
        output->two_output_phase = TWO_OUTPUT_PHASE_CREATED;
        output->two_output_resource_id = resource_id;
    }
    *id = resource_id;
    return true;
}

static struct virtio_gpu_resource_record *resource_record(
    struct virtio_gpu_output_state *output, uint32_t resource_id)
{
    if (!output || !resource_id) { return 0; }
    for (uint32_t i = 0; i < output->resource_count; ++i) {
        if (output->resources[i].id == resource_id &&
            output->resources[i].owner_output == output->output_index) {
            return &output->resources[i];
        }
    }
    return 0;
}

static bool resource_unref(struct virtio_gpu_state *state,
                           struct virtio_gpu_output_state *output, uint32_t resource_id)
{
    struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
    if (!resource || resource->backing_attached || output->active_resource_id == resource_id) {
        return false;
    }
    struct vgpu_resource_unref *request = (struct vgpu_resource_unref *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_UNREF);
    request->resource_id = resource_id;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0, output->output_index)) { return false; }
    if (state->two_output_v3) { output->two_output_phase = TWO_OUTPUT_PHASE_DESTROYED; }
    return true;
}

static void forget_resource(struct virtio_gpu_output_state *output, uint32_t resource_id)
{
    for (uint32_t i = 0; i < output->resource_count; ++i) {
        if (output->resources[i].id == resource_id &&
            output->resources[i].owner_output == output->output_index) {
            uint64_t bytes = (uint64_t)output->resources[i].width *
                             output->resources[i].height * 4u;
            output->resource_bytes = output->resource_bytes >= bytes ?
                                     output->resource_bytes - bytes : 0;
            --output->resource_count;
            output->resources[i] = output->resources[output->resource_count];
            output->resources[output->resource_count] = (struct virtio_gpu_resource_record){0};
            return;
        }
    }
}

static bool attach_backing(struct virtio_gpu_state *state,
                           struct virtio_gpu_output_state *output, uint32_t resource_id,
                           const struct display_submit_request *submit,
                           bool *device_exposed)
{
    struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
    if (device_exposed) { *device_exposed=false; }
    if (!resource || resource->backing_attached || !submit || !submit->page_physical ||
        submit->width != resource->width || submit->height != resource->height ||
        !valid_resource_extent(submit->width, submit->height) ||
        submit->format != DISPLAY_FORMAT_XRGB8888 ||
        submit->width > UINT32_MAX / 4u || submit->stride != submit->width * 4u ||
        submit->byte_size != (uint64_t)submit->stride * submit->height ||
        submit->byte_size > DISPLAY_V2_MAX_BUFFER_BYTES || !submit->page_count ||
        submit->page_count > VGPU_MAX_BACKING_PAGES ||
        submit->page_count != 1u + (submit->byte_size - 1u) / PAGE_SIZE ||
        VGPU_ATTACH_REQUEST_MAX_BYTES > (size_t)state->command_dma.pages * PAGE_SIZE) { return false; }
    if (output->backing_dma.ownership != DMA_OWNERSHIP_NONE || output->backing_dma.count) { return false; }
    for (uint32_t i=0;i<submit->page_count;++i) {
        if (!submit->page_physical[i] ||
            (submit->page_physical[i] & (PAGE_SIZE - 1u)) ||
            submit->page_physical[i] > UINT64_MAX - PAGE_SIZE) { return false; }
        output->backing_entries[i]=(struct dma_sg_entry){.physical_address=submit->page_physical[i]};
    }
    if (!dma_sg_pin_pages(&output->backing_dma,submit->page_count,UINT64_MAX)) { return false; }
    uint8_t *memory = (uint8_t *)state->command_dma.address;
    struct vgpu_resource_attach_backing *request = (struct vgpu_resource_attach_backing *)memory;
    memset(memory, 0, VGPU_ATTACH_REQUEST_MAX_BYTES);
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_ATTACH_BACKING);
    request->resource_id = resource_id;
    request->nr_entries = submit->page_count;
    struct vgpu_mem_entry *entries = (struct vgpu_mem_entry *)(memory + sizeof(*request));
    for (uint32_t i = 0; i < submit->page_count; ++i) {
        entries[i] = (struct vgpu_mem_entry){
            .addr = output->backing_entries[i].device_address, .length = (uint32_t)PAGE_SIZE
        };
    }
    size_t request_bytes = sizeof(*request) + (size_t)submit->page_count * sizeof(*entries);
    if (!dma_sg_device_publish(&output->backing_dma)) {
        if (output->backing_dma.ownership != DMA_OWNERSHIP_QUARANTINED) {
            (void)dma_sg_unpin(&output->backing_dma);
        }
        return false;
    }
    if (device_exposed) { *device_exposed=true; }
    if (!issue_command(state, request_bytes, VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0, output->output_index)) {
        /* Publication means the device may have observed the SG table even if
         * the attach response failed. Retain conservative ownership until a
         * confirmed detach or device reset proves it is safe to release. */
        if (state->two_output_v3 && device_exposed && *device_exposed) {
            resource->backing_attached = true;
        }
        return false;
    }
    resource->backing_attached = true;
    if (state->two_output_v3) { output->two_output_phase = TWO_OUTPUT_PHASE_ATTACHED; }
    return true;
}

static bool transfer_to_host(struct virtio_gpu_state *state,
                             struct virtio_gpu_output_state *output, uint32_t resource_id,
                             uint32_t width, uint32_t height,
                             const struct vgpu_rect *rect)
{
    struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
    if (!resource || !resource->backing_attached || resource->width != width ||
        resource->height != height || !valid_resource_extent(width, height) ||
        !rect_in_resource(rect, width, height)) { return false; }
    struct vgpu_transfer_to_host_2d *request =
        (struct vgpu_transfer_to_host_2d *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_TRANSFER_TO_HOST_2D);
    request->rect = *rect;
    request->resource_id = resource_id;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0, output->output_index)) { return false; }
    if (state->two_output_v3 && output->authorized_successful_transfers < UINT8_MAX) {
        ++output->authorized_successful_transfers;
        output->two_output_phase = TWO_OUTPUT_PHASE_TRANSFERRED;
    }
    return true;
}

static bool set_scanout(struct virtio_gpu_state *state,
                        struct virtio_gpu_output_state *output, uint32_t resource_id,
                        const struct vgpu_rect *rect)
{
    struct virtio_gpu_resource_record *resource = resource_id ? resource_record(output, resource_id) : 0;
    if (!output || !scanout_stage_authorized(state) ||
        (resource_id && (!resource || !resource->backing_attached ||
                         !rect_in_resource(rect, resource->width, resource->height)))) {
        return false;
    }
#if !defined(SEYRIX_VGPU_HOST_TEST) && !defined(SEYRIX_VIRTIO_GPU_TEST)
    if (state->two_output_v3) {
        if ((resource_id && (resource_id != output->two_output_resource_id ||
                             output->two_output_phase != TWO_OUTPUT_PHASE_TRANSFERRED)) ||
            (!resource_id && (!output->authorized_scanout_selected ||
                              (output->two_output_phase != TWO_OUTPUT_PHASE_SCANOUT_ATTEMPTED &&
                               output->two_output_phase != TWO_OUTPUT_PHASE_SELECTED &&
                               output->two_output_phase != TWO_OUTPUT_PHASE_FLUSHED)))) {
            return false;
        }
    } else if ((resource_id && (resource_id != state->scanout_test_resource_id ||
                                (uint32_t)(output - state->outputs) != state->scanout_test_output)) ||
               (!resource_id && (!output->active_resource_id ||
                                 output->active_resource_id != state->scanout_test_resource_id ||
                                 (uint32_t)(output - state->outputs) != state->scanout_test_output))) {
        return false;
    }
#endif
    struct vgpu_set_scanout *request = (struct vgpu_set_scanout *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_SET_SCANOUT);
    if (resource_id) {
        request->rect = *rect;
    }
    request->scanout_id = output->scanout_id;
    request->resource_id = resource_id;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0, output->output_index)) { return false; }
    output->active_resource_id = resource_id;
    if (state->two_output_v3) {
        if (resource_id) {
            output->two_output_phase = TWO_OUTPUT_PHASE_SELECTED;
            output->two_output_scanout_cleared = false;
        } else {
            output->two_output_phase = TWO_OUTPUT_PHASE_CLEARED;
            output->two_output_scanout_cleared = true;
        }
    }
    return true;
}

static bool resource_flush(struct virtio_gpu_state *state,
                           struct virtio_gpu_output_state *output, uint32_t resource_id,
                           uint32_t width, uint32_t height,
                           const struct vgpu_rect *rect)
{
    struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
    if (!resource || !resource->backing_attached || resource->width != width ||
        resource->height != height || !valid_resource_extent(width, height) ||
        !rect_in_resource(rect, width, height)) { return false; }
    struct vgpu_resource_flush *request = (struct vgpu_resource_flush *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_FLUSH);
    request->rect = *rect;
    request->resource_id = resource_id;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0, output->output_index)) { return false; }
    if (state->two_output_v3 && output->authorized_successful_flushes < UINT8_MAX) {
        ++output->authorized_successful_flushes;
        output->two_output_phase = TWO_OUTPUT_PHASE_FLUSHED;
    }
    return true;
}

static bool detach_backing(struct virtio_gpu_state *state,
                           struct virtio_gpu_output_state *output, uint32_t resource_id)
{
    struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
    if (!resource || !resource->backing_attached) {
        return false;
    }
    struct vgpu_resource_detach_backing *request =
        (struct vgpu_resource_detach_backing *)state->command_dma.address;
    memset(request, 0, sizeof(*request));
    fill_header(&request->hdr, VGPU_CMD_RESOURCE_DETACH_BACKING);
    request->resource_id = resource_id;
    if (!issue_command(state, sizeof(*request), VGPU_RESP_OK_NODATA,
                       sizeof(struct vgpu_ctrl_hdr), 0, output->output_index)) { return false; }
    resource->backing_attached = false;
    if (state->two_output_v3) { output->two_output_phase = TWO_OUTPUT_PHASE_DETACHED; }
    return true;
}

static int64_t backend_validate_mode(void *context, uint64_t output_handle,
                                     uint64_t mode_handle,
                                     const struct display_mode_spec *mode)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    if (!state || !mode) { return -DISPLAY_ERR_NOTSUP; }
    gpu_command_lock();
    struct virtio_gpu_output_state *output = output_for_handle(state, output_handle);
    (void)mode_handle;
    int64_t rc = !output || !output->discovered || output->failed ||
        mode->width != output->width || mode->height != output->height ||
        mode->stride != output->stride || mode->format != DISPLAY_FORMAT_XRGB8888 ?
        -DISPLAY_ERR_NOTSUP : 0;
    gpu_command_unlock();
    return rc;
}

static bool negotiate_and_start(struct virtio_gpu_state *state);
static bool initialize_output(struct virtio_gpu_state *state, uint32_t *edid_readable_bound);
static bool map_device_regions(struct virtio_gpu_state *state);
static bool unmap_regions(struct virtio_gpu_state *state);
static bool gpu_quiesce(uint64_t session_handle);
static bool gpu_device_quiesce_locked(struct virtio_gpu_state *state);
#ifndef SEYRIX_VIRTIO_GPU_TEST
static bool backend_activate_transport_locked(struct virtio_gpu_state *state);
#endif
static const struct display_backend_ops gpu_backend_ops;
#ifndef SEYRIX_VIRTIO_GPU_TEST
static bool authorized_preinit_recheck(struct virtio_gpu_state *state);
#endif

static void disconnect_output(struct virtio_gpu_state *state,
                              struct virtio_gpu_output_state *output)
{
    if (state && output) {
        output->failed = true;
        if (output->output_handle) {
            (void)display_backend_output_changed(output->output_handle, false);
        }
    }
}

static void disconnect_output_clean(struct virtio_gpu_output_state *output)
{
    if (output && output->output_handle) {
        (void)display_backend_output_changed(output->output_handle, false);
    }
}

static void disconnect_device(struct virtio_gpu_state *state)
{
    if (!state) { return; }
    for (uint32_t i = 0; i < VGPU_DRIVER_OUTPUT_COUNT; ++i) {
        if (state->outputs[i].discovered) { state->outputs[i].failed = true; }
    }
    if (state->device_handle) { (void)display_backend_device_failed(state->device_handle); }
}

#ifndef SEYRIX_VIRTIO_GPU_TEST
static bool backend_activate_transport_locked(struct virtio_gpu_state *state)
{
    if (!state || (state->lifecycle != VGPU_LIFECYCLE_VALIDATED &&
                   state->lifecycle != VGPU_LIFECYCLE_STOPPED)) { return false; }
#ifdef SEYRIX_VGPU_HOST_TEST
    if (!virtio_gpu_driver_host_start()) { return false; }
    return true;
#else
#ifndef SEYRIX_VIRTIO_GPU_TEST
    if (!authorized_preinit_recheck(state)) { goto fail; }
#endif
    if (!state->common && !map_device_regions(state)) { goto fail; }
    if (!negotiate_and_start(state)) { goto fail; }
    uint32_t readable_edid = 0;
    if (!initialize_output(state, &readable_edid)) {
        goto fail;
    }
    return true;

fail:
    if (state->status_accessible) {
        (void)gpu_device_quiesce_locked(state);
    } else {
        /* The live ownership check failed before any VirtIO status/MMIO access.
         * Drop the stale mappings without touching the device through them. */
        (void)unmap_regions(state);
        state->lifecycle = VGPU_LIFECYCLE_FAILED;
    }
    disconnect_device(state);
    return false;
#endif
}

static bool backend_activate_transport(struct virtio_gpu_state *state)
{
    gpu_command_lock();
    bool ok = backend_activate_transport_locked(state);
    gpu_command_unlock();
    return ok;
}
#endif

static int64_t backend_prepare_buffer(void *context, uint64_t output_handle,
                                      uint32_t width, uint32_t height,
                                      uint32_t stride, uint32_t format,
                                      uint64_t byte_size)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    if (!state) { return -DISPLAY_ERR_NOTSUP; }
    gpu_command_lock();
    struct virtio_gpu_output_state *output = output_for_handle(state, output_handle);
    int64_t rc = state->scoped_test_active || !authorized_for_scanout(state) ||
        !output || output->failed || width != output->width ||
        height != output->height || format != DISPLAY_FORMAT_XRGB8888 ||
        stride != output->stride || stride != width * 4u ||
        byte_size != (uint64_t)stride * height ||
        byte_size > DISPLAY_V2_MAX_BUFFER_BYTES ? -DISPLAY_ERR_NOTSUP : 0;
    gpu_command_unlock();
    return rc;
}

static bool output_cleanup_failed_resource(struct virtio_gpu_state *state,
                                           struct virtio_gpu_output_state *output,
                                           uint32_t resource_id,
                                           bool backing_exposed)
{
    if (!state || !output || state->lifecycle != VGPU_LIFECYCLE_ACTIVE) { return false; }
    if (output->active_resource_id == resource_id) {
        if (!set_scanout(state, output, 0, 0)) { return false; }
    }
    struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
    if (resource && resource->backing_attached) {
        if (!detach_backing(state, output, resource_id)) { return false; }
    }
    if (output->backing_dma.count) {
        /* A fenced attach error is also a completion for the shared control
         * queue. Successful detach is required when the resource recorded an
         * attachment; otherwise the device rejected the attach command. */
        if ((resource && resource->backing_attached) ||
            (backing_exposed && !dma_sg_device_complete(&output->backing_dma)) ||
            (!backing_exposed && output->backing_dma.ownership != DMA_OWNERSHIP_CPU) ||
            !dma_sg_unpin(&output->backing_dma)) { return false; }
    }
    if (resource && !resource->backing_attached &&
        output->active_resource_id != resource_id && resource_unref(state, output, resource_id)) {
        forget_resource(output, resource_id);
    }
    return state->lifecycle == VGPU_LIFECYCLE_ACTIVE;
}

static int64_t complete_submit_error(struct virtio_gpu_output_state *output,
                                     const struct display_submit_request *submit,
                                     int64_t status, bool safe_to_reuse)
{
    struct display_backend_completion completion = {
        .session_handle = submit->session_handle,
        .output_handle = submit->output_handle,
        .buffer_handle = submit->buffer_handle,
        .mode_generation = submit->mode_generation,
        .sequence = submit->sequence,
        .status = status,
        .active = false,
        .safe_to_reuse = safe_to_reuse
    };
    int64_t rc = display_backend_complete(&completion);
    if (output) { disconnect_output(&gpu, output); }
    return rc == -DISPLAY_ERR_STALE ? rc : status;
}

static int64_t backend_submit(void *context, const struct display_submit_request *submit)
{
    struct virtio_gpu_state *state = (struct virtio_gpu_state *)context;
    if (!state || !submit) { return -DISPLAY_ERR_NOTSUP; }
    gpu_command_lock();
    struct virtio_gpu_output_state *output = output_for_handle(state, submit->output_handle);
    if (state->scoped_test_active || !authorized_for_scanout(state) ||
        !output || output->failed ||
        submit->width != output->width || submit->height != output->height ||
        submit->stride != output->stride || submit->format != DISPLAY_FORMAT_XRGB8888 ||
        submit->stride != submit->width * 4u ||
        submit->byte_size != (uint64_t)submit->stride * submit->height ||
        submit->byte_size > DISPLAY_V2_MAX_BUFFER_BYTES ||
        !submit->page_physical || !submit->page_count ||
        submit->page_count > VGPU_MAX_BACKING_PAGES) {
        gpu_command_unlock();
        return -DISPLAY_ERR_NOTSUP;
    }
    if (output->session_handle && output->session_handle != submit->session_handle) {
        gpu_command_unlock();
        return -DISPLAY_ERR_STALE;
    }
    if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE) {
        disconnect_device(state);
        gpu_command_unlock();
        return -DISPLAY_ERR_DISCONNECTED;
    }
    output->session_handle = submit->session_handle;
    uint32_t new_resource = 0;
    bool backing_exposed = false;
    uint64_t old_buffer = output->active_buffer_handle;
    uint32_t old_resource = output->active_resource_id;

    if (!resource_create(state, output, &new_resource, submit->width, submit->height)) { goto failed; }
    /* ATTACH_BACKING may make every listed guest page device-accessible. Keep
     * those pages pinned until a fenced DETACH_BACKING succeeds. */
    struct vgpu_rect full_rect = {.x = 0, .y = 0, .width = submit->width, .height = submit->height};
    if (!attach_backing(state, output, new_resource, submit, &backing_exposed) ||
        !transfer_to_host(state, output, new_resource, submit->width, submit->height, &full_rect) ||
        !set_scanout(state, output, new_resource, &full_rect) ||
        !resource_flush(state, output, new_resource, submit->width, submit->height, &full_rect) ||
        !detach_backing(state, output, new_resource)) { goto failed; }
    if (!dma_sg_device_complete(&output->backing_dma) || !dma_sg_unpin(&output->backing_dma)) { goto failed; }

    /* DETACH_BACKING completion proves this guest allocation is no longer the
     * source for this resource. SET_SCANOUT completion above switches scanout
     * state; neither fence represents physical VBlank. Destroying the prior
     * host resource is tracked separately from releasing its guest pages. */
    output->active_resource_id = new_resource;
    output->active_buffer_handle = submit->buffer_handle;
    if (old_resource && !resource_unref(state, output, old_resource)) {
        /* The old resource has no guest backing and is no longer selected.
         * Retain its host ID for reset cleanup, but release the detached pages. */
        log_text("VirtIO-GPU: inactive host resource retained until device reset.\n");
    } else if (old_resource) {
        forget_resource(output, old_resource);
    }
    struct display_backend_completion completion = {
        .session_handle = submit->session_handle,
        .output_handle = submit->output_handle,
        .buffer_handle = submit->buffer_handle,
        .released_buffer_handle = old_buffer,
        .mode_generation = submit->mode_generation,
        .sequence = submit->sequence,
        .status = 0,
        .active = true,
        .safe_to_reuse = false
    };
    int64_t complete_rc = display_backend_complete(&completion);
    if (complete_rc) {
        disconnect_output(state, output);
        gpu_command_unlock();
        return complete_rc;
    }
    gpu_command_unlock();
    return 0;

failed: {
        if (state->lifecycle == VGPU_LIFECYCLE_ACTIVE) {
            bool cleaned = output_cleanup_failed_resource(state, output, new_resource,
                                                          backing_exposed);
            if (!cleaned && output->backing_dma.count) {
                dma_sg_quarantine(&output->backing_dma);
            }
            bool safe = cleaned || (!backing_exposed && !output->backing_dma.count);
            int64_t rc = complete_submit_error(output, submit,
                                               safe ? -SEYRIX_ERR_IO : -DISPLAY_ERR_UNCERTAIN,
                                               safe);
            gpu_command_unlock();
            return rc;
        }
        (void)gpu_device_quiesce_locked(state);
        disconnect_device(state);
        if (output->backing_dma.count) { dma_sg_quarantine(&output->backing_dma); }
        struct display_backend_completion completion = {
            .session_handle = submit->session_handle,
            .output_handle = submit->output_handle,
            .buffer_handle = submit->buffer_handle,
            .mode_generation = submit->mode_generation,
            .sequence = submit->sequence,
            .status = -DISPLAY_ERR_UNCERTAIN,
            .active = false,
            .safe_to_reuse = !backing_exposed
        };
        (void)display_backend_complete(&completion);
        gpu_command_unlock();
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
                       sizeof(struct vgpu_resp_display_info), 0, UINT32_MAX)) { return false; }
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
                       sizeof(struct vgpu_resp_edid), 0, UINT32_MAX)) { return false; }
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
#ifndef SEYRIX_VIRTIO_GPU_TEST
    if (!authorized_preinit_recheck(state)) { return false; }
#endif
    if (!pci_config_read16(state->pci, 4, &command)) { return false; }
#ifndef SEYRIX_VIRTIO_GPU_TEST
    if (command != state->authorization.gpu.command) { return false; }
#endif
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
    if (state->two_output_v3 &&
        (config.num_scanouts != VGPU_AUTH_TWO_OUTPUT_COUNT || !state->feature_edid)) {
        return false;
    }
    struct vgpu_resp_display_info *info;
    if (!issue_display_info(state, &info, config.num_scanouts)) { return false; }
    struct vgpu_resp_display_info display_info;
    memcpy(&display_info, info, sizeof(display_info));
    *edid_readable_bound = 0;
    memset(state->outputs, 0, sizeof(state->outputs));
    state->output_count = 0;
    for (uint32_t i = 0; i < config.num_scanouts; ++i) {
        if (!display_info.scanouts[i].enabled) {
            if (state->two_output_v3) { return false; }
            continue;
        }
        if (state->output_count >= VGPU_DRIVER_OUTPUT_COUNT) {
            if (state->two_output_v3) { return false; }
            break;
        }
        uint32_t x = display_info.scanouts[i].rect.x;
        uint32_t y = display_info.scanouts[i].rect.y;
        uint32_t width = display_info.scanouts[i].rect.width;
        uint32_t height = display_info.scanouts[i].rect.height;
        if (x >= DISPLAY_V2_MAX_WIDTH || y >= DISPLAY_V2_MAX_HEIGHT ||
            !width || width > DISPLAY_V2_MAX_WIDTH || !height ||
            height > DISPLAY_V2_MAX_HEIGHT || width > UINT32_MAX / 4u ||
            (uint64_t)width * height * 4u > DISPLAY_V2_MAX_BUFFER_BYTES) {
            if (state->two_output_v3) { return false; }
            continue;
        }
        struct virtio_gpu_output_state *output = &state->outputs[state->output_count];
        output->output_index = state->output_count;
        output->scanout_id = i;
        output->x = x;
        output->y = y;
        output->width = width;
        output->height = height;
        output->stride = width * 4u;
        output->discovered = true;
        output->backing_dma.entries = output->backing_entries;
        output->backing_dma.capacity = VGPU_MAX_BACKING_PAGES;
        uint32_t edid_bound = 0;
        if (state->feature_edid && !issue_edid(state, i, &edid_bound)) {
            /* EDID is output-local only while the shared transport is healthy.
             * Malformed queue/fence/response state makes every scanout unsafe. */
            if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE) { return false; }
            if (state->two_output_v3) { return false; }
            memset(output, 0, sizeof(*output));
            continue;
        }
        output->edid_valid = state->feature_edid && edid_bound != 0;
        if (state->two_output_v3 && !output->edid_valid) { return false; }
        if (!state->feature_edid) { edid_bound = 0; }
        if (!state->output_count) { *edid_readable_bound = edid_bound; }
        log_text("VirtIO-GPU enabled scanout: ");
        log_hex("scanout ", i);
        log_hex("width ", width);
        log_hex("height ", height);
        ++state->output_count;
    }
    if (state->two_output_v3 && state->output_count != VGPU_AUTH_TWO_OUTPUT_COUNT) {
        return false;
    }
    return state->output_count != 0;
}

#ifdef SEYRIX_VGPU_HOST_TEST
__declspec(dllexport) int virtio_gpu_driver_host_edid_failure_run(void)
{
    struct vgpu_common_cfg common = {
        .num_queues = 1,
        .queue_select = VGPU_QUEUE_CONTROL,
        .queue_size = VGPU_QUEUE_SIZE,
        .device_status = VGPU_STATUS_DRIVER_OK
    };
    volatile uint8_t notify[2] = {0};
    struct vgpu_config config = {.num_scanouts = 2};
    memset(&gpu, 0, sizeof(gpu));
    virtio_gpu_driver_host_reset_model();
    host_common = &common;
    host_notify = notify;
    gpu.common = &common;
    gpu.notify = notify;
    gpu.device_config = (volatile uint8_t *)&config;
    gpu.mappings[VGPU_PCI_CAP_NOTIFY].pointer = notify;
    gpu.caps[VGPU_PCI_CAP_NOTIFY].length = 2;
    gpu.pci.vendor_id = VGPU_PCI_VENDOR_ID;
    gpu.pci.device_id = VGPU_PCI_DEVICE_ID;
    gpu.pci_command_saved = true;
    gpu.pci_command_changed = true;
    gpu.original_pci_command = UINT16_C(0x0004);
    gpu.status_accessible = true;
    gpu.feature_edid = true;
    gpu.authorization_session.accepted = true;
    gpu.authorization.verifier_result = VGPU_AUTH_RESULT_VERIFIED;
    gpu.authorization.protocol_version = VGPU_AUTH_SCOPED_VERSION;
    gpu.authorization.operation = VGPU_AUTH_OPERATION_GPU_SCANOUT;
    gpu.requested_protocol_version = VGPU_AUTH_SCOPED_VERSION;
    gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_SCANOUT;
    uint64_t free_before = pmm_free_count();
    uint64_t live_before = dma_live_pages();
    uint64_t quarantined_before = dma_quarantined_pages();
    if (!virtio_gpu_driver_host_start()) { return __LINE__; }

    uint32_t readable_edid = 0;
    gpu_command_lock();
    bool initialized = initialize_output(&gpu, &readable_edid);
    gpu_command_unlock();
    if (initialized || gpu.lifecycle != VGPU_LIFECYCLE_FAILED || gpu.output_count != 1 ||
        !gpu.outputs[0].discovered || gpu.outputs[0].scanout_id != 0 ||
        gpu.outputs[0].output_handle || gpu.outputs[1].output_handle) {
        return __LINE__;
    }
    if (!gpu_quiesce(0) || gpu.lifecycle != VGPU_LIFECYCLE_STOPPED ||
        pmm_free_count() != free_before || dma_live_pages() != live_before ||
        dma_quarantined_pages() != quarantined_before) {
        return __LINE__;
    }
    return 0;
}
#endif

static bool register_discovered_outputs(struct virtio_gpu_state *state,
                                        const struct display_device_spec *device)
{
    if (!state || !device || !state->output_count ||
        state->output_count > VGPU_DRIVER_OUTPUT_COUNT) { return false; }
    struct display_output_spec specs[VGPU_DRIVER_OUTPUT_COUNT] = {0};
    uint64_t handles[VGPU_DRIVER_OUTPUT_COUNT] = {0};
    for (uint32_t i = 0; i < state->output_count; ++i) {
        const struct virtio_gpu_output_state *output = &state->outputs[i];
        uint64_t stable_id = device->stable_id ^ ((uint64_t)output->scanout_id + 1);
        if (!output->discovered || !stable_id) { return false; }
        specs[i] = (struct display_output_spec){
            .stable_id = stable_id,
            .capabilities = DISPLAY_CAP_COPY_SUBMIT,
            .mode_count = 1,
            .modes = {{
                .width = output->width,
                .height = output->height,
                .stride = output->stride,
                .format = DISPLAY_FORMAT_XRGB8888,
                .refresh_num = 0,
                .refresh_den = 0
            }}
        };
    }
    if (display_register_device_outputs(device, &gpu_backend_ops, state, specs,
                                        state->output_count, &state->device_handle, handles)) {
        return false;
    }
    for (uint32_t i = 0; i < state->output_count; ++i) {
        state->outputs[i].output_handle = handles[i];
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
    for (uint32_t i = 0; i < VGPU_DRIVER_OUTPUT_COUNT; ++i) {
        dma_sg_quarantine(&state->outputs[i].backing_dma);
        if (state->outputs[i].two_output_buffer.physical) {
            dma_quarantine(&state->outputs[i].two_output_buffer);
        }
    }
    state->lifecycle = VGPU_LIFECYCLE_QUARANTINED;
}

static bool gpu_device_quiesce_locked(struct virtio_gpu_state *state)
{
    if ((state->lifecycle == VGPU_LIFECYCLE_NEW ||
         state->lifecycle == VGPU_LIFECYCLE_STOPPED) && !state->status_accessible) {
        if (!unmap_regions(state)) { return false; }
        if (state->pci_command_changed) {
            if (!pci_config_write16(state->pci, 4, state->original_pci_command)) { return false; }
            state->pci_command_changed = false;
        }
        return true;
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

    for (uint32_t i = 0; i < VGPU_DRIVER_OUTPUT_COUNT; ++i) {
        struct virtio_gpu_output_state *output = &state->outputs[i];
        struct dma_sg_list *backing = &output->backing_dma;
        if (backing->count &&
            (!dma_sg_device_quiesced(backing) || !dma_sg_unpin(backing))) {
            quarantine_queue_memory(state);
            return false;
        }
        if (output->two_output_buffer.physical &&
            !dma_device_quiesced(&output->two_output_buffer)) {
            quarantine_queue_memory(state);
            return false;
        }
        if (output->two_output_buffer.physical &&
            !dma_release(&output->two_output_buffer)) {
            quarantine_queue_memory(state);
            return false;
        }
        output->two_output_backing_exposed = false;
        output->two_output_phase = TWO_OUTPUT_PHASE_IDLE;
        output->two_output_resource_id = 0;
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
    state->two_output_host_preflight_approved = false;
    state->two_output_execution_active = false;
    state->two_output_cleanup_mode = false;
    state->mutation_authorization_session.accepted = false;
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

static bool output_quiesce_locked(struct virtio_gpu_state *state,
                                  struct virtio_gpu_output_state *output)
{
    if (!state || !output) { return false; }
    if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE) {
        return state->lifecycle == VGPU_LIFECYCLE_STOPPED;
    }
    state->lifecycle = VGPU_LIFECYCLE_QUIESCING;
    if (output->active_resource_id && !set_scanout(state, output, 0, 0)) { goto failed; }
    while (output->resource_count) {
        uint32_t resource_id = output->resources[output->resource_count - 1].id;
        struct virtio_gpu_resource_record *resource = resource_record(output, resource_id);
        if (resource && resource->backing_attached) {
            if (!detach_backing(state, output, resource_id) ||
                !dma_sg_device_complete(&output->backing_dma) ||
                !dma_sg_unpin(&output->backing_dma)) { goto failed; }
        }
        if (output->active_resource_id == resource_id) { goto failed; }
        if (!resource_unref(state, output, resource_id)) { goto failed; }
        forget_resource(output, resource_id);
    }
    if (output->backing_dma.count) {
        /* A published list without a recorded attachment means a previous
         * fenced command rejected attach. The quiescing control queue is idle. */
        if (!dma_sg_device_complete(&output->backing_dma) ||
            !dma_sg_unpin(&output->backing_dma)) { goto failed; }
    }
    output->active_buffer_handle = 0;
    output->session_handle = 0;
    state->lifecycle = VGPU_LIFECYCLE_ACTIVE;
    return true;

failed:
    if (state->lifecycle == VGPU_LIFECYCLE_FAILED ||
        state->lifecycle == VGPU_LIFECYCLE_QUARANTINED ||
        (state->common && (state->common->device_status & VGPU_STATUS_DEVICE_NEEDS_RESET))) {
        (void)gpu_device_quiesce_locked(state);
        disconnect_device(state);
    } else {
        state->lifecycle = VGPU_LIFECYCLE_ACTIVE;
        output->failed = true;
        if (output->backing_dma.count) { dma_sg_quarantine(&output->backing_dma); }
        disconnect_output(state, output);
    }
    return false;
}

static bool gpu_quiesce(uint64_t session_handle)
{
    struct virtio_gpu_state *state = &gpu;
    gpu_command_lock();
    if (!session_handle) {
        bool ok = gpu_device_quiesce_locked(state);
        if (state->device_handle) { disconnect_device(state); }
        gpu_command_unlock();
        return ok;
    }
    struct virtio_gpu_output_state *output = 0;
    for (uint32_t i = 0; i < VGPU_DRIVER_OUTPUT_COUNT; ++i) {
        if (state->outputs[i].session_handle == session_handle) {
            output = &state->outputs[i];
            break;
        }
    }
    if (!output) { gpu_command_unlock(); return true; }
    bool ok = output_quiesce_locked(state, output);
    gpu_command_unlock();
    return ok;
}

static int64_t backend_quiesce_session(void *context, uint64_t session_handle)
{
    if (context != &gpu || !gpu_quiesce(session_handle)) {
        if (context != &gpu) { disconnect_device(&gpu); }
        return -DISPLAY_ERR_UNCERTAIN;
    }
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
    host_notify = notify;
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
    gpu.output_count = 1;
    gpu.outputs[0].output_index = 0;
    gpu.outputs[0].scanout_id = 0;
    gpu.outputs[0].width = width;
    gpu.outputs[0].height = height;
    gpu.outputs[0].stride = width * 4u;
    gpu.outputs[0].discovered = true;
    gpu.outputs[0].output_handle = UINT64_C(0x5647505500000001);
    gpu.authorization_session.accepted = true;
    gpu.authorization.verifier_result = VGPU_AUTH_RESULT_VERIFIED;
    gpu.authorization.protocol_version = VGPU_AUTH_SCOPED_VERSION;
    gpu.authorization.operation = VGPU_AUTH_OPERATION_GPU_SCANOUT;
    gpu.requested_protocol_version = VGPU_AUTH_SCOPED_VERSION;
    gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_SCANOUT;
    gpu.outputs[0].backing_dma.entries = gpu.outputs[0].backing_entries;
    gpu.outputs[0].backing_dma.capacity = VGPU_MAX_BACKING_PAGES;
    common->num_queues = 1;
    common->queue_select = VGPU_QUEUE_CONTROL;
    common->queue_size = VGPU_QUEUE_SIZE;
    common->queue_enable = 0;
    common->device_status = VGPU_STATUS_DRIVER_OK;
}

void virtio_gpu_driver_host_begin_two(volatile struct vgpu_common_cfg *common,
                                      volatile uint8_t *notify,
                                      uint32_t width0, uint32_t height0,
                                      uint32_t width1, uint32_t height1)
{
    virtio_gpu_driver_host_begin(common, notify, width0, height0);
    gpu.output_count = 2;
    gpu.outputs[1].output_index = 1;
    gpu.outputs[1].scanout_id = 1;
    gpu.outputs[1].width = width1;
    gpu.outputs[1].height = height1;
    gpu.outputs[1].stride = width1 * 4u;
    gpu.outputs[1].discovered = true;
    gpu.outputs[1].output_handle = UINT64_C(0x5647505500000002);
    gpu.outputs[1].backing_dma.entries = gpu.outputs[1].backing_entries;
    gpu.outputs[1].backing_dma.capacity = VGPU_MAX_BACKING_PAGES;
}

bool virtio_gpu_driver_host_start(void)
{
#ifdef SEYRIX_VGPU_HOST_TEST
    virtio_gpu_driver_host_rearm();
    if (!gpu.common) {
        gpu.common = host_common;
        gpu.notify = host_notify;
        gpu.mappings[VGPU_PCI_CAP_NOTIFY].pointer = host_notify;
        gpu.caps[VGPU_PCI_CAP_NOTIFY].length = 2;
    }
#endif
    gpu.lifecycle = VGPU_LIFECYCLE_INITIALIZING;
    if (!gpu.common || !configure_queue(&gpu)) { return false; }
    gpu.lifecycle = VGPU_LIFECYCLE_ACTIVE;
    gpu.status_accessible = true;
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
    if (!register_discovered_outputs(&gpu, &device)) { return false; }
    *output_handle = gpu.outputs[0].output_handle;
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
        .backing_ownership = gpu.outputs[0].backing_dma.ownership,
        .backing_count = gpu.outputs[0].backing_dma.count,
        .resource_count = gpu.outputs[0].resource_count + gpu.outputs[1].resource_count,
        .ring_physical = gpu.ring_dma.physical,
        .command_physical = gpu.command_dma.physical,
        .response_physical = gpu.response_dma.physical,
        .backing_first_physical = gpu.outputs[0].backing_dma.count ?
                                  gpu.outputs[0].backing_entries[0].physical_address : 0,
        .output_resource_count = {
            gpu.outputs[0].resource_count, gpu.outputs[1].resource_count
        },
        .output_backing_count = {
            gpu.outputs[0].backing_dma.count, gpu.outputs[1].backing_dma.count
        },
        .output_backing_ownership = {
            gpu.outputs[0].backing_dma.ownership, gpu.outputs[1].backing_dma.ownership
        },
        .output_failed = {gpu.outputs[0].failed, gpu.outputs[1].failed},
        .output_resource_bytes = {
            gpu.outputs[0].resource_bytes, gpu.outputs[1].resource_bytes
        },
        .output_active_resource_id = {
            gpu.outputs[0].active_resource_id, gpu.outputs[1].active_resource_id
        },
        .output_session_handle = {
            gpu.outputs[0].session_handle, gpu.outputs[1].session_handle
        },
        .output_handle = {gpu.outputs[0].output_handle, gpu.outputs[1].output_handle}
    };
}
#endif

#ifdef SEYRIX_VIRTIO_GPU_TEST
bool virtio_gpu_test_boot(void)
{
    memset(&gpu, 0, sizeof(gpu));
    gpu.authorization_session.accepted = true;
    gpu.authorization.verifier_result = VGPU_AUTH_RESULT_VERIFIED;
    gpu.authorization.protocol_version = VGPU_AUTH_SCOPED_VERSION;
    gpu.authorization.operation = VGPU_AUTH_OPERATION_GPU_SCANOUT;
    gpu.requested_protocol_version = VGPU_AUTH_SCOPED_VERSION;
    gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_SCANOUT;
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
    uint32_t edid_readable_bound = 0;
    gpu_command_lock();
    bool started = negotiate_and_start(&gpu);
    if (started) {
        started = gpu.feature_edid && initialize_output(&gpu, &edid_readable_bound);
    }
    gpu_command_unlock();
    if (!started) {
        log_text("VirtIO-GPU test profile failed modern transport negotiation or queue setup.\n");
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
    if (!register_discovered_outputs(&gpu, &device)) {
        (void)gpu_quiesce(0);
        return false;
    }

    int64_t rc = display_virtio_gpu_test_run(gpu.outputs[0].output_handle);
    if (rc) {
        if (gpu.lifecycle == VGPU_LIFECYCLE_ACTIVE) {
            (void)gpu_quiesce(gpu.outputs[0].session_handle);
        }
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
#endif

#if !defined(SEYRIX_VIRTIO_GPU_TEST) || defined(SEYRIX_VGPU_HOST_TEST)
struct gate_line {
    char text[1024];
    size_t length;
    bool valid;
};

static void fw_cfg_select(uint16_t selector)
{
    __asm__ volatile ("outw %0,%w1" : : "a"(selector), "d"(FW_CFG_SELECTOR_PORT) : "memory");
}

static uint8_t fw_cfg_read_byte(void)
{
    uint8_t value;
    __asm__ volatile ("inb %w1,%0" : "=a"(value) : "d"(FW_CFG_DATA_PORT) : "memory");
    return value;
}

static uint16_t fw_cfg_be16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

static uint32_t fw_cfg_be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
           (uint32_t)bytes[2] << 8 | bytes[3];
}

static VGPU_HOST_UNUSED bool fw_cfg_read_file(const char *name, char *out, size_t capacity)
{
    uint8_t signature[4];
    if (!name || !out || capacity < 2) { return false; }
    fw_cfg_select(0);
    for (size_t i = 0; i < sizeof(signature); ++i) { signature[i] = fw_cfg_read_byte(); }
    if (signature[0] != 'Q' || signature[1] != 'E' || signature[2] != 'M' || signature[3] != 'U') {
        return false;
    }
    fw_cfg_select(FW_CFG_FILE_DIR);
    uint8_t count_bytes[4];
    for (size_t i = 0; i < sizeof(count_bytes); ++i) { count_bytes[i] = fw_cfg_read_byte(); }
    uint32_t count = fw_cfg_be32(count_bytes);
    if (!count || count > 512u) { return false; }
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t entry[64];
        for (size_t j = 0; j < sizeof(entry); ++j) { entry[j] = fw_cfg_read_byte(); }
        size_t j = 0;
        while (j < 56 && name[j] && entry[8 + j] == (uint8_t)name[j]) { ++j; }
        if (name[j] || (j < 56 && entry[8 + j] != 0)) { continue; }
        uint32_t size = fw_cfg_be32(entry);
        uint16_t selector = fw_cfg_be16(entry + 4);
        if (!size || size >= capacity || selector < 0x20) { return false; }
        fw_cfg_select(selector);
        for (uint32_t k = 0; k < size; ++k) { out[k] = (char)fw_cfg_read_byte(); }
        size_t length = size;
        if (out[length - 1] == '\0') { --length; }
        for (size_t k = 0; k < length; ++k) {
            if (!out[k]) { return false; }
        }
        out[length] = '\0';
        return true;
    }
    return false;
}

static VGPU_HOST_UNUSED bool gate_text_equal(const char *left, const char *right)
{
    if (!left || !right) { return false; }
    while (*left && *left == *right) { ++left; ++right; }
    return *left == '\0' && *right == '\0';
}

static VGPU_HOST_UNUSED bool gate_hex_string(const char *text, size_t length)
{
    if (!text) { return false; }
    for (size_t i = 0; i < length; ++i) {
        if (!((text[i] >= '0' && text[i] <= '9') ||
              (text[i] >= 'a' && text[i] <= 'f'))) { return false; }
    }
    return true;
}

static void gate_line_text(struct gate_line *line, const char *text)
{
    if (!line || !line->valid || !text) { if (line) { line->valid = false; } return; }
    while (*text) {
        if (line->length + 1 >= sizeof(line->text)) { line->valid = false; return; }
        line->text[line->length++] = *text++;
    }
    line->text[line->length] = '\0';
}

static void gate_line_hex(struct gate_line *line, const char *name,
                          uint64_t value, unsigned int digits)
{
    static const char alphabet[] = "0123456789abcdef";
    gate_line_text(line, name);
    gate_line_text(line, "=0x");
    if (digits > 16) { line->valid = false; return; }
    for (unsigned int i = 0; i < digits; ++i) {
        unsigned int shift = (digits - i - 1) * 4;
        if (line->length + 1 >= sizeof(line->text)) { line->valid = false; return; }
        line->text[line->length++] = alphabet[(value >> shift) & 15u];
    }
    line->text[line->length] = '\0';
}

static VGPU_HOST_UNUSED bool rdrand_challenge(uint8_t out[32])
{
    uint32_t eax = 1, ebx, ecx, edx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : : "memory");
    (void)ebx; (void)edx;
    if (!(ecx & (UINT32_C(1) << 30))) { return false; }

    uint64_t words[4] = {0};
    for (unsigned int i = 0; i < 4; ++i) {
        unsigned char ready = 0;
        for (unsigned int attempt = 0; attempt < 64 && !ready; ++attempt) {
            __asm__ volatile ("rdrand %0; setc %1" : "=r"(words[i]), "=qm"(ready) : : "cc");
        }
        if (!ready || words[i] == 0 || words[i] == UINT64_MAX) { return false; }
        for (unsigned int j = 0; j < i; ++j) {
            if (words[i] == words[j]) { return false; }
        }
    }
    memcpy(out, words, sizeof(words));
    return true;
}

static bool gate_decode_hex(const char *text, uint8_t *out, size_t bytes)
{
    if (!text || !out) { return false; }
    for (size_t i = 0; i < bytes; ++i) {
        unsigned int high, low;
        char a = text[i * 2], b = text[i * 2 + 1];
        if (a >= '0' && a <= '9') { high = (unsigned int)(a - '0'); }
        else if (a >= 'a' && a <= 'f') { high = (unsigned int)(a - 'a' + 10); }
        else { return false; }
        if (b >= '0' && b <= '9') { low = (unsigned int)(b - '0'); }
        else if (b >= 'a' && b <= 'f') { low = (unsigned int)(b - 'a' + 10); }
        else { return false; }
        out[i] = (uint8_t)(high << 4 | low);
    }
    return text[bytes * 2] == '\0';
}

static bool run_id_bytes(uint8_t out[16])
{
    char run_id[33];
    memcpy(run_id, gpu.run_id, sizeof(run_id));
    return gate_decode_hex(run_id, out, 16);
}

static bool fill_expected_claims(uint16_t gpu_command, uint16_t vga_command,
                                 const uint8_t challenge[32],
                                 const struct framebuffer_ownership_observation *fb,
                                 struct vgpu_auth_claims *claims)
{
    static const uint8_t profile_hash[32] = {
        0x52, 0xf4, 0x30, 0x32, 0x27, 0x3d, 0xe0, 0x9d,
        0x14, 0x32, 0x01, 0xb1, 0xe2, 0xbd, 0x2e, 0x56,
        0x2a, 0xee, 0x83, 0x67, 0x86, 0x3f, 0x67, 0x84,
        0x82, 0x1c, 0xaf, 0xe2, 0x62, 0x11, 0xc8, 0x24
    };
    static const uint8_t qemu_hash[32] = {
        0xb3, 0x96, 0xeb, 0x9b, 0x66, 0x9f, 0x62, 0x82,
        0xec, 0x60, 0xf0, 0xd4, 0x6e, 0x6a, 0xdd, 0xca,
        0x8c, 0x66, 0x99, 0x92, 0xe6, 0x7a, 0x34, 0x36,
        0x5b, 0xe4, 0x4c, 0xd3, 0xcb, 0x97, 0xc9, 0xa7
    };
    static const uint8_t bios_hash[32] = {
        0xae, 0x6f, 0x6a, 0xa9, 0x73, 0xaa, 0xcc, 0xc1,
        0x43, 0xf5, 0x7a, 0xa9, 0x60, 0xfb, 0x03, 0x5f,
        0xd9, 0xde, 0x4d, 0xae, 0xe4, 0xad, 0x0c, 0xd7,
        0x13, 0x32, 0x2f, 0x8c, 0x25, 0x9e, 0x76, 0x50
    };
    static const uint8_t vga_rom_hash[32] = {
        0xe8, 0xfc, 0x9e, 0x55, 0x79, 0x0d, 0xbe, 0x3c,
        0xb3, 0x1f, 0x01, 0x9a, 0x3d, 0xeb, 0x57, 0x20,
        0x6b, 0xa6, 0xc5, 0x4f, 0x5e, 0x58, 0x1a, 0xdb,
        0x2a, 0xb2, 0x67, 0x7a, 0x9d, 0x39, 0x14, 0x72
    };
    memset(claims, 0, sizeof(*claims));
    if (!run_id_bytes(claims->run_id)) { return false; }
    memcpy(claims->challenge, challenge, sizeof(claims->challenge));
    memcpy(claims->profile_sha256, profile_hash, sizeof(profile_hash));
    memcpy(claims->qemu_sha256, qemu_hash, sizeof(qemu_hash));
    memcpy(claims->bios_sha256, bios_hash, sizeof(bios_hash));
    memcpy(claims->vga_rom_sha256, vga_rom_hash, sizeof(vga_rom_hash));
    claims->gpu = (struct vgpu_auth_device_claim){
        .segment = gpu.pci.segment, .bus = gpu.pci.bus, .device = gpu.pci.device,
        .function = gpu.pci.function, .vendor_id = gpu.pci.vendor_id,
        .device_id = gpu.pci.device_id, .class_code = gpu.pci.class_code,
        .subclass = gpu.pci.subclass, .prog_if = gpu.pci.prog_if,
        .command = gpu_command, .bar1_base = gpu.pci.bars[1].base,
        .bar1_size = GPU_EXPECTED_BAR1_SIZE, .bar4_base = gpu.pci.bars[4].base,
        .bar4_size = GPU_EXPECTED_BAR4_SIZE
    };
    claims->vga = (struct vgpu_auth_vga_claim){
        .segment = gpu.vga.segment, .bus = gpu.vga.bus, .device = gpu.vga.device,
        .function = gpu.vga.function, .vendor_id = gpu.vga.vendor_id,
        .device_id = gpu.vga.device_id, .class_code = gpu.vga.class_code,
        .subclass = gpu.vga.subclass, .prog_if = gpu.vga.prog_if,
        .command = vga_command, .bar0_base = gpu.vga.bars[0].base,
        .bar0_size = GPU_EXPECTED_VGA_BAR0_SIZE
    };
    claims->framebuffer = (struct vgpu_auth_framebuffer_claim){
        .physical = fb->physical, .bytes = fb->bytes, .width = (uint32_t)fb->width,
        .height = (uint32_t)fb->height, .pitch = (uint32_t)fb->pitch,
        .bpp = (uint16_t)fb->bpp, .selected_index = (uint8_t)fb->selected_index,
        .framebuffer_count = (uint8_t)fb->framebuffer_count, .mapping_stable = 1
    };
    claims->protocol_version = gpu.requested_protocol_version;
    claims->operation = gpu.requested_operation;
    if (claims->protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION) {
        struct vgpu_auth_two_output_claim *scope = &claims->two_output;
        scope->max_age_ms = VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS;
        scope->max_outputs = VGPU_AUTH_TWO_OUTPUT_COUNT;
        scope->output_count = VGPU_AUTH_TWO_OUTPUT_COUNT;
        scope->scanout_ids[0] = 0;
        scope->scanout_ids[1] = 1;
        if (claims->operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS) {
            if (gpu.output_count != VGPU_AUTH_TWO_OUTPUT_COUNT ||
                !gpu.outputs[0].discovered || !gpu.outputs[1].discovered ||
                !gpu.outputs[0].edid_valid || !gpu.outputs[1].edid_valid ||
                gpu.outputs[0].scanout_id != 0 || gpu.outputs[1].scanout_id != 1) {
                return false;
            }
            scope->modes[0] = (struct vgpu_auth_rect_claim){
                gpu.outputs[0].x, gpu.outputs[0].y,
                gpu.outputs[0].width, gpu.outputs[0].height
            };
            scope->modes[1] = (struct vgpu_auth_rect_claim){
                gpu.outputs[1].x, gpu.outputs[1].y,
                gpu.outputs[1].width, gpu.outputs[1].height
            };
            scope->edid_valid_mask = 3u;
            scope->resource_format = VGPU_AUTH_TWO_OUTPUT_RESOURCE_FORMAT_XRGB8888;
            scope->per_output_max_resources[0] = 1;
            scope->per_output_max_resources[1] = 1;
            scope->per_output_max_bytes[0] = GPU_TEST_RESOURCE_BYTES;
            scope->per_output_max_bytes[1] = GPU_TEST_RESOURCE_BYTES;
            scope->per_output_max_pages[0] = GPU_TEST_RESOURCE_PAGES;
            scope->per_output_max_pages[1] = GPU_TEST_RESOURCE_PAGES;
            scope->aggregate_max_resources = 2;
            scope->aggregate_max_bytes = 2u * GPU_TEST_RESOURCE_BYTES;
            scope->aggregate_max_pages = 2u * GPU_TEST_RESOURCE_PAGES;
            scope->command_mask = VGPU_AUTH_TWO_OUTPUT_COMMAND_MASK;
        }
    }
    return true;
}

static void gate_line_bytes_hex(struct gate_line *line, const char *name,
                                const uint8_t *bytes, size_t length)
{
    static const char alphabet[] = "0123456789abcdef";
    gate_line_text(line, name);
    for (size_t i = 0; i < length; ++i) {
        if (line->length + 2 >= sizeof(line->text)) { line->valid = false; return; }
        line->text[line->length++] = alphabet[bytes[i] >> 4];
        line->text[line->length++] = alphabet[bytes[i] & 15u];
    }
    line->text[line->length] = '\0';
}

static void emit_gate_ready(const struct vgpu_auth_claims *claims)
{
    struct gate_line line = {.valid = true};
    gate_line_text(&line, "SEYRIX_GPU_GATE_READY run_id=");
    gate_line_text(&line, gpu.run_id);
    gate_line_bytes_hex(&line, " challenge=", claims->challenge, sizeof(claims->challenge));
    gate_line_text(&line, " entropy=RDRAND firmware=BIOS profile=" GPU_PROFILE_ID
                   " gpu_bdf=0000:00:03.0 gpu_vendor=0x1af4 gpu_device=0x1050");
    gate_line_hex(&line, " protocol_version", claims->protocol_version, 4);
    gate_line_hex(&line, " operation", claims->operation, 2);
    gate_line_hex(&line, " gpu_class", claims->gpu.class_code, 2);
    gate_line_hex(&line, " gpu_subclass", claims->gpu.subclass, 2);
    gate_line_hex(&line, " gpu_prog_if", claims->gpu.prog_if, 2);
    gate_line_hex(&line, " gpu_bar1", claims->gpu.bar1_base, 16);
    gate_line_hex(&line, " gpu_bar1_size", claims->gpu.bar1_size, 16);
    gate_line_hex(&line, " gpu_bar4", claims->gpu.bar4_base, 16);
    gate_line_hex(&line, " gpu_bar4_size", claims->gpu.bar4_size, 16);
    gate_line_hex(&line, " gpu_command", claims->gpu.command, 4);
    gate_line_text(&line, " vga_bdf=0000:00:02.0 vga_vendor=0x1234 vga_device=0x1111");
    gate_line_hex(&line, " vga_class", claims->vga.class_code, 2);
    gate_line_hex(&line, " vga_subclass", claims->vga.subclass, 2);
    gate_line_hex(&line, " vga_prog_if", claims->vga.prog_if, 2);
    gate_line_hex(&line, " vga_bar0", claims->vga.bar0_base, 16);
    gate_line_hex(&line, " vga_bar0_size", claims->vga.bar0_size, 16);
    gate_line_hex(&line, " vga_command", claims->vga.command, 4);
    gate_line_hex(&line, " fb_base", claims->framebuffer.physical, 16);
    gate_line_hex(&line, " fb_bytes", claims->framebuffer.bytes, 16);
    gate_line_hex(&line, " fb_width", claims->framebuffer.width, 8);
    gate_line_hex(&line, " fb_height", claims->framebuffer.height, 8);
    gate_line_hex(&line, " fb_pitch", claims->framebuffer.pitch, 8);
    gate_line_hex(&line, " fb_bpp", claims->framebuffer.bpp, 4);
    gate_line_text(&line, " fb_selected=0 fb_count=1 fb_mapping_stable=1\n");
    if (line.valid) { log_text(line.text); }
    else { log_text("SEYRIX_GPU_GATE_BLOCKED reason=ready-record-overflow\n"); }
}

static bool gate_read_exact(uint8_t *out, size_t bytes, uint64_t deadline)
{
    size_t received = 0;
    while (received < bytes) {
        if (kernel_ticks() >= deadline) { return false; }
        if (!arch_serial_try_read(&out[received])) { thread_yield(); continue; }
        ++received;
    }
    return true;
}

static uint32_t gate_challenge_age_ms(void)
{
    uint64_t now = kernel_time_ns();
    if (now < gpu.gate_challenge_time_ns) { return UINT32_MAX; }
    uint64_t age_ms = (now - gpu.gate_challenge_time_ns) / UINT64_C(1000000);
    return age_ms > UINT32_MAX ? UINT32_MAX : (uint32_t)age_ms;
}

static bool wait_for_gate_authorization_session(struct vgpu_auth_session *session,
                                                const struct vgpu_auth_claims *expected,
                                                struct vgpu_auth_claims *verified,
                                                enum vgpu_auth_error *error,
                                                bool second_stage)
{
    uint8_t frame[VGPU_AUTH_MAX_FRAME_BYTES];
    uint64_t period = timer_period_ns();
    if (!period) { *error = VGPU_AUTH_ERR_LENGTH; return false; }
    uint64_t timeout = GPU_GATE_TIMEOUT_NS / period + (GPU_GATE_TIMEOUT_NS % period != 0);
    uint64_t start = kernel_ticks();
    if (timeout > UINT64_MAX - start) { *error = VGPU_AUTH_ERR_LENGTH; return false; }
    uint64_t deadline = start + timeout;
    if (!second_stage) {
        emit_gate_ready(expected);
    } else {
        /* Stage-2 freshness starts at the explicit read-only discovery boundary.
         * The same RDRAND challenge remains bound to both grants, but slow
         * preflight screenshots do not consume the mutation window. */
        gpu.gate_challenge_time_ns = kernel_time_ns();
        struct gate_line line = {.valid = true};
        gate_line_text(&line, "SEYRIX_GPU_STAGE2_WAIT run_id=");
        gate_line_text(&line, gpu.run_id);
        gate_line_bytes_hex(&line, " challenge=", gpu.gate_challenge,
                            sizeof(gpu.gate_challenge));
        gate_line_text(&line, " max_age_ms=30000\n");
        if (!line.valid) { *error = VGPU_AUTH_ERR_LENGTH; return false; }
        log_text(line.text);
    }

    if (!gate_read_exact(frame, VGPU_AUTH_HEADER_BYTES, deadline)) {
        *error = VGPU_AUTH_ERR_LENGTH;
        return false;
    }
    uint16_t wire_length = (uint16_t)((uint16_t)frame[6] << 8 | frame[7]);
    if (wire_length > VGPU_AUTH_MAX_FRAME_BYTES || wire_length < VGPU_AUTH_HEADER_BYTES) {
        (void)vgpu_auth_verify_once(session, frame, VGPU_AUTH_HEADER_BYTES,
                                    expected, verified, gate_challenge_age_ms(), error);
        return false;
    }
    if (wire_length > VGPU_AUTH_HEADER_BYTES &&
        !gate_read_exact(frame + VGPU_AUTH_HEADER_BYTES,
                         (size_t)wire_length - VGPU_AUTH_HEADER_BYTES, deadline)) {
        *error = VGPU_AUTH_ERR_LENGTH;
        return false;
    }
    return vgpu_auth_verify_once(session, frame, wire_length, expected, verified,
                                 gate_challenge_age_ms(), error);
}

static VGPU_HOST_UNUSED bool wait_for_gate_authorization(const struct vgpu_auth_claims *expected,
                                       struct vgpu_auth_claims *verified,
                                       enum vgpu_auth_error *error)
{
    return wait_for_gate_authorization_session(&gpu.authorization_session,
                                               expected, verified, error, false);
}

static VGPU_HOST_UNUSED const char *authorization_operation_name(uint8_t operation)
{
    switch (operation) {
    case VGPU_AUTH_OPERATION_GPU_INIT_2D: return "virtio-gpu-2d-init";
    case VGPU_AUTH_OPERATION_GPU_RESOURCE_2D: return "virtio-gpu-resource-2d";
    case VGPU_AUTH_OPERATION_GPU_SCANOUT: return "virtio-gpu-scanout";
    case VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY:
        return "virtio-gpu-two-output-discovery";
    case VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS: return "virtio-gpu-two-output";
    default: return "unsupported";
    }
}

static uint64_t test_pattern_digest(const uint8_t *bytes, size_t length)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < length; ++i) {
        hash ^= bytes[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void fill_known_test_pattern(uint8_t *pixels)
{
    static const uint32_t colors[4] = {
        UINT32_C(0x00ff0000), UINT32_C(0x0000ff00),
        UINT32_C(0x000000ff), UINT32_C(0x00ffffff)
    };
    for (uint32_t y = 0; y < GPU_TEST_RESOURCE_HEIGHT; ++y) {
        for (uint32_t x = 0; x < GPU_TEST_RESOURCE_WIDTH; ++x) {
            uint32_t quadrant = (y >= GPU_TEST_RESOURCE_HEIGHT / 2u ? 2u : 0u) +
                                (x >= GPU_TEST_RESOURCE_WIDTH / 2u ? 1u : 0u);
            uint32_t pixel = colors[quadrant];
            size_t offset = ((size_t)y * GPU_TEST_RESOURCE_WIDTH + x) * 4u;
            pixels[offset + 0] = (uint8_t)pixel;
            pixels[offset + 1] = (uint8_t)(pixel >> 8);
            pixels[offset + 2] = (uint8_t)(pixel >> 16);
            pixels[offset + 3] = 0;
        }
    }
}

static bool wait_for_scanout_host_token(const char *stage)
{
    struct gate_line expected_line = {.valid = true};
    gate_line_text(&expected_line, "SEYRIX_GPU_SCANOUT_");
    gate_line_text(&expected_line, stage);
    gate_line_text(&expected_line, " run_id=");
    gate_line_text(&expected_line, gpu.run_id);
    gate_line_bytes_hex(&expected_line, " challenge=", gpu.gate_challenge,
                        sizeof(gpu.gate_challenge));
    gate_line_text(&expected_line, "\n");
    if (!expected_line.valid || !timer_period_ns()) { return false; }
    uint64_t timeout = GPU_SCANOUT_TOKEN_TIMEOUT_NS / timer_period_ns() +
        (GPU_SCANOUT_TOKEN_TIMEOUT_NS % timer_period_ns() != 0);
    uint64_t start = kernel_ticks();
    if (!timeout || timeout > UINT64_MAX - start) { return false; }
    uint8_t received[sizeof(expected_line.text)];
    if (!gate_read_exact(received, expected_line.length, start + timeout)) { return false; }
    return memcmp(received, expected_line.text, expected_line.length) == 0;
}

static VGPU_HOST_UNUSED bool run_scoped_resource_experiment(struct virtio_gpu_state *state,
                                           bool scanout_experiment)
{
    struct virtio_gpu_output_state *output;
    struct dma_region buffer = {0};
    struct display_submit_request backing = {0};
    uint64_t page_physical[GPU_TEST_RESOURCE_PAGES];
    uint32_t resource_id = 0;
    bool backing_exposed = false;
    bool scanout_selected = false;
    const struct vgpu_rect quadrants[4] = {
        {.x = 0, .y = 0, .width = 32, .height = 32},
        {.x = 32, .y = 0, .width = 32, .height = 32},
        {.x = 0, .y = 32, .width = 32, .height = 32},
        {.x = 32, .y = 32, .width = 32, .height = 32}
    };
    const struct vgpu_rect whole = {
        .x = 0, .y = 0, .width = GPU_TEST_RESOURCE_WIDTH,
        .height = GPU_TEST_RESOURCE_HEIGHT
    };

    if (!state || state != &gpu || !state->output_count) { return false; }
    output = &state->outputs[0];
    state->scanout_test_output = 0;
    state->scoped_test_active = true;
    if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE ||
        !authorized_for_resource_ops(state) ||
        (scanout_experiment && !authorized_for_scanout(state)) ||
        (!scanout_experiment &&
         state->authorization.operation != VGPU_AUTH_OPERATION_GPU_RESOURCE_2D) ||
        output->active_resource_id || output->backing_dma.count ||
        !dma_alloc_pages(&buffer, GPU_TEST_RESOURCE_PAGES)) {
        return false;
    }
    for (uint32_t i = 0; i < GPU_TEST_RESOURCE_PAGES; ++i) {
        page_physical[i] = buffer.physical + (uint64_t)i * PAGE_SIZE;
    }
    fill_known_test_pattern((uint8_t *)buffer.address);
    log_text("SEYRIX_GPU_TEST_PATTERN width=64 height=64 format=XRGB8888 fnv64=");
    log_hex("value ", test_pattern_digest((const uint8_t *)buffer.address,
                                           GPU_TEST_RESOURCE_BYTES));
    if (!resource_create(state, output, &resource_id, GPU_TEST_RESOURCE_WIDTH,
                         GPU_TEST_RESOURCE_HEIGHT)) { goto fail; }
    backing.width = GPU_TEST_RESOURCE_WIDTH;
    backing.height = GPU_TEST_RESOURCE_HEIGHT;
    backing.stride = GPU_TEST_RESOURCE_WIDTH * 4u;
    backing.format = DISPLAY_FORMAT_XRGB8888;
    backing.byte_size = GPU_TEST_RESOURCE_BYTES;
    backing.page_count = GPU_TEST_RESOURCE_PAGES;
    backing.page_physical = page_physical;
    if (!attach_backing(state, output, resource_id, &backing, &backing_exposed)) { goto fail; }
    log_text("SEYRIX_GPU_RESOURCE_ATTACHED id="); log_hex("value ", resource_id);
    log_text("SEYRIX_GPU_RESOURCE_BACKING count=4 bytes=16384 page_size=4096 dma=identity ownership=device\n");
    for (size_t i = 0; i < sizeof(quadrants) / sizeof(quadrants[0]); ++i) {
        if (!transfer_to_host(state, output, resource_id, GPU_TEST_RESOURCE_WIDTH,
                              GPU_TEST_RESOURCE_HEIGHT, &quadrants[i]) ||
            !resource_flush(state, output, resource_id, GPU_TEST_RESOURCE_WIDTH,
                            GPU_TEST_RESOURCE_HEIGHT, &quadrants[i])) { goto fail; }
    }
    if (!transfer_to_host(state, output, resource_id, GPU_TEST_RESOURCE_WIDTH,
                          GPU_TEST_RESOURCE_HEIGHT, &whole) ||
        !resource_flush(state, output, resource_id, GPU_TEST_RESOURCE_WIDTH,
                        GPU_TEST_RESOURCE_HEIGHT, &whole)) { goto fail; }
    log_text("SEYRIX_GPU_RESOURCE_ONLY_COMPLETE id="); log_hex("value ", resource_id);
    log_text("fence="); log_hex("value ", state->last_completed_fence);
    log_text("rectangles=5 scanout_commands=0 presentation=unconfigured\n");

    if (scanout_experiment) {
        struct gate_line ready = {.valid = true};
        gate_line_text(&ready, "SEYRIX_GPU_SCANOUT_READY run_id=");
        gate_line_text(&ready, state->run_id);
        gate_line_bytes_hex(&ready, " challenge=", state->gate_challenge,
                            sizeof(state->gate_challenge));
        gate_line_text(&ready, " resource_id=");
        gate_line_hex(&ready, "value", resource_id, 8);
        gate_line_text(&ready, " fence=");
        gate_line_hex(&ready, "value", state->last_completed_fence, 16);
        gate_line_text(&ready, "\n");
        if (!ready.valid) { goto fail; }
        log_text(ready.text);
        if (!wait_for_scanout_host_token("GO")) {
            log_text("SEYRIX_GPU_SCANOUT_BLOCKED reason=host-preflight-timeout\n");
            goto fail;
        }
        state->scanout_test_resource_id = resource_id;
        state->scanout_preflight_approved = true;
        if (!set_scanout(state, output, resource_id, &whole)) { goto fail; }
        output->active_resource_id = resource_id;
        scanout_selected = true;
        if (!resource_flush(state, output, resource_id, GPU_TEST_RESOURCE_WIDTH,
                            GPU_TEST_RESOURCE_HEIGHT, &whole)) { goto fail; }
        log_text("SEYRIX_GPU_SCANOUT_PROTOCOL_PRESENTED id="); log_hex("value ", resource_id);
        log_text("fence="); log_hex("value ", state->last_completed_fence);
        log_text(" vblank=unverified\n");
        if (!wait_for_scanout_host_token("CLEANUP")) {
            log_text("SEYRIX_GPU_SCANOUT_BLOCKED reason=host-cleanup-timeout\n");
            goto fail;
        }
        if (!set_scanout(state, output, 0, 0)) { goto fail; }
        output->active_resource_id = 0;
        scanout_selected = false;
        state->scanout_preflight_approved = false;
        state->scanout_test_resource_id = 0;
        log_text("SEYRIX_GPU_SCANOUT_CLEARED id="); log_hex("value ", resource_id);
        log_text("fence="); log_hex("value ", state->last_completed_fence); log_text("\n");
    }

    if (!detach_backing(state, output, resource_id) ||
        !dma_sg_device_complete(&output->backing_dma) ||
        !dma_sg_unpin(&output->backing_dma) || !dma_release(&buffer) ||
        !resource_unref(state, output, resource_id)) { goto fail; }
    forget_resource(output, resource_id);
    log_text("SEYRIX_GPU_RESOURCE_DESTROYED id="); log_hex("value ", resource_id);
    log_text("fence="); log_hex("value ", state->last_completed_fence);
    log_text(" dma_pages_released=4 pinned=0 quarantined=0\n");
    state->scanout_preflight_approved = false;
    state->scanout_test_resource_id = 0;
    return true;

fail:
    if (scanout_selected) {
        if (state->lifecycle == VGPU_LIFECYCLE_ACTIVE && set_scanout(state, output, 0, 0)) {
            output->active_resource_id = 0;
            scanout_selected = false;
        }
    }
    if (output->backing_dma.count) {
        if (!backing_exposed && output->backing_dma.ownership == DMA_OWNERSHIP_CPU) {
            (void)dma_sg_unpin(&output->backing_dma);
        } else {
            dma_sg_quarantine(&output->backing_dma);
        }
    }
    if (buffer.physical) {
        if (backing_exposed) { dma_quarantine(&buffer); }
        else { (void)dma_release(&buffer); }
    }
    if (state->lifecycle == VGPU_LIFECYCLE_ACTIVE && resource_id && !backing_exposed) {
        if (resource_unref(state, output, resource_id)) { forget_resource(output, resource_id); }
        else { lifecycle_fail(state); }
    }
    state->scanout_preflight_approved = false;
    state->scanout_test_resource_id = 0;
    log_text("SEYRIX_GPU_RESOURCE_FAILED lifecycle=failed-or-quarantined\n");
    return false;
}

static bool framebuffer_matches_profile(struct framebuffer_ownership_observation *fb)
{
    if (!framebuffer_ownership_observe(fb) || !framebuffer_mapping_stable()) { return false; }
    return fb->physical == GPU_EXPECTED_VGA_BAR0 && fb->bytes == GPU_EXPECTED_FRAMEBUFFER_SIZE &&
           fb->width == GPU_EXPECTED_WIDTH && fb->height == GPU_EXPECTED_HEIGHT &&
           fb->pitch == GPU_EXPECTED_STRIDE && fb->bpp == 32 &&
           fb->selected_index == 0 && fb->framebuffer_count == 1;
}

static VGPU_HOST_UNUSED bool guest_passive_identity_valid(uint16_t *command, uint16_t *vga_command,
                                         struct framebuffer_ownership_observation *fb)
{
    if (gpu.lifecycle == VGPU_LIFECYCLE_FAILED || !gpu.pci.vendor_id || !gpu.vga.vendor_id ||
        gpu.pci.segment || gpu.pci.bus != GPU_EXPECTED_BDF_BUS ||
        gpu.pci.device != GPU_EXPECTED_BDF_DEVICE || gpu.pci.function ||
        gpu.pci.class_code != 0x03 || gpu.pci.subclass != 0x80 || gpu.pci.prog_if != 0 ||
        gpu.pci.vendor_id != VGPU_PCI_VENDOR_ID ||
        gpu.pci.device_id != VGPU_PCI_DEVICE_ID || gpu.vga.segment || gpu.vga.bus ||
        gpu.vga.device != GPU_EXPECTED_VGA_DEVICE || gpu.vga.function ||
        gpu.vga.class_code != 0x03 || gpu.vga.subclass != 0 || gpu.vga.prog_if != 0 ||
        gpu.display_device_count != 2 || gpu.virtio_device_count != 1 ||
        !gpu.pci.bars[1].assigned || gpu.pci.bars[1].io || gpu.pci.bars[1].upper_half ||
        gpu.pci.bars[1].base != GPU_EXPECTED_BAR1 ||
        !gpu.pci.bars[4].assigned || gpu.pci.bars[4].io || gpu.pci.bars[4].upper_half ||
        gpu.pci.bars[4].base != GPU_EXPECTED_BAR4 ||
        !gpu.vga.bars[0].assigned || gpu.vga.bars[0].io || gpu.vga.bars[0].upper_half ||
        gpu.vga.bars[0].base != GPU_EXPECTED_VGA_BAR0 ||
        !pci_config_read16(gpu.pci, 4, command) || *command != UINT16_C(0x0103) ||
        (*command & PCI_COMMAND_BUS_MASTER) ||
        !pci_config_read16(gpu.vga, 4, vga_command) ||
        *vga_command != UINT16_C(0x0103) || (*vga_command & PCI_COMMAND_BUS_MASTER) ||
        !framebuffer_matches_profile(fb)) {
        return false;
    }
    return true;
}

static VGPU_HOST_UNUSED bool probed_resources_match_profile(void)
{
    const struct pci_bar *bar1 = &gpu.bars[1], *bar4 = &gpu.bars[4];
    uint64_t fb_start = GPU_EXPECTED_VGA_BAR0;
    uint64_t fb_end = fb_start + GPU_EXPECTED_FRAMEBUFFER_SIZE;
    if (!gpu.bar_valid[1] || !gpu.bar_valid[4] || !bar1->assigned || !bar4->assigned ||
        bar1->io || bar4->io || bar1->base != GPU_EXPECTED_BAR1 ||
        bar1->size != GPU_EXPECTED_BAR1_SIZE || bar4->base != GPU_EXPECTED_BAR4 ||
        bar4->size != GPU_EXPECTED_BAR4_SIZE || bar1->base > UINT64_MAX - bar1->size ||
        bar4->base > UINT64_MAX - bar4->size) { return false; }
    bool bar1_overlap = fb_start < bar1->base + bar1->size && bar1->base < fb_end;
    bool bar4_overlap = fb_start < bar4->base + bar4->size && bar4->base < fb_end;
    return !bar1_overlap && !bar4_overlap;
}

static bool auth_claims_match_current(uint16_t command, uint16_t vga_command,
                                     const struct framebuffer_ownership_observation *fb)
{
    struct vgpu_auth_claims current;
    if (!fill_expected_claims(command, vga_command, gpu.gate_challenge, fb, &current)) { return false; }
    const struct vgpu_auth_device_claim *a = &current.gpu, *b = &gpu.authorization.gpu;
    const struct vgpu_auth_vga_claim *av = &current.vga, *bv = &gpu.authorization.vga;
    const struct vgpu_auth_framebuffer_claim *af = &current.framebuffer;
    const struct vgpu_auth_framebuffer_claim *bf = &gpu.authorization.framebuffer;
    return current.protocol_version == gpu.authorization.protocol_version &&
        current.operation == gpu.authorization.operation &&
        memcmp(current.run_id, gpu.authorization.run_id, sizeof(current.run_id)) == 0 &&
        memcmp(current.challenge, gpu.authorization.challenge, sizeof(current.challenge)) == 0 &&
        memcmp(current.profile_sha256, gpu.authorization.profile_sha256, 32) == 0 &&
        memcmp(current.qemu_sha256, gpu.authorization.qemu_sha256, 32) == 0 &&
        memcmp(current.bios_sha256, gpu.authorization.bios_sha256, 32) == 0 &&
        memcmp(current.vga_rom_sha256, gpu.authorization.vga_rom_sha256, 32) == 0 &&
        a->segment == b->segment && a->bus == b->bus && a->device == b->device &&
        a->function == b->function && a->vendor_id == b->vendor_id &&
        a->device_id == b->device_id && a->class_code == b->class_code &&
        a->subclass == b->subclass && a->prog_if == b->prog_if && a->command == b->command &&
        a->bar1_base == b->bar1_base && a->bar1_size == b->bar1_size &&
        a->bar4_base == b->bar4_base && a->bar4_size == b->bar4_size &&
        av->segment == bv->segment && av->bus == bv->bus && av->device == bv->device &&
        av->function == bv->function && av->vendor_id == bv->vendor_id &&
        av->device_id == bv->device_id && av->class_code == bv->class_code &&
        av->subclass == bv->subclass && av->prog_if == bv->prog_if && av->command == bv->command &&
        av->bar0_base == bv->bar0_base && av->bar0_size == bv->bar0_size &&
        af->physical == bf->physical && af->bytes == bf->bytes && af->width == bf->width &&
        af->height == bf->height && af->pitch == bf->pitch && af->bpp == bf->bpp &&
        af->selected_index == bf->selected_index &&
        af->framebuffer_count == bf->framebuffer_count && af->mapping_stable == bf->mapping_stable;
}

static bool live_pci_identity_matches(struct pci_device device,
                                      uint16_t segment, uint8_t bus, uint8_t slot,
                                      uint8_t function, uint16_t vendor, uint16_t product,
                                      uint8_t class_code, uint8_t subclass, uint8_t prog_if,
                                      uint16_t command)
{
    uint32_t id, class_revision;
    uint16_t current_command;
    return device.segment == segment && device.bus == bus && device.device == slot &&
        device.function == function && pci_config_read32(device, 0, &id) &&
        pci_config_read32(device, 8, &class_revision) &&
        pci_config_read16(device, 4, &current_command) &&
        (uint16_t)id == vendor && (uint16_t)(id >> 16) == product &&
        (uint8_t)(class_revision >> 24) == class_code &&
        (uint8_t)(class_revision >> 16) == subclass &&
        (uint8_t)(class_revision >> 8) == prog_if && current_command == command;
}

static bool live_mmio_bar_base_matches(struct pci_device device, unsigned int index,
                                       uint64_t expected_base)
{
    uint32_t low, high = 0;
    if (index >= 6 || !pci_config_read32(device, 16u + 4u * index, &low) ||
        low == UINT32_MAX || !low || (low & 1u)) { return false; }
    unsigned int type = (low >> 1) & 3u;
    bool wide = type == 2u;
    if ((type != 0u && !wide) || (wide && (index == 5 ||
        !pci_config_read32(device, 20u + 4u * index, &high)))) { return false; }
    uint64_t base = (wide ? (uint64_t)high << 32 : 0) | (low & ~UINT32_C(15));
    return base == expected_base;
}

static VGPU_HOST_UNUSED bool authorized_live_claims_match(uint16_t command, uint16_t vga_command,
                                         const struct framebuffer_ownership_observation *fb)
{
    const struct vgpu_auth_device_claim *gpu_claim = &gpu.authorization.gpu;
    const struct vgpu_auth_vga_claim *vga_claim = &gpu.authorization.vga;
    return auth_claims_match_current(command, vga_command, fb) &&
        live_pci_identity_matches(gpu.pci, gpu_claim->segment, gpu_claim->bus,
            gpu_claim->device, gpu_claim->function, gpu_claim->vendor_id, gpu_claim->device_id,
            gpu_claim->class_code, gpu_claim->subclass, gpu_claim->prog_if, gpu_claim->command) &&
        live_pci_identity_matches(gpu.vga, vga_claim->segment, vga_claim->bus,
            vga_claim->device, vga_claim->function, vga_claim->vendor_id, vga_claim->device_id,
            vga_claim->class_code, vga_claim->subclass, vga_claim->prog_if, vga_claim->command) &&
        live_mmio_bar_base_matches(gpu.pci, 1, gpu_claim->bar1_base) &&
        live_mmio_bar_base_matches(gpu.pci, 4, gpu_claim->bar4_base) &&
        live_mmio_bar_base_matches(gpu.vga, 0, vga_claim->bar0_base);
}

static bool two_output_claim_modes_match_state(const struct virtio_gpu_state *state)
{
    if (!state || state->output_count != VGPU_AUTH_TWO_OUTPUT_COUNT) { return false; }
    const struct vgpu_auth_two_output_claim *scope =
        &state->mutation_authorization.two_output;
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        const struct virtio_gpu_output_state *output = &state->outputs[i];
        const struct vgpu_auth_rect_claim *mode = &scope->modes[i];
        if (!output->discovered || output->failed || !output->edid_valid ||
            output->output_index != i || output->scanout_id != scope->scanout_ids[i] ||
            output->x != mode->x || output->y != mode->y ||
            output->width != mode->width || output->height != mode->height) { return false; }
    }
    return true;
}

#ifndef SEYRIX_VGPU_HOST_TEST
static bool two_output_modes_match_device(struct virtio_gpu_state *state)
{
    struct vgpu_config config;
    struct vgpu_resp_display_info *response;
    struct vgpu_resp_display_info display_info;
    if (!two_output_claim_modes_match_state(state) ||
        !stable_config(state, &config) || config.num_scanouts != VGPU_AUTH_TWO_OUTPUT_COUNT ||
        !issue_display_info(state, &response, config.num_scanouts)) { return false; }
    memcpy(&display_info, response, sizeof(display_info));
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        const struct virtio_gpu_output_state *output = &state->outputs[i];
        const struct vgpu_display_one *scanout = &display_info.scanouts[i];
        if (!scanout->enabled || !output->discovered || !output->edid_valid ||
            output->scanout_id != i || scanout->rect.x != output->x ||
            scanout->rect.y != output->y || scanout->rect.width != output->width ||
            scanout->rect.height != output->height) { return false; }
        uint32_t edid_bound = 0;
        if (!issue_edid(state, i, &edid_bound) || !edid_bound) { return false; }
    }
    return true;
}

static void emit_two_output_ready(void)
{
    struct gate_line line = {.valid = true};
    gate_line_text(&line, "SEYRIX_GPU_OUTPUTS_READY run_id=");
    gate_line_text(&line, gpu.run_id);
    gate_line_bytes_hex(&line, " challenge=", gpu.gate_challenge,
                        sizeof(gpu.gate_challenge));
    gate_line_text(&line, " output_count=2");
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        const struct virtio_gpu_output_state *output = &gpu.outputs[i];
        char field[32] = " scanout0_id";
        field[8] = (char)('0' + i);
        gate_line_hex(&line, field, output->scanout_id, 2);
        memcpy(field, " scanout0_enabled", sizeof(" scanout0_enabled"));
        field[8] = (char)('0' + i);
        gate_line_hex(&line, field, output->discovered ? 1u : 0u, 1);
        memcpy(field, " scanout0_x", sizeof(" scanout0_x"));
        field[8] = (char)('0' + i);
        gate_line_hex(&line, field, output->x, 8);
        memcpy(field, " scanout0_y", sizeof(" scanout0_y"));
        field[8] = (char)('0' + i);
        gate_line_hex(&line, field, output->y, 8);
        memcpy(field, " scanout0_width", sizeof(" scanout0_width"));
        field[8] = (char)('0' + i);
        gate_line_hex(&line, field, output->width, 8);
        memcpy(field, " scanout0_height", sizeof(" scanout0_height"));
        field[8] = (char)('0' + i);
        gate_line_hex(&line, field, output->height, 8);
        memcpy(field, " scanout0_edid_valid", sizeof(" scanout0_edid_valid"));
        field[8] = (char)('0' + i);
        gate_line_hex(&line, field, output->edid_valid ? 1u : 0u, 1);
    }
    gate_line_text(&line, " edid_valid_mask=0x3\n");
    if (line.valid) { log_text(line.text); }
    else { log_text("SEYRIX_GPU_GATE_BLOCKED reason=two-output-ready-record-overflow\n"); }
}

static bool authorize_two_output_mutations(uint16_t command, uint16_t vga_command,
                                           const struct framebuffer_ownership_observation *fb)
{
    struct vgpu_auth_claims expected;
    enum vgpu_auth_error auth_error = VGPU_AUTH_ERR_LENGTH;
    uint8_t old_operation = gpu.requested_operation;
    uint16_t live_command = 0, live_vga_command = 0;
    struct framebuffer_ownership_observation live_fb;
    gpu.two_output_host_preflight_approved = false;
    if (!fb || !pci_config_read16(gpu.pci, 4, &live_command) ||
        !pci_config_read16(gpu.vga, 4, &live_vga_command) ||
        live_command != gpu.authorization.gpu.command ||
        live_vga_command != gpu.authorization.vga.command ||
        !framebuffer_matches_profile(&live_fb) ||
        !authorized_live_claims_match(live_command, live_vga_command, &live_fb) ||
        command != live_command || vga_command != live_vga_command ||
        fb->physical != live_fb.physical || fb->bytes != live_fb.bytes ||
        fb->width != live_fb.width || fb->height != live_fb.height ||
        fb->pitch != live_fb.pitch || fb->bpp != live_fb.bpp ||
        gpu.output_count != VGPU_AUTH_TWO_OUTPUT_COUNT ||
        !gpu.outputs[0].edid_valid || !gpu.outputs[1].edid_valid) { return false; }
    emit_two_output_ready();
    gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS;
    bool claims_ready = fill_expected_claims(live_command, live_vga_command,
                                              gpu.gate_challenge, &live_fb, &expected);
    gpu.requested_operation = old_operation;
    if (!claims_ready || !wait_for_gate_authorization_session(
            &gpu.mutation_authorization_session, &expected,
            &gpu.mutation_authorization, &auth_error, true)) {
        log_text("SEYRIX_GPU_TWO_OUTPUT_BLOCKED run_id=");
        log_text(gpu.run_id);
        log_text(" reason=");
        log_text(vgpu_auth_error_name(auth_error));
        log_text("\n");
        return false;
    }
    if (!two_output_modes_match_device(&gpu) ||
        !pci_config_read16(gpu.pci, 4, &live_command) ||
        !pci_config_read16(gpu.vga, 4, &live_vga_command) ||
        live_command != gpu.authorization.gpu.command ||
        live_vga_command != gpu.authorization.vga.command ||
        !framebuffer_matches_profile(&live_fb) ||
        !authorized_live_claims_match(live_command, live_vga_command, &live_fb)) {
        gpu.mutation_authorization_session.accepted = false;
        log_text("SEYRIX_GPU_TWO_OUTPUT_BLOCKED run_id=");
        log_text(gpu.run_id);
        log_text(" reason=post-grant-observation-changed\n");
        return false;
    }
    struct gate_line accepted = {.valid = true};
    gate_line_text(&accepted, "SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id=");
    gate_line_text(&accepted, gpu.run_id);
    gate_line_bytes_hex(&accepted, " challenge=", gpu.gate_challenge,
                        sizeof(gpu.gate_challenge));
    gate_line_bytes_hex(&accepted, " evidence_sha256=",
                        gpu.mutation_authorization.evidence_sha256,
                        sizeof(gpu.mutation_authorization.evidence_sha256));
    gate_line_text(&accepted, " protocol_version=0x0003 operation=virtio-gpu-two-output\n");
    if (!accepted.valid) { return false; }
    log_text(accepted.text);
    gpu.two_output_host_preflight_approved = true;
    return true;
}
#else
static bool two_output_modes_match_device(struct virtio_gpu_state *state)
{
    return two_output_claim_modes_match_state(state);
}
#endif

static bool two_output_base_claims_equal(const struct vgpu_auth_claims *a,
                                         const struct vgpu_auth_claims *b)
{
    const struct vgpu_auth_device_claim *ag = &a->gpu, *bg = &b->gpu;
    const struct vgpu_auth_vga_claim *av = &a->vga, *bv = &b->vga;
    const struct vgpu_auth_framebuffer_claim *af = &a->framebuffer, *bf = &b->framebuffer;
    return memcmp(a->run_id, b->run_id, sizeof(a->run_id)) == 0 &&
        memcmp(a->challenge, b->challenge, sizeof(a->challenge)) == 0 &&
        memcmp(a->profile_sha256, b->profile_sha256, sizeof(a->profile_sha256)) == 0 &&
        memcmp(a->qemu_sha256, b->qemu_sha256, sizeof(a->qemu_sha256)) == 0 &&
        memcmp(a->bios_sha256, b->bios_sha256, sizeof(a->bios_sha256)) == 0 &&
        memcmp(a->vga_rom_sha256, b->vga_rom_sha256, sizeof(a->vga_rom_sha256)) == 0 &&
        memcmp(a->iso_sha256, b->iso_sha256, sizeof(a->iso_sha256)) == 0 &&
        ag->segment == bg->segment && ag->bus == bg->bus && ag->device == bg->device &&
        ag->function == bg->function && ag->vendor_id == bg->vendor_id &&
        ag->device_id == bg->device_id && ag->class_code == bg->class_code &&
        ag->subclass == bg->subclass && ag->prog_if == bg->prog_if &&
        ag->command == bg->command && ag->bar1_base == bg->bar1_base &&
        ag->bar1_size == bg->bar1_size && ag->bar4_base == bg->bar4_base &&
        ag->bar4_size == bg->bar4_size &&
        av->segment == bv->segment && av->bus == bv->bus && av->device == bv->device &&
        av->function == bv->function && av->vendor_id == bv->vendor_id &&
        av->device_id == bv->device_id && av->class_code == bv->class_code &&
        av->subclass == bv->subclass && av->prog_if == bv->prog_if &&
        av->command == bv->command && av->bar0_base == bv->bar0_base &&
        av->bar0_size == bv->bar0_size &&
        af->physical == bf->physical && af->bytes == bf->bytes &&
        af->width == bf->width && af->height == bf->height && af->pitch == bf->pitch &&
        af->bpp == bf->bpp && af->selected_index == bf->selected_index &&
        af->framebuffer_count == bf->framebuffer_count &&
        af->mapping_stable == bf->mapping_stable;
}

static bool two_output_evidence_present(const uint8_t evidence[32])
{
    uint8_t combined = 0;
    for (size_t i = 0; i < 32; ++i) { combined |= evidence[i]; }
    return combined != 0;
}

static bool two_output_scope_exact(const struct vgpu_auth_two_output_claim *scope)
{
    return scope->max_age_ms == VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS &&
        scope->max_outputs == VGPU_AUTH_TWO_OUTPUT_COUNT &&
        scope->output_count == VGPU_AUTH_TWO_OUTPUT_COUNT &&
        scope->scanout_ids[0] == 0 && scope->scanout_ids[1] == 1 &&
        scope->edid_valid_mask == 3 &&
        scope->resource_format == VGPU_AUTH_TWO_OUTPUT_RESOURCE_FORMAT_XRGB8888 &&
        scope->per_output_max_resources[0] == 1 &&
        scope->per_output_max_resources[1] == 1 &&
        scope->per_output_max_bytes[0] == GPU_TEST_RESOURCE_BYTES &&
        scope->per_output_max_bytes[1] == GPU_TEST_RESOURCE_BYTES &&
        scope->per_output_max_pages[0] == GPU_TEST_RESOURCE_PAGES &&
        scope->per_output_max_pages[1] == GPU_TEST_RESOURCE_PAGES &&
        scope->aggregate_max_resources == 2 &&
        scope->aggregate_max_bytes == UINT64_C(2) * GPU_TEST_RESOURCE_BYTES &&
        scope->aggregate_max_pages == 2 * GPU_TEST_RESOURCE_PAGES &&
        scope->command_mask == VGPU_AUTH_TWO_OUTPUT_COMMAND_MASK;
}

static bool two_output_authorization_context_valid(const struct virtio_gpu_state *state)
{
    uint8_t expected_run_id[16];
    if (!state || !state->two_output_v3 || !state->two_output_host_preflight_approved ||
        state != &gpu || !run_id_bytes(expected_run_id) ||
        !state->authorization_session.accepted ||
        state->authorization.verifier_result != VGPU_AUTH_RESULT_VERIFIED ||
        state->authorization.protocol_version != VGPU_AUTH_TWO_OUTPUT_VERSION ||
        state->authorization.operation != VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY ||
        !state->mutation_authorization_session.accepted ||
        state->mutation_authorization.verifier_result != VGPU_AUTH_RESULT_VERIFIED ||
        state->mutation_authorization.protocol_version != VGPU_AUTH_TWO_OUTPUT_VERSION ||
        state->mutation_authorization.operation != VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS ||
        !two_output_scope_exact(&state->mutation_authorization.two_output) ||
        !two_output_grant_fresh(state) ||
        memcmp(state->authorization.run_id, expected_run_id, sizeof(expected_run_id)) != 0 ||
        memcmp(state->authorization.challenge, state->gate_challenge,
               sizeof(state->gate_challenge)) != 0 ||
        !two_output_evidence_present(state->authorization.evidence_sha256) ||
        !two_output_evidence_present(state->mutation_authorization.evidence_sha256) ||
        !two_output_base_claims_equal(&state->authorization,
                                      &state->mutation_authorization) ||
        !two_output_claim_modes_match_state(state)) { return false; }
#ifndef SEYRIX_VGPU_HOST_TEST
    uint16_t command = 0, vga_command = 0;
    struct framebuffer_ownership_observation fb;
    if (!pci_config_read16(state->pci, 4, &command) ||
        !pci_config_read16(state->vga, 4, &vga_command) ||
        command != state->authorization.gpu.command ||
        vga_command != state->authorization.vga.command ||
        !framebuffer_matches_profile(&fb) ||
        !authorized_live_claims_match(command, vga_command, &fb) ||
        !two_output_modes_match_device((struct virtio_gpu_state *)state)) { return false; }
#else
    if (!two_output_modes_match_device((struct virtio_gpu_state *)state)) { return false; }
#endif
    return true;
}

static bool two_output_authorization_ready(const struct virtio_gpu_state *state)
{
    if (!two_output_authorization_context_valid(state)) { return false; }
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        const struct virtio_gpu_output_state *output = &state->outputs[i];
        if (output->resource_count || output->resource_bytes || output->active_resource_id ||
            output->backing_dma.count || output->backing_dma.ownership != DMA_OWNERSHIP_NONE ||
            output->two_output_buffer.physical || output->two_output_resource_id ||
            output->two_output_phase != TWO_OUTPUT_PHASE_IDLE ||
            output->authorized_scanout_selected || output->authorized_successful_transfers ||
            output->authorized_successful_flushes) { return false; }
        for (uint32_t command = 0; command < 7; ++command) {
            if (state->two_output_command_counts[i][command]) { return false; }
        }
    }
    return true;
}

static void fill_two_output_pattern(uint8_t *pixels, uint32_t output_index)
{
    static const uint32_t colors[2][4] = {
        {UINT32_C(0x00ff0000), UINT32_C(0x0000ff00),
         UINT32_C(0x000000ff), UINT32_C(0x00ffffff)},
        {UINT32_C(0x000000ff), UINT32_C(0x00ffffff),
         UINT32_C(0x00ff0000), UINT32_C(0x0000ff00)}
    };
    for (uint32_t y = 0; y < GPU_TEST_RESOURCE_HEIGHT; ++y) {
        for (uint32_t x = 0; x < GPU_TEST_RESOURCE_WIDTH; ++x) {
            uint32_t quadrant = (y >= GPU_TEST_RESOURCE_HEIGHT / 2u ? 2u : 0u) +
                                (x >= GPU_TEST_RESOURCE_WIDTH / 2u ? 1u : 0u);
            uint32_t pixel = colors[output_index][quadrant];
            size_t offset = ((size_t)y * GPU_TEST_RESOURCE_WIDTH + x) * 4u;
            pixels[offset + 0] = (uint8_t)pixel;
            pixels[offset + 1] = (uint8_t)(pixel >> 8);
            pixels[offset + 2] = (uint8_t)(pixel >> 16);
            pixels[offset + 3] = 0;
        }
    }
}

enum {
    GPU_TWO_OUTPUT_ACK_MAGIC_BYTES = 8,
    GPU_TWO_OUTPUT_ACK_FRAME_BYTES = GPU_TWO_OUTPUT_ACK_MAGIC_BYTES + VGPU_AUTH_SIGNATURE_BYTES
};

static const uint8_t two_output_start_magic[GPU_TWO_OUTPUT_ACK_MAGIC_BYTES] = {
    'S', 'Y', 'X', '2', 'S', 'T', '0', '1'
};
static const uint8_t two_output_commit_magic[GPU_TWO_OUTPUT_ACK_MAGIC_BYTES] = {
    'S', 'Y', 'X', '2', 'C', 'M', '0', '1'
};
static const uint8_t two_output_ack_domain[] = "SEYRIX_GPU_TWO_OUTPUT_HOST_ACK_V1";

static size_t two_output_host_ack_payload(const struct virtio_gpu_state *state,
                                          const uint8_t magic[GPU_TWO_OUTPUT_ACK_MAGIC_BYTES],
                                          uint8_t *payload, size_t capacity)
{
    const size_t required = sizeof(two_output_ack_domain) + GPU_TWO_OUTPUT_ACK_MAGIC_BYTES +
        sizeof(state->authorization.run_id) + sizeof(state->gate_challenge) +
        sizeof(state->mutation_authorization.evidence_sha256);
    if (!state || !magic || !payload || capacity < required) { return 0; }
    size_t offset = 0;
    memcpy(payload + offset, two_output_ack_domain, sizeof(two_output_ack_domain));
    offset += sizeof(two_output_ack_domain);
    memcpy(payload + offset, magic, GPU_TWO_OUTPUT_ACK_MAGIC_BYTES);
    offset += GPU_TWO_OUTPUT_ACK_MAGIC_BYTES;
    memcpy(payload + offset, state->authorization.run_id, sizeof(state->authorization.run_id));
    offset += sizeof(state->authorization.run_id);
    memcpy(payload + offset, state->gate_challenge, sizeof(state->gate_challenge));
    offset += sizeof(state->gate_challenge);
    memcpy(payload + offset, state->mutation_authorization.evidence_sha256,
           sizeof(state->mutation_authorization.evidence_sha256));
    return offset + sizeof(state->mutation_authorization.evidence_sha256);
}

static bool two_output_host_ack_frame_valid(
    const struct virtio_gpu_state *state,
    const uint8_t frame[GPU_TWO_OUTPUT_ACK_FRAME_BYTES],
    const uint8_t magic[GPU_TWO_OUTPUT_ACK_MAGIC_BYTES])
{
    uint8_t payload[sizeof(two_output_ack_domain) + GPU_TWO_OUTPUT_ACK_MAGIC_BYTES +
                    16 + 32 + 32];
    size_t payload_bytes;
    if (!state || !frame || !magic ||
        memcmp(frame, magic, GPU_TWO_OUTPUT_ACK_MAGIC_BYTES) != 0) { return false; }
    payload_bytes = two_output_host_ack_payload(state, magic, payload, sizeof(payload));
    return payload_bytes && vgpu_auth_verify_detached(
        payload, payload_bytes, frame + GPU_TWO_OUTPUT_ACK_MAGIC_BYTES);
}

#ifdef SEYRIX_VGPU_HOST_TEST
static void host_prepare_two_output_ack_frame(
    struct virtio_gpu_state *state,
    const uint8_t magic[GPU_TWO_OUTPUT_ACK_MAGIC_BYTES],
    uint8_t frame[GPU_TWO_OUTPUT_ACK_FRAME_BYTES],
    bool sign_for_mismatched_challenge, bool forge_signature)
{
    uint8_t payload[sizeof(two_output_ack_domain) + GPU_TWO_OUTPUT_ACK_MAGIC_BYTES +
                    16 + 32 + 32];
    uint8_t saved_challenge_byte = 0;
    size_t payload_bytes;
    memset(frame, 0, GPU_TWO_OUTPUT_ACK_FRAME_BYTES);
    if (!state || !magic) { return; }
    if (sign_for_mismatched_challenge) {
        saved_challenge_byte = state->gate_challenge[0];
        state->gate_challenge[0] ^= UINT8_C(0x80);
    }
    payload_bytes = two_output_host_ack_payload(state, magic, payload, sizeof(payload));
    if (sign_for_mismatched_challenge) { state->gate_challenge[0] = saved_challenge_byte; }
    if (!payload_bytes) { return; }
    memcpy(frame, magic, GPU_TWO_OUTPUT_ACK_MAGIC_BYTES);
    vgpu_auth_host_sign(host_two_output_test_seed, payload, payload_bytes,
                        frame + GPU_TWO_OUTPUT_ACK_MAGIC_BYTES);
    if (forge_signature) { frame[GPU_TWO_OUTPUT_ACK_MAGIC_BYTES] ^= UINT8_C(0x01); }
}
#endif

static bool two_output_ack_input_quiet(void)
{
    uint64_t period = timer_period_ns();
    if (!period) { return false; }
    uint64_t ticks = GPU_TWO_OUTPUT_ACK_DRAIN_NS / period +
        (GPU_TWO_OUTPUT_ACK_DRAIN_NS % period != 0);
    uint64_t start = kernel_ticks();
    if (!ticks || ticks > UINT64_MAX - start) { return false; }
    uint64_t deadline = start + ticks;
    while (kernel_ticks() < deadline) {
        uint8_t extra;
        if (arch_serial_try_read(&extra)) { return false; }
        thread_yield();
    }
    /* Poll once after the final yield: input can arrive as that yield crosses
     * the deadline, after the loop's last in-window poll. */
    uint8_t extra;
    return !arch_serial_try_read(&extra);
}

#ifdef SEYRIX_VGPU_HOST_TEST
extern void virtio_gpu_driver_host_serial_schedule(uint64_t tick);
extern void virtio_gpu_driver_host_serial_clear(void);
__declspec(dllexport) int virtio_gpu_driver_host_ack_drain_fixture(
    uint32_t arrival_after_yields)
{
    uint64_t start = kernel_ticks();
    uint64_t arrival_tick = arrival_after_yields == UINT32_MAX ? UINT64_MAX :
        start + arrival_after_yields;
    virtio_gpu_driver_host_serial_schedule(arrival_tick);
    bool quiet = two_output_ack_input_quiet();
    virtio_gpu_driver_host_serial_clear();
    return quiet ? 1 : 0;
}
#endif

#ifndef SEYRIX_VGPU_HOST_TEST
static void emit_two_output_resource(uint32_t output_index, uint32_t resource_id,
                                    uint64_t pattern_digest)
{
    struct gate_line line = {.valid = true};
    gate_line_text(&line, "SEYRIX_GPU_TWO_OUTPUT_RESOURCE run_id=");
    gate_line_text(&line, gpu.run_id);
    gate_line_hex(&line, " output", output_index, 1);
    gate_line_hex(&line, " scanout_id", gpu.outputs[output_index].scanout_id, 2);
    gate_line_hex(&line, " resource_id", resource_id, 8);
    gate_line_text(&line, " format=XRGB8888 width=64 height=64 bytes=16384 pages=4");
    gate_line_hex(&line, " pattern_fnv64", pattern_digest, 16);
    gate_line_text(&line, "\n");
    if (line.valid) { log_text(line.text); }
    else { log_text("SEYRIX_GPU_TWO_OUTPUT_BLOCKED reason=resource-record-overflow\n"); }
}

static bool wait_for_two_output_cleanup_token(void)
{
    struct gate_line expected = {.valid = true};
    gate_line_text(&expected, "SEYRIX_GPU_TWO_OUTPUT_CLEANUP run_id=");
    gate_line_text(&expected, gpu.run_id);
    gate_line_bytes_hex(&expected, " challenge=", gpu.gate_challenge,
                        sizeof(gpu.gate_challenge));
    gate_line_text(&expected, "\n");
    if (!expected.valid || !timer_period_ns()) { return false; }
    uint64_t period = timer_period_ns();
    uint64_t timeout = GPU_SCANOUT_TOKEN_TIMEOUT_NS / period +
        (GPU_SCANOUT_TOKEN_TIMEOUT_NS % period != 0);
    uint64_t start = kernel_ticks();
    if (!timeout || timeout > UINT64_MAX - start) { return false; }
    uint8_t received[sizeof(expected.text)];
    return gate_read_exact(received, expected.length, start + timeout) &&
        memcmp(received, expected.text, expected.length) == 0;
}

static bool wait_for_two_output_host_ack(
    const struct virtio_gpu_state *state,
    const uint8_t magic[GPU_TWO_OUTPUT_ACK_MAGIC_BYTES])
{
    if (!state || !magic || !timer_period_ns()) { return false; }
    uint64_t period = timer_period_ns();
    uint64_t timeout = GPU_SCANOUT_TOKEN_TIMEOUT_NS / period +
        (GPU_SCANOUT_TOKEN_TIMEOUT_NS % period != 0);
    uint64_t start = kernel_ticks();
    if (!timeout || timeout > UINT64_MAX - start) { return false; }
    uint8_t received[GPU_TWO_OUTPUT_ACK_FRAME_BYTES];
    if (!gate_read_exact(received, sizeof(received), start + timeout) ||
        !two_output_host_ack_frame_valid(state, received, magic)) { return false; }
    if (memcmp(magic, two_output_commit_magic, sizeof(two_output_commit_magic)) != 0) {
        return true;
    }

    /* COMMIT is the final frame before mutation. Reject any bytes already in
     * flight so a duplicated or concatenated acknowledgment cannot cross the
     * barrier. The runner owns the exclusive serial connection and sends no
     * further bytes until the guest later requests cleanup. */
    return two_output_ack_input_quiet();
}
#else
static void emit_two_output_resource(uint32_t output_index, uint32_t resource_id,
                                    uint64_t pattern_digest)
{
    (void)output_index; (void)resource_id; (void)pattern_digest;
}
#endif

struct two_output_cleanup_result {
    bool quiescent;
    bool command_error;
};

static struct two_output_cleanup_result two_output_cleanup_all(
    struct virtio_gpu_state *state)
{
    struct two_output_cleanup_result result = {.quiescent = true};
    if (!state) { return (struct two_output_cleanup_result){false, true}; }
    state->two_output_cleanup_mode = true;

    /* Clear every possibly selected head before releasing any backing page. */
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        struct virtio_gpu_output_state *output = &state->outputs[i];
        if (!output->authorized_scanout_selected || output->two_output_scanout_cleared) {
            continue;
        }
        bool cleared = false;
        for (uint32_t attempt = 0; attempt < GPU_TWO_OUTPUT_MAX_CLEANUP_ATTEMPTS; ++attempt) {
            if (set_scanout(state, output, 0, 0)) { cleared = true; break; }
            result.command_error = true;
            if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE) { break; }
        }
        if (!cleared) { result.quiescent = false; }
    }
    if (!result.quiescent || state->lifecycle != VGPU_LIFECYCLE_ACTIVE) {
        return result;
    }

    /* Detach both output resources before releasing either host resource. */
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        struct virtio_gpu_output_state *output = &state->outputs[i];
        struct virtio_gpu_resource_record *resource =
            resource_record(output, output->two_output_resource_id);
        if (resource && resource->backing_attached) {
            bool detached = false;
            for (uint32_t attempt = 0; attempt < GPU_TWO_OUTPUT_MAX_CLEANUP_ATTEMPTS; ++attempt) {
                if (detach_backing(state, output, resource->id)) { detached = true; break; }
                result.command_error = true;
                if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE) { break; }
            }
            if (!detached) { result.quiescent = false; continue; }
        }
        if (output->active_resource_id) { result.quiescent = false; continue; }
        if (output->backing_dma.count) {
            bool cpu_owned = output->backing_dma.ownership == DMA_OWNERSHIP_CPU;
            bool device_owned = output->backing_dma.ownership == DMA_OWNERSHIP_DEVICE;
            if ((!cpu_owned && !device_owned) ||
                (device_owned && !dma_sg_device_complete(&output->backing_dma)) ||
                !dma_sg_unpin(&output->backing_dma)) {
                result.quiescent = false;
                continue;
            }
        }
        output->two_output_backing_exposed = false;
        if (output->two_output_buffer.physical &&
            !dma_release(&output->two_output_buffer)) {
            result.quiescent = false;
        }
    }
    if (!result.quiescent || state->lifecycle != VGPU_LIFECYCLE_ACTIVE) { return result; }

    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        struct virtio_gpu_output_state *output = &state->outputs[i];
        struct virtio_gpu_resource_record *resource =
            resource_record(output, output->two_output_resource_id);
        if (!resource) {
            output->two_output_phase = TWO_OUTPUT_PHASE_DESTROYED;
            continue;
        }
        bool unreferenced = false;
        for (uint32_t attempt = 0; attempt < GPU_TWO_OUTPUT_MAX_CLEANUP_ATTEMPTS; ++attempt) {
            if (resource_unref(state, output, resource->id)) {
                forget_resource(output, resource->id);
                unreferenced = true;
                break;
            }
            result.command_error = true;
            if (state->lifecycle != VGPU_LIFECYCLE_ACTIVE) { break; }
        }
        if (!unreferenced) { result.quiescent = false; }
    }

    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        const struct virtio_gpu_output_state *output = &state->outputs[i];
        if (output->resource_count || output->resource_bytes || output->active_resource_id ||
            output->backing_dma.count || output->backing_dma.ownership != DMA_OWNERSHIP_NONE ||
            output->two_output_buffer.physical) { result.quiescent = false; }
    }
    return result;
}

static void two_output_emit_failed(const struct virtio_gpu_state *state,
                                   const char *stage, bool reset_ok)
{
    log_text("SEYRIX_GPU_TWO_OUTPUT_FAILED run_id=");
    log_text(state ? state->run_id : "unknown");
    log_text(" stage=");
    log_text(stage ? stage : "unknown");
    log_text(reset_ok ? " reset=1 quarantined=0\n" : " reset=0 quarantined=1\n");
}

static bool two_output_execute_locked(struct virtio_gpu_state *state)
{
    struct display_submit_request backing[VGPU_AUTH_TWO_OUTPUT_COUNT] = {0};
    uint64_t page_physical[VGPU_AUTH_TWO_OUTPUT_COUNT][GPU_TEST_RESOURCE_PAGES] = {{0}};
    uint64_t pattern_digest[VGPU_AUTH_TWO_OUTPUT_COUNT] = {0};
    uint32_t resource_ids[VGPU_AUTH_TWO_OUTPUT_COUNT] = {0};
    const struct vgpu_rect whole = {0, 0, GPU_TEST_RESOURCE_WIDTH,
                                    GPU_TEST_RESOURCE_HEIGHT};
    const char *failure_stage = "preflight";
    if (!two_output_authorization_ready(state)) { return false; }
    state->two_output_execution_active = true;
    state->scoped_test_active = true;
    log_text("SEYRIX_GPU_TWO_OUTPUT_ARMED run_id=");
    log_text(state->run_id);
    log_text(" output_count=2 resource_commands=0 scanout_commands=0\n");

    failure_stage = "host-start-ack";
#ifndef SEYRIX_VGPU_HOST_TEST
    if (!wait_for_two_output_host_ack(state, two_output_start_magic) ||
        !two_output_grant_fresh(state)) { goto failed; }
    {
        struct gate_line accepted = {.valid = true};
        gate_line_text(&accepted, "SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED run_id=");
        gate_line_text(&accepted, state->run_id);
        gate_line_bytes_hex(&accepted, " challenge=", state->gate_challenge,
                            sizeof(state->gate_challenge));
        gate_line_text(&accepted, "\n");
        if (!accepted.valid) { goto failed; }
        log_text(accepted.text);
    }
    if (!wait_for_two_output_host_ack(state, two_output_commit_magic) ||
        !two_output_grant_fresh(state)) { goto failed; }
    {
        struct gate_line accepted = {.valid = true};
        gate_line_text(&accepted, "SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED run_id=");
        gate_line_text(&accepted, state->run_id);
        gate_line_bytes_hex(&accepted, " challenge=", state->gate_challenge,
                            sizeof(state->gate_challenge));
        gate_line_text(&accepted, "\n");
        if (!accepted.valid) { goto failed; }
        log_text(accepted.text);
    }
#else
    if (!host_two_output_start_ack ||
        !two_output_host_ack_frame_valid(state, host_two_output_start_frame,
                                         two_output_start_magic) ||
        !two_output_grant_fresh(state)) { goto failed; }
    if (host_two_output_ack_expire_after_start) {
        state->gate_challenge_time_ns = UINT64_MAX;
    }
    if (!host_two_output_commit_ack ||
        !two_output_host_ack_frame_valid(state, host_two_output_commit_frame,
                                         two_output_commit_magic) ||
        !two_output_grant_fresh(state) || host_two_output_commit_duplicate) { goto failed; }
#endif

    failure_stage = "buffer-allocation";
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        struct virtio_gpu_output_state *output = &state->outputs[i];
        if (!dma_alloc_pages(&output->two_output_buffer, GPU_TEST_RESOURCE_PAGES)) { goto failed; }
        for (uint32_t page = 0; page < GPU_TEST_RESOURCE_PAGES; ++page) {
            page_physical[i][page] = output->two_output_buffer.physical +
                (uint64_t)page * PAGE_SIZE;
        }
        fill_two_output_pattern((uint8_t *)output->two_output_buffer.address, i);
        pattern_digest[i] = test_pattern_digest(
            (const uint8_t *)output->two_output_buffer.address, GPU_TEST_RESOURCE_BYTES);
        backing[i] = (struct display_submit_request){
            .width = GPU_TEST_RESOURCE_WIDTH,
            .height = GPU_TEST_RESOURCE_HEIGHT,
            .stride = GPU_TEST_RESOURCE_WIDTH * 4u,
            .format = DISPLAY_FORMAT_XRGB8888,
            .byte_size = GPU_TEST_RESOURCE_BYTES,
            .page_count = GPU_TEST_RESOURCE_PAGES,
            .page_physical = page_physical[i]
        };
    }

    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        struct virtio_gpu_output_state *output = &state->outputs[i];
        failure_stage = i ? "output1-create" : "output0-create";
        if ((!i && !two_output_authorization_context_valid(state)) ||
            !resource_create(state, output, &resource_ids[i],
                             GPU_TEST_RESOURCE_WIDTH, GPU_TEST_RESOURCE_HEIGHT)) { goto failed; }
        failure_stage = i ? "output1-attach" : "output0-attach";
        bool exposed = false;
        if (!attach_backing(state, output, resource_ids[i], &backing[i], &exposed)) {
            output->two_output_backing_exposed = exposed;
            goto failed;
        }
        output->two_output_backing_exposed = exposed;
        failure_stage = i ? "output1-transfer" : "output0-transfer";
        if (!transfer_to_host(state, output, resource_ids[i], GPU_TEST_RESOURCE_WIDTH,
                              GPU_TEST_RESOURCE_HEIGHT, &whole)) { goto failed; }
        failure_stage = i ? "output1-select" : "output0-select";
        if (!set_scanout(state, output, resource_ids[i], &whole)) { goto failed; }
        failure_stage = i ? "output1-flush" : "output0-flush";
        if (!resource_flush(state, output, resource_ids[i], GPU_TEST_RESOURCE_WIDTH,
                            GPU_TEST_RESOURCE_HEIGHT, &whole)) { goto failed; }
        emit_two_output_resource(i, resource_ids[i], pattern_digest[i]);
    }

#ifndef SEYRIX_VGPU_HOST_TEST
    {
        struct gate_line presented = {.valid = true};
        gate_line_text(&presented, "SEYRIX_GPU_TWO_OUTPUT_PRESENTED run_id=");
        gate_line_text(&presented, state->run_id);
        gate_line_bytes_hex(&presented, " challenge=", state->gate_challenge,
                            sizeof(state->gate_challenge));
        gate_line_text(&presented, " output_count=2");
        gate_line_hex(&presented, " output0_resource", resource_ids[0], 8);
        gate_line_hex(&presented, " output1_resource", resource_ids[1], 8);
        gate_line_hex(&presented, " output0_pattern_fnv64", pattern_digest[0], 16);
        gate_line_hex(&presented, " output1_pattern_fnv64", pattern_digest[1], 16);
        gate_line_text(&presented, "\n");
        if (!presented.valid) { failure_stage = "presented-record"; goto failed; }
        log_text(presented.text);
    }
    failure_stage = "host-cleanup-ack";
    if (!wait_for_two_output_cleanup_token()) { goto failed; }
#else
    (void)resource_ids;
    (void)pattern_digest;
    failure_stage = "host-cleanup-ack";
    if (!host_two_output_cleanup_ack) { goto failed; }
#endif

    state->two_output_cleanup_mode = true;
    failure_stage = "cleanup";
    struct two_output_cleanup_result cleanup = two_output_cleanup_all(state);
    if (!cleanup.quiescent || cleanup.command_error) { goto failed; }
    state->two_output_execution_active = false;
    state->two_output_cleanup_mode = false;
    state->two_output_host_preflight_approved = false;
    state->authorization_session.accepted = false;
    state->mutation_authorization_session.accepted = false;
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        disconnect_output_clean(&state->outputs[i]);
    }
#ifndef SEYRIX_VGPU_HOST_TEST
    {
        struct gate_line complete = {.valid = true};
        gate_line_text(&complete, "SEYRIX_GPU_TWO_OUTPUT_COMPLETE run_id=");
        gate_line_text(&complete, state->run_id);
        gate_line_bytes_hex(&complete, " challenge=", state->gate_challenge,
                            sizeof(state->gate_challenge));
        gate_line_text(&complete, " output_count=2");
        gate_line_hex(&complete, " output0_resource", resource_ids[0], 8);
        gate_line_hex(&complete, " output1_resource", resource_ids[1], 8);
        gate_line_text(&complete, " resources_remaining=0 backing_pages_remaining=0 dma_quarantined=0\n");
        if (!complete.valid) { return false; }
        log_text(complete.text);
        log_text("SEYRIX_GPU_GATE_RESULT run_id=");
        log_text(state->run_id);
        log_text(" status=ACTIVE experiment=TWO_OUTPUT_PASS protocol_version=3 operation=virtio-gpu-two-output transport=active-idle authorization_revoked=1 visual_verification=host-evidence-only\n");
    }
#endif
    return true;

failed: {
        state->two_output_cleanup_mode = true;
        struct two_output_cleanup_result cleanup = two_output_cleanup_all(state);
        bool reset_ok = false;
        if (state->lifecycle == VGPU_LIFECYCLE_ACTIVE ||
            state->lifecycle == VGPU_LIFECYCLE_FAILED ||
            state->lifecycle == VGPU_LIFECYCLE_QUARANTINED ||
            state->lifecycle == VGPU_LIFECYCLE_QUIESCING) {
            reset_ok = gpu_device_quiesce_locked(state);
        }
        if (!reset_ok) { quarantine_queue_memory(state); }
        disconnect_device(state);
        state->two_output_host_preflight_approved = false;
        state->two_output_execution_active = false;
        state->two_output_cleanup_mode = false;
        state->authorization_session.accepted = false;
        state->mutation_authorization_session.accepted = false;
        (void)cleanup;
        two_output_emit_failed(state, failure_stage, reset_ok);
        return false;
    }
}

static bool two_output_execute(struct virtio_gpu_state *state)
{
    if (!state) { return false; }
    gpu_command_lock();
    bool result = two_output_execute_locked(state);
    gpu_command_unlock();
    return result;
}

#ifdef SEYRIX_VGPU_HOST_TEST
int virtio_gpu_driver_host_two_output_authorize_fixture(
    uint32_t flags, uint32_t age_ms)
{
    if (flags & ~UINT32_C(1023)) { return __LINE__; }
    memset(&gpu.authorization, 0, sizeof(gpu.authorization));
    memset(&gpu.mutation_authorization, 0, sizeof(gpu.mutation_authorization));
    memset(host_two_output_start_frame, 0, sizeof(host_two_output_start_frame));
    memset(host_two_output_commit_frame, 0, sizeof(host_two_output_commit_frame));
    gpu.two_output_v3 = true;
    gpu.scoped_test_active = true;
    gpu.two_output_host_preflight_approved = (flags & 1u) != 0;
    host_two_output_cleanup_ack = (flags & 4u) != 0;
    host_two_output_start_ack = (flags & 8u) != 0;
    host_two_output_commit_ack = host_two_output_start_ack && !(flags & 256u);
    host_two_output_ack_expire_after_start = (flags & 128u) != 0;
    host_two_output_commit_duplicate = (flags & 512u) != 0;
    gpu.authorization_session.accepted = true;
    gpu.authorization.verifier_result = VGPU_AUTH_RESULT_VERIFIED;
    gpu.authorization.protocol_version = VGPU_AUTH_TWO_OUTPUT_VERSION;
    gpu.authorization.operation = VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY;
    gpu.mutation_authorization_session.accepted = true;
    gpu.mutation_authorization.verifier_result = VGPU_AUTH_RESULT_VERIFIED;
    gpu.mutation_authorization.protocol_version = VGPU_AUTH_TWO_OUTPUT_VERSION;
    gpu.mutation_authorization.operation = VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS;
    for (uint32_t i = 0; i < 16; ++i) {
        gpu.authorization.run_id[i] = (uint8_t)(0x31u + i);
        gpu.authorization.challenge[i] = (uint8_t)(0x41u + i);
        gpu.authorization.profile_sha256[i] = (uint8_t)(0x51u + i);
        gpu.authorization.qemu_sha256[i] = (uint8_t)(0x61u + i);
        gpu.authorization.bios_sha256[i] = (uint8_t)(0x71u + i);
        gpu.authorization.vga_rom_sha256[i] = (uint8_t)(0x81u + i);
        gpu.authorization.iso_sha256[i] = (uint8_t)(0x91u + i);
        gpu.authorization.evidence_sha256[i] = (uint8_t)(0xa1u + i);
    }
    memcpy(&gpu.mutation_authorization, &gpu.authorization,
           offsetof(struct vgpu_auth_claims, two_output));
    gpu.mutation_authorization.protocol_version = VGPU_AUTH_TWO_OUTPUT_VERSION;
    gpu.mutation_authorization.operation = VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS;
    if (!(flags & 2u)) { gpu.mutation_authorization.run_id[0] ^= 0x80u; }
    struct vgpu_auth_two_output_claim *scope = &gpu.mutation_authorization.two_output;
    scope->max_age_ms = VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS;
    scope->max_outputs = VGPU_AUTH_TWO_OUTPUT_COUNT;
    scope->output_count = VGPU_AUTH_TWO_OUTPUT_COUNT;
    scope->scanout_ids[0] = 0;
    scope->scanout_ids[1] = 1;
    scope->edid_valid_mask = 3;
    scope->resource_format = VGPU_AUTH_TWO_OUTPUT_RESOURCE_FORMAT_XRGB8888;
    scope->per_output_max_resources[0] = scope->per_output_max_resources[1] = 1;
    scope->per_output_max_bytes[0] = scope->per_output_max_bytes[1] = GPU_TEST_RESOURCE_BYTES;
    scope->per_output_max_pages[0] = scope->per_output_max_pages[1] = GPU_TEST_RESOURCE_PAGES;
    scope->aggregate_max_resources = 2;
    scope->aggregate_max_bytes = UINT64_C(2) * GPU_TEST_RESOURCE_BYTES;
    scope->aggregate_max_pages = 2 * GPU_TEST_RESOURCE_PAGES;
    scope->command_mask = VGPU_AUTH_TWO_OUTPUT_COMMAND_MASK;
    for (uint32_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        gpu.outputs[i].edid_valid = true;
        scope->modes[i] = (struct vgpu_auth_rect_claim){
            gpu.outputs[i].x, gpu.outputs[i].y,
            gpu.outputs[i].width, gpu.outputs[i].height
        };
    }
    memcpy(gpu.gate_challenge, gpu.authorization.challenge, sizeof(gpu.gate_challenge));
    memcpy(gpu.run_id, "3132333435363738393a3b3c3d3e3f40", 33);
    uint64_t now = kernel_time_ns();
    uint64_t age_ns = (uint64_t)age_ms * UINT64_C(1000000);
    gpu.gate_challenge_time_ns = now >= age_ns ? now - age_ns : now + 1u;
    if (host_two_output_start_ack) {
        host_prepare_two_output_ack_frame(
            &gpu, two_output_start_magic, host_two_output_start_frame,
            (flags & 16u) != 0, (flags & 64u) != 0);
        host_prepare_two_output_ack_frame(
            &gpu, two_output_commit_magic, host_two_output_commit_frame, false, false);
        if (flags & 32u) {
            memcpy(host_two_output_commit_frame, host_two_output_start_frame,
                   sizeof(host_two_output_commit_frame));
        }
    }
    return 0;
}

int virtio_gpu_driver_host_two_output_execute_fixture(void)
{
    return two_output_execute(&gpu) ? 0 : __LINE__;
}
#endif

#ifndef SEYRIX_VIRTIO_GPU_TEST
static bool authorized_preinit_recheck(struct virtio_gpu_state *state)
{
    if (!state || state != &gpu || !state->authorization_session.accepted ||
        state->authorization.verifier_result != VGPU_AUTH_RESULT_VERIFIED ||
        state->authorization.protocol_version != state->requested_protocol_version ||
        state->authorization.operation != state->requested_operation ||
        !((state->requested_protocol_version == VGPU_AUTH_VERSION &&
           state->requested_operation == VGPU_AUTH_OPERATION_GPU_INIT_2D) ||
          (state->requested_protocol_version == VGPU_AUTH_SCOPED_VERSION &&
           (state->requested_operation == VGPU_AUTH_OPERATION_GPU_RESOURCE_2D ||
            state->requested_operation == VGPU_AUTH_OPERATION_GPU_SCANOUT)) ||
          (state->requested_protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
           state->requested_operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY)) ||
        (state->lifecycle != VGPU_LIFECYCLE_VALIDATED &&
         state->lifecycle != VGPU_LIFECYCLE_STOPPED)) { return false; }

    uint16_t command = 0, vga_command = 0;
    struct framebuffer_ownership_observation fb;
    struct pci_bar vga_bar0 = {0};
    if (!pci_config_read16(state->pci, 4, &command) ||
        command != state->authorization.gpu.command ||
        !pci_config_read16(state->vga, 4, &vga_command) ||
        vga_command != state->authorization.vga.command ||
        !framebuffer_matches_profile(&fb) ||
        !authorized_live_claims_match(command, vga_command, &fb)) { return false; }

    /* Re-probe the live extents with PCI decoding safely disabled/restored.
     * The MMIO map stays unused until all three extents and identities match. */
    if (!pci_probe_bar_size(state->pci, 1, &state->bars[1]) ||
        !(state->bar_valid[1] = state->bars[1].size_known) ||
        state->bars[1].io || !state->bars[1].assigned ||
        state->bars[1].base != state->authorization.gpu.bar1_base ||
        state->bars[1].size != state->authorization.gpu.bar1_size ||
        !pci_probe_bar_size(state->pci, 4, &state->bars[4]) ||
        !(state->bar_valid[4] = state->bars[4].size_known) ||
        state->bars[4].io || !state->bars[4].assigned ||
        state->bars[4].base != state->authorization.gpu.bar4_base ||
        state->bars[4].size != state->authorization.gpu.bar4_size ||
        !pci_probe_bar_size(state->vga, 0, &vga_bar0) || vga_bar0.io ||
        !vga_bar0.assigned || !vga_bar0.size_known ||
        vga_bar0.base != state->authorization.vga.bar0_base ||
        vga_bar0.size != state->authorization.vga.bar0_size) { return false; }

    /* Re-read config space and framebuffer ownership after probing, since BAR
     * sizing temporarily changes decode state and touches the config interface. */
    if (!pci_config_read16(state->pci, 4, &command) ||
        command != state->authorization.gpu.command ||
        !pci_config_read16(state->vga, 4, &vga_command) ||
        vga_command != state->authorization.vga.command ||
        !framebuffer_matches_profile(&fb) ||
        !authorized_live_claims_match(command, vga_command, &fb)) { return false; }

    const struct vgpu_pci_cap old_caps[5] = {
        state->caps[0], state->caps[1], state->caps[2], state->caps[3], state->caps[4]
    };
    uint32_t old_notify_multiplier = state->notify_multiplier;
    memset(state->caps, 0, sizeof(state->caps));
    state->notify_multiplier = 0;
    if (!parse_pci_capabilities(state) ||
        memcmp(state->caps, old_caps, sizeof(old_caps)) != 0 ||
        state->notify_multiplier != old_notify_multiplier) { return false; }

    return state->bars[1].base == state->authorization.gpu.bar1_base &&
        state->bars[1].size == state->authorization.gpu.bar1_size &&
        state->bars[4].base == state->authorization.gpu.bar4_base &&
        state->bars[4].size == state->authorization.gpu.bar4_size &&
        vga_bar0.base == state->authorization.vga.bar0_base &&
        vga_bar0.size == state->authorization.vga.bar0_size;
}

static bool active_gpu_registration(void)
{
    uint16_t command = 0, vga_command = 0;
    struct framebuffer_ownership_observation before, after;
    if (!guest_passive_identity_valid(&command, &vga_command, &before) ||
        !authorized_live_claims_match(command, vga_command, &before)) { return false; }
    gpu.original_pci_command = command;
    gpu.pci_command_saved = true;
    gpu.lifecycle = VGPU_LIFECYCLE_DISCOVERED;
    struct pci_bar vga_bar0 = {0};
    if (!disable_bus_master_for_probe(&gpu) ||
        !pci_probe_bar_size(gpu.pci, 1, &gpu.bars[1]) ||
        !(gpu.bar_valid[1] = gpu.bars[1].size_known) || !parse_pci_capabilities(&gpu) ||
        !probed_resources_match_profile() ||
        gpu.bars[1].base != gpu.authorization.gpu.bar1_base ||
        gpu.bars[1].size != gpu.authorization.gpu.bar1_size ||
        gpu.bars[4].base != gpu.authorization.gpu.bar4_base ||
        gpu.bars[4].size != gpu.authorization.gpu.bar4_size ||
        !pci_probe_bar_size(gpu.vga, 0, &vga_bar0) || vga_bar0.io ||
        !vga_bar0.assigned || !vga_bar0.size_known ||
        vga_bar0.base != gpu.authorization.vga.bar0_base ||
        vga_bar0.size != gpu.authorization.vga.bar0_size ||
        !pci_config_read16(gpu.pci, 4, &command) || command != gpu.authorization.gpu.command ||
        !pci_config_read16(gpu.vga, 4, &vga_command) || vga_command != gpu.authorization.vga.command ||
        !framebuffer_matches_profile(&after) ||
        !authorized_live_claims_match(command, vga_command, &after) ||
        !map_device_regions(&gpu) || !framebuffer_matches_profile(&after) ||
        !pci_config_read16(gpu.pci, 4, &command) || command != gpu.authorization.gpu.command ||
        !pci_config_read16(gpu.vga, 4, &vga_command) || vga_command != gpu.authorization.vga.command ||
        !authorized_live_claims_match(command, vga_command, &after) ||
        gpu.bars[1].base != gpu.authorization.gpu.bar1_base ||
        gpu.bars[1].size != gpu.authorization.gpu.bar1_size ||
        gpu.bars[4].base != gpu.authorization.gpu.bar4_base ||
        gpu.bars[4].size != gpu.authorization.gpu.bar4_size ||
        vga_bar0.base != gpu.authorization.vga.bar0_base ||
        vga_bar0.size != gpu.authorization.vga.bar0_size ||
        before.physical != after.physical || before.bytes != after.bytes ||
        before.width != after.width || before.height != after.height ||
        before.pitch != after.pitch || before.bpp != after.bpp ||
        !framebuffer_mapping_stable()) {
        (void)unmap_regions(&gpu);
        return false;
    }
    gpu.lifecycle = VGPU_LIFECYCLE_VALIDATED;
    return true;
}

bool virtio_gpu_init(void)
{
    char enabled[8], run_id[40], profile[64], authorization_scope[32];
    memset(&gpu, 0, sizeof(gpu));
    gpu.requested_protocol_version = VGPU_AUTH_VERSION;
    gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_INIT_2D;
    if (!fw_cfg_read_file(GPU_FW_CFG_ENABLE, enabled, sizeof(enabled))) {
        log_text("SEYRIX_GPU_GATE_DISABLED reason=boot-option-absent\n");
        return true;
    }
    if (!gate_text_equal(enabled, "1")) {
        log_text("SEYRIX_GPU_GATE_DISABLED reason=boot-option-not-enabled\n");
        return true;
    }
    if (fw_cfg_read_file(GPU_FW_CFG_AUTH_SCOPE, authorization_scope,
                         sizeof(authorization_scope))) {
        if (gate_text_equal(authorization_scope, "resources-v2")) {
            gpu.requested_protocol_version = VGPU_AUTH_SCOPED_VERSION;
            gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_RESOURCE_2D;
        } else if (gate_text_equal(authorization_scope, "scanout-v2")) {
            gpu.requested_protocol_version = VGPU_AUTH_SCOPED_VERSION;
            gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_SCANOUT;
        } else if (gate_text_equal(authorization_scope, "two-output-v3")) {
            gpu.requested_protocol_version = VGPU_AUTH_TWO_OUTPUT_VERSION;
            gpu.requested_operation = VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY;
            gpu.two_output_v3 = true;
        } else {
            log_text("SEYRIX_GPU_GATE_BLOCKED reason=unsupported-authorization-scope\n");
            return false;
        }
    }
    if (boot_info.uefi || !qemu_tcg_environment() ||
        !fw_cfg_read_file(GPU_FW_CFG_RUN_ID, run_id, sizeof(run_id)) ||
        !gate_hex_string(run_id, 32) || run_id[32] != '\0' ||
        !fw_cfg_read_file(GPU_FW_CFG_PROFILE, profile, sizeof(profile)) ||
        !gate_text_equal(profile, GPU_PROFILE_ID)) {
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=boot-profile-or-run-identity\n");
        return false;
    }
    for (size_t i = 0; i < 32; ++i) { gpu.run_id[i] = run_id[i]; }
    gpu.run_id[32] = '\0';
    gpu.lifecycle = VGPU_LIFECYCLE_NEW;
    pci_enumerate(find_gpu, &gpu);
    uint16_t command = 0, vga_command = 0;
    struct framebuffer_ownership_observation fb;
    if (!guest_passive_identity_valid(&command, &vga_command, &fb)) {
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=passive-pci-or-framebuffer-identity\n");
        return false;
    }
    if (!rdrand_challenge(gpu.gate_challenge)) {
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=secure-entropy-unavailable\n");
        return false;
    }
    gpu.gate_challenge_time_ns = kernel_time_ns();
    struct vgpu_auth_claims expected;
    if (!fill_expected_claims(command, vga_command, gpu.gate_challenge, &fb, &expected)) {
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=run-identity-decode\n");
        return false;
    }
    enum vgpu_auth_error auth_error = VGPU_AUTH_ERR_LENGTH;
    if (!wait_for_gate_authorization(&expected, &gpu.authorization, &auth_error)) {
        log_text("SEYRIX_GPU_GATE_BLOCKED run_id=");
        log_text(gpu.run_id);
        log_text(" reason=");
        log_text(vgpu_auth_error_name(auth_error));
        log_text("\n");
        return false;
    }
    struct gate_line accepted = {.valid = true};
    gate_line_text(&accepted, "SEYRIX_GPU_GATE_PERMIT_ACCEPTED run_id=");
    gate_line_text(&accepted, gpu.run_id);
    gate_line_bytes_hex(&accepted, " challenge=", gpu.gate_challenge, sizeof(gpu.gate_challenge));
    gate_line_bytes_hex(&accepted, " evidence_sha256=", gpu.authorization.evidence_sha256,
                        sizeof(gpu.authorization.evidence_sha256));
    gate_line_hex(&accepted, " protocol_version", gpu.authorization.protocol_version, 4);
    gate_line_text(&accepted, " operation=");
    gate_line_text(&accepted, authorization_operation_name(gpu.authorization.operation));
    gate_line_text(&accepted, "\n");
    if (!accepted.valid) {
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=accept-record-overflow\n");
        return false;
    }
    log_text(accepted.text);
    if (gpu.authorization.protocol_version == VGPU_AUTH_SCOPED_VERSION ||
        gpu.authorization.protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION) {
        /* Disarm generic presentation callbacks before publishing or connecting
         * the output. The dedicated scoped test path below remains available. */
        gpu.scoped_test_active = true;
    }
    if (!active_gpu_registration()) {
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=post-permit-resource-or-atomic-registration\n");
        return false;
    }
    if (!backend_activate_transport(&gpu)) {
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=preinit-recheck-or-transport-initialization\n");
        return false;
    }
    if (gpu.two_output_v3 &&
        !authorize_two_output_mutations(command, vga_command, &fb)) {
        (void)gpu_quiesce(0);
        return false;
    }
    struct display_device_spec device = {
        .stable_id = UINT64_C(0x5647505500000000) |
                     ((uint64_t)gpu.pci.bus << 16) |
                     ((uint64_t)gpu.pci.device << 8) | gpu.pci.function,
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .backend_type = DISPLAY_BACKEND_VIRTIO_GPU,
        .name = "VirtIO-GPU 2D"
    };
    if (!register_discovered_outputs(&gpu, &device)) {
        (void)gpu_quiesce(0);
        log_text("SEYRIX_GPU_GATE_BLOCKED reason=display-output-publication\n");
        return false;
    }
    if (gpu.two_output_v3) {
        bool experiment_ok = two_output_execute(&gpu);
        if (!experiment_ok) {
            if (gpu.lifecycle != VGPU_LIFECYCLE_STOPPED &&
                gpu.lifecycle != VGPU_LIFECYCLE_QUARANTINED) {
                (void)gpu_quiesce(0);
            }
            return false;
        }
        return true;
    }
    if (gpu.authorization.protocol_version == VGPU_AUTH_SCOPED_VERSION) {
        bool scanout_experiment =
            gpu.authorization.operation == VGPU_AUTH_OPERATION_GPU_SCANOUT;
        gpu_command_lock();
        bool experiment_ok = run_scoped_resource_experiment(&gpu, scanout_experiment);
        gpu_command_unlock();
        if (!experiment_ok) {
            lifecycle_fail(&gpu);
            (void)gpu_quiesce(0);
        } else if (gpu.outputs[0].resource_count || gpu.outputs[0].backing_dma.count ||
                   gpu.outputs[0].active_resource_id ||
                   gpu.outputs[0].backing_dma.ownership != DMA_OWNERSHIP_NONE) {
            experiment_ok = false;
            lifecycle_fail(&gpu);
            (void)gpu_quiesce(0);
        }
        bool clean_resources = experiment_ok && gpu.outputs[0].resource_count == 0 &&
            gpu.outputs[0].backing_dma.count == 0 && gpu.outputs[0].active_resource_id == 0;
        gpu.authorization_session.accepted = false;
        for (uint32_t i = 0; i < gpu.output_count; ++i) {
            disconnect_output(&gpu, &gpu.outputs[i]);
        }
        log_text("SEYRIX_GPU_GATE_RESULT run_id=");
        log_text(gpu.run_id);
        log_text(" status=");
        log_text(clean_resources ? "ACTIVE" : "SCOPED_EXPERIMENT_FAILED");
        log_text(" experiment=");
        log_text(clean_resources ?
            (scanout_experiment ? "SCANOUT_PROTOCOL_PASS" : "RESOURCE_ONLY_PASS") : "FAILED");
        log_text(" protocol_version=2 operation=");
        log_text(authorization_operation_name(gpu.authorization.operation));
        log_text(" transport=active-idle authorization_revoked=1 visual_verification=host-evidence-only\n");
        return true;
    }
    log_text("SEYRIX_GPU_GATE_RESULT run_id=");
    log_text(gpu.run_id);
    log_text(" status=ACTIVE aero_migration=0\n");
    return true;
}
#endif
#endif
