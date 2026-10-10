#ifndef SEYRIX_SHUTDOWN_H
#define SEYRIX_SHUTDOWN_H
#include <stdbool.h>
#include <stdint.h>
enum shutdown_state { SHUTDOWN_SUCCESS, SHUTDOWN_DEFERRED, SHUTDOWN_TIMEOUT, SHUTDOWN_FAILED };
struct shutdown_result {
    const char *controller;
    unsigned int identity;
    const char *stage;
    enum shutdown_state state;
    uint32_t native_error;
    bool dma_quarantined;
};
static inline bool shutdown_safe(struct shutdown_result r) { return r.state == SHUTDOWN_SUCCESS; }
#endif
