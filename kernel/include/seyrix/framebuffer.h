#ifndef SEYRIX_FRAMEBUFFER_H
#define SEYRIX_FRAMEBUFFER_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <seyrix/console.h>
#include <seyrix/graphics_abi.h>
bool framebuffer_graphics_info(struct gfx_display *);
void framebuffer_graphics_mode(bool);
uint64_t framebuffer_graphics_present(const uint32_t *, unsigned int, unsigned int, int32_t, int32_t);
struct console_metrics { uint64_t bytes, reads, full_redraws, rows, cells, characters; };
void framebuffer_console_write(const char *, size_t);
void framebuffer_console_flush(void);
bool framebuffer_available(void);
void framebuffer_checkpoint_status(unsigned int stage, unsigned int event, unsigned int last);
void framebuffer_console_navigate(enum console_navigation);
void framebuffer_console_redraw(void);
struct console_metrics framebuffer_console_metrics(bool reset);
void framebuffer_console_dimensions(unsigned int *, unsigned int *);
bool framebuffer_console_retains_history(void);
uint64_t framebuffer_console_memory_bytes(void);
void console_benchmark(void);
struct limine_framebuffer_response;
struct limine_memmap_response;
#if defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
struct framebuffer_ownership_observation {
    uint64_t physical, bytes, width, height, pitch, bpp, selected_index, framebuffer_count;
};
bool framebuffer_ownership_observe(struct framebuffer_ownership_observation *out);
#endif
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

void framebuffer_boot_trace(unsigned int stage);
void framebuffer_boot_trace_tick(uint64_t ticks);
void framebuffer_descriptor_checkpoint(unsigned int checkpoint);
