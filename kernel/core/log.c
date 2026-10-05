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
