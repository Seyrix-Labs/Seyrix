#include <seyrix/arch.h>
#include <seyrix/log.h>


void log_text(const char *text)
{
    (void)arch_serial_write(text); /* UART absence must not block visual boot. */
}

void log_hex(const char *label, uint64_t value)
{
    char buffer[20] = "0x0000000000000000\n";
    const char digits[] = "0123456789abcdef";
    for (unsigned int i = 0; i < 16; ++i) {
        buffer[17 - i] = digits[value & 15];
        value >>= 4;
    }
    log_text(label);
    log_text(buffer);
}

bool log_level_enabled(enum seyrix_log_level level)
{
    return level >= SEYRIX_LOG_ERROR && level <= SEYRIX_LOG_LEVEL;
}

void log_at_level(enum seyrix_log_level level, const char *text)
{
    if (log_level_enabled(level)) { log_text(text); }
}

void log_hex_at_level(enum seyrix_log_level level, const char *label, uint64_t value)
{
    if (log_level_enabled(level)) { log_hex(label,value); }
}
