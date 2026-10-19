#ifndef SEYRIX_LOG_H
#define SEYRIX_LOG_H
#include <stdbool.h>
#include <stdint.h>

#define SEYRIX_LOG_ERROR_VALUE 0
#define SEYRIX_LOG_WARN_VALUE 1
#define SEYRIX_LOG_INFO_VALUE 2
#define SEYRIX_LOG_DEBUG_VALUE 3
#define SEYRIX_LOG_TRACE_VALUE 4

enum seyrix_log_level {
    SEYRIX_LOG_ERROR = SEYRIX_LOG_ERROR_VALUE,
    SEYRIX_LOG_WARN = SEYRIX_LOG_WARN_VALUE,
    SEYRIX_LOG_INFO = SEYRIX_LOG_INFO_VALUE,
    SEYRIX_LOG_DEBUG = SEYRIX_LOG_DEBUG_VALUE,
    SEYRIX_LOG_TRACE = SEYRIX_LOG_TRACE_VALUE
};

#ifndef SEYRIX_LOG_LEVEL
#define SEYRIX_LOG_LEVEL SEYRIX_LOG_INFO_VALUE
#endif
#if SEYRIX_LOG_LEVEL < SEYRIX_LOG_ERROR_VALUE || SEYRIX_LOG_LEVEL > SEYRIX_LOG_TRACE_VALUE
#error "SEYRIX_LOG_LEVEL must select ERROR through TRACE"
#endif

void log_text(const char *text);
void log_hex(const char *label, uint64_t value);
bool log_level_enabled(enum seyrix_log_level level);
void log_at_level(enum seyrix_log_level level, const char *text);
void log_hex_at_level(enum seyrix_log_level level, const char *label, uint64_t value);

#define log_error(text) log_at_level(SEYRIX_LOG_ERROR,(text))
#define log_warn(text) log_at_level(SEYRIX_LOG_WARN,(text))
#define log_info(text) log_at_level(SEYRIX_LOG_INFO,(text))
#define log_debug(text) log_at_level(SEYRIX_LOG_DEBUG,(text))
#define log_trace(text) log_at_level(SEYRIX_LOG_TRACE,(text))
#define log_error_hex(label,value) log_hex_at_level(SEYRIX_LOG_ERROR,(label),(value))
#define log_warn_hex(label,value) log_hex_at_level(SEYRIX_LOG_WARN,(label),(value))
#define log_info_hex(label,value) log_hex_at_level(SEYRIX_LOG_INFO,(label),(value))
#define log_debug_hex(label,value) log_hex_at_level(SEYRIX_LOG_DEBUG,(label),(value))
#define log_trace_hex(label,value) log_hex_at_level(SEYRIX_LOG_TRACE,(label),(value))
#endif
