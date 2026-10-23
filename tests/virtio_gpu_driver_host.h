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
bool virtio_gpu_driver_host_start(void);
void virtio_gpu_driver_host_reset_model(void);
void virtio_gpu_driver_host_rearm(void);
int64_t virtio_gpu_driver_host_submit(const struct display_submit_request *request);
int64_t virtio_gpu_driver_host_quiesce(uint64_t session_handle);
#ifdef SEYRIX_VGPU_DISPLAY_CORE_HOST_TEST
bool virtio_gpu_driver_host_register_display(uint64_t *output_handle);
#endif
void virtio_gpu_driver_host_snapshot(struct virtio_gpu_driver_host_snapshot *snapshot);

#endif
