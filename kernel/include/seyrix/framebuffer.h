#ifndef SEYRIX_FRAMEBUFFER_H
#define SEYRIX_FRAMEBUFFER_H
#include <stdint.h>
#include <stdbool.h>
struct limine_framebuffer_response;
struct limine_memmap_response;
/* Opt-in physical boot probe; inert in normal/regression builds. */
void framebuffer_probe_start(const struct limine_framebuffer_response *, uint64_t, const struct limine_memmap_response *);
void framebuffer_probe_stage(unsigned int stage);
void framebuffer_probe_prepared(void);
void framebuffer_probe_switching(void);
void framebuffer_probe_switched(void);
void framebuffer_probe_failure(uint32_t code, bool exception);
void framebuffer_early(const struct limine_framebuffer_response *response, uint64_t hhdm, const struct limine_memmap_response *memory);
void framebuffer_capture(const struct limine_framebuffer_response *response);
void framebuffer_map(void);
void framebuffer_owned(void);
void framebuffer_boot_message(void);
void framebuffer_console_clear(void);
void framebuffer_console_put(char c);
#if SEYRIX_CONSOLE_VISIBILITY >= 3
void framebuffer_visibility_write(bool before, const char *data, uint64_t size);
#else
static inline void framebuffer_visibility_write(bool before, const char *data, uint64_t size) { (void)before; (void)data; (void)size; }
#endif
#if SEYRIX_CONSOLE_VISIBILITY
void framebuffer_visibility_ready(void);
#else
static inline void framebuffer_visibility_ready(void) { }
#endif
#if SEYRIX_CONSOLE_VISIBILITY == 8
void framebuffer_visibility_tick(void);
#else
static inline void framebuffer_visibility_tick(void) { }
#endif
#if SEYRIX_STARTUP_STOP
void framebuffer_startup_checkpoint(unsigned int checkpoint);
#else
static inline void framebuffer_startup_checkpoint(unsigned int checkpoint) { (void)checkpoint; }
#endif
#endif

void framebuffer_descriptor_checkpoint(unsigned int checkpoint);
