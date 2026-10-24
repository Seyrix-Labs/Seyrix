#ifndef SEYRIX_VIRTIO_GPU_DRIVER_HOST_H
#define SEYRIX_VIRTIO_GPU_DRIVER_HOST_H

#include <seyrix/display.h>
#include <seyrix/dma.h>
#include <seyrix/virtio_gpu.h>
#include <seyrix/virtio_gpu_protocol.h>

struct virtio_gpu_driver_host_snapshot {
    enum virtio_gpu_lifecycle lifecycle;
    uint32_t queue_published;
    uint32_t ring_ownership, command_ownership, response_ownership;
    uint32_t backing_ownership, backing_count, resource_count;
    uint64_t ring_physical, command_physical, response_physical;
    uint64_t backing_first_physical;
    uint32_t output_resource_count[2], output_backing_count[2];
    uint32_t output_backing_ownership[2], output_failed[2];
    uint64_t output_resource_bytes[2], output_active_resource_id[2];
    uint64_t output_session_handle[2], output_handle[2];
};

enum virtio_gpu_driver_host_fault_kind {
    VGPU_HOST_FAULT_NONE = 0,
    VGPU_HOST_FAULT_DEVICE_ERROR,
    VGPU_HOST_FAULT_BAD_FENCE,
    VGPU_HOST_FAULT_BAD_USED_ID,
    VGPU_HOST_FAULT_DOUBLE_USED,
    VGPU_HOST_FAULT_BAD_USED_LENGTH,
    VGPU_HOST_FAULT_BAD_RESPONSE_TYPE,
    VGPU_HOST_FAULT_MALFORMED_RESPONSE_HEADER,
    VGPU_HOST_FAULT_TIMEOUT,
    VGPU_HOST_FAULT_QUEUE_CORRUPTION
};

#define VGPU_HOST_FAULT_PLAN_CAPACITY 8u
struct virtio_gpu_driver_host_fault_plan_entry {
    uint32_t command_type;
    enum virtio_gpu_driver_host_fault_kind kind;
    /* 1-based matching command occurrence; zero is invalid. */
    uint32_t occurrence;
};

struct virtio_gpu_driver_host_trace {
    uint32_t type, resource_id, scanout_id, output_index;
    uint32_t format, width, height, nr_entries;
    uint32_t rect_x, rect_y, rect_width, rect_height;
    uint64_t offset;
    uint16_t available_index, used_index;
    uint64_t fence_id;
    bool completed, fence_matched;
};

void virtio_gpu_driver_host_step(volatile struct vgpu_common_cfg *common,
                                volatile struct vgpu_virtq_desc *descriptors,
                                volatile struct vgpu_virtq_avail *available,
                                volatile struct vgpu_virtq_used *used,
                                uint64_t hhdm);
void virtio_gpu_driver_host_status_write(volatile struct vgpu_common_cfg *common,
                                         uint8_t status);
bool virtio_gpu_driver_host_deliver_late(void);
bool virtio_gpu_driver_host_deliver_duplicate_late(void);
void virtio_gpu_driver_host_begin(volatile struct vgpu_common_cfg *common,
                                  volatile uint8_t *notify,
                                  uint32_t width, uint32_t height);
void virtio_gpu_driver_host_begin_two(volatile struct vgpu_common_cfg *common,
                                     volatile uint8_t *notify,
                                     uint32_t width0, uint32_t height0,
                                     uint32_t width1, uint32_t height1);
bool virtio_gpu_driver_host_start(void);
void virtio_gpu_driver_host_reset_model(void);
void virtio_gpu_driver_host_rearm(void);
void virtio_gpu_driver_host_clear_fault_plan(void);
bool virtio_gpu_driver_host_add_fault_plan(
    const struct virtio_gpu_driver_host_fault_plan_entry *entry);
uint32_t virtio_gpu_driver_host_trace_count(void);
bool virtio_gpu_driver_host_trace_get(uint32_t index,
                                      struct virtio_gpu_driver_host_trace *trace);
/* Synthetic-only fixture flags: preflight, same-run, cleanup ACK, START ACK,
 * wrong-challenge START, duplicate START used as COMMIT, forged START signature,
 * expiry after START acceptance, missing COMMIT, and duplicate COMMIT frames
 * (bits 0 through 9). */
int virtio_gpu_driver_host_two_output_authorize_fixture(uint32_t flags,
                                                        uint32_t age_ms);
int virtio_gpu_driver_host_two_output_execute_fixture(void);
void virtio_gpu_driver_host_serial_schedule(uint64_t tick);
void virtio_gpu_driver_host_serial_clear(void);
__declspec(dllexport) int virtio_gpu_driver_host_ack_drain_fixture(
    uint32_t arrival_after_yields);
__declspec(dllexport) int virtio_gpu_driver_host_two_output_execution_validate(
    uint32_t command0, uint32_t fault0, uint32_t occurrence0,
    uint32_t command1, uint32_t fault1, uint32_t occurrence1,
    uint32_t authorization_flags, uint32_t age_ms, uint32_t reset_timeout_enabled);
__declspec(dllexport) int virtio_gpu_driver_host_edid_failure_run(void);
int64_t virtio_gpu_driver_host_submit(const struct display_submit_request *request);
int64_t virtio_gpu_driver_host_quiesce(uint64_t session_handle);
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
bool virtio_gpu_driver_host_register_display(uint64_t *output_handle);
#endif
void virtio_gpu_driver_host_snapshot(struct virtio_gpu_driver_host_snapshot *snapshot);
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
__declspec(dllexport) int virtio_gpu_display_host_two_output_prepare(void);
__declspec(dllexport) int64_t virtio_gpu_display_host_two_output_submit(uint32_t index);
__declspec(dllexport) int virtio_gpu_display_host_two_output_finish(void);
#endif

#endif
