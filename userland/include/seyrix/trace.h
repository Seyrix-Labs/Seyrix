#ifndef SEYRIX_USER_TRACE_H
#define SEYRIX_USER_TRACE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Bounded debug markers used by the QEMU startup harness. */
void seyrix_trace(const char *stage);
void seyrix_trace_value(const char *metric, uint64_t value);
#ifdef __cplusplus
}
#endif
#endif
