#ifndef SEYRIX_VIRTIO_GPU_H
#define SEYRIX_VIRTIO_GPU_H

#include <stdbool.h>
#include <stdint.h>

/* Internal transport lifecycle. Command completion is never a VBlank or DMA
 * quiescence signal; only reset plus verified bus-master disable retires DMA. */
enum virtio_gpu_lifecycle {
    VGPU_LIFECYCLE_NEW = 0,
    VGPU_LIFECYCLE_DISCOVERED,
    VGPU_LIFECYCLE_VALIDATED,
    VGPU_LIFECYCLE_ACQUIRED,
    VGPU_LIFECYCLE_INITIALIZING,
    VGPU_LIFECYCLE_ACTIVE,
    VGPU_LIFECYCLE_FAILED,
    VGPU_LIFECYCLE_QUIESCING,
    VGPU_LIFECYCLE_RESETTING,
    VGPU_LIFECYCLE_STOPPED,
    VGPU_LIFECYCLE_QUARANTINED
};

#ifndef SEYRIX_VIRTIO_GPU_TEST
/* Default-off production registration; returns false only when an explicit
 * opt-in was refused or failed its same-run ownership gate. */
bool virtio_gpu_init(void);
#endif

#ifdef SEYRIX_VIRTIO_GPU_TEST
bool virtio_gpu_test_boot(void);
#endif

#endif
