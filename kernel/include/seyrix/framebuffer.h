#ifndef SEYRIX_FRAMEBUFFER_H
#define SEYRIX_FRAMEBUFFER_H
#include <stdint.h>
struct limine_framebuffer_response;
struct limine_memmap_response;
void framebuffer_early(const struct limine_framebuffer_response *response, uint64_t hhdm, const struct limine_memmap_response *memory);
void framebuffer_capture(const struct limine_framebuffer_response *response);
void framebuffer_map(void);
void framebuffer_owned(void);
void framebuffer_boot_message(void);
void framebuffer_console_clear(void);
void framebuffer_console_put(char c);
#endif
