#ifndef SEYRIX_GRAPHICS_H
#define SEYRIX_GRAPHICS_H
#include <stdbool.h>
#include <stdint.h>
#include <seyrix/graphics_abi.h>
struct process;
struct syscall_frame;
bool graphics_active(void);
void graphics_cleanup(uint64_t pid);
int64_t graphics_syscall(struct syscall_frame *, struct process *);
void graphics_key(uint8_t key, bool pressed, void *context);
void graphics_mouse(int8_t dx, int8_t dy, uint8_t buttons);
void graphics_mouse_wheel(int8_t dx, int8_t dy, uint8_t buttons, int8_t wheel);
void graphics_disconnect(unsigned int kind);
/* Scalar timing samples only; no user pointer or DMA lifetime escapes. */
void graphics_latency_sample(unsigned int stage,uint64_t ns);
#endif
