#ifndef SEYRIX_VIRTIO_GPU_H
#define SEYRIX_VIRTIO_GPU_H

#include <stdbool.h>

/* Compiled and called only by the isolated VirtioGpuTest profile. */
bool virtio_gpu_test_boot(void);

#endif
