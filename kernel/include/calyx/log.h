#ifndef CALYX_LOG_H
#define CALYX_LOG_H
#include <stdint.h>
void log_text(const char *text);
void log_hex(const char *label, uint64_t value);
#endif
