#ifndef SEYRIX_FRAMEBUFFER_H
#define SEYRIX_FRAMEBUFFER_H
struct limine_framebuffer_response;
void framebuffer_capture(const struct limine_framebuffer_response *response);
void framebuffer_boot_message(void);
#endif
