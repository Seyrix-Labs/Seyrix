#ifndef SEYRIX_USER_MEMORY_H
#define SEYRIX_USER_MEMORY_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Direct reclaimable process-region mapping for bounded large buffers. */
void *seyrix_region_allocate(size_t size);
int64_t seyrix_region_free(void *base);
/* Small freestanding allocator shared by the C++ runtime and Aero UI. */
void *seyrix_memory_allocate(size_t size, size_t alignment);
void seyrix_memory_free(void *pointer);
uint64_t seyrix_memory_peak_dynamic_bytes(void);
#ifdef __cplusplus
}
#endif
#endif
