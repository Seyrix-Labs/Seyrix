#ifndef SEYRIX_LOG_H
#define SEYRIX_LOG_H
#include <stdint.h>
void log_text(const char *text);
void log_hex(const char *label, uint64_t value);
#endif
