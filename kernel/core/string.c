#include <stddef.h>

/* Compiler-emitted freestanding helpers, with volatile loops to prevent
 * optimization back into calls to these same functions. */
void *memset(void *destination, int value, size_t length)
{
    volatile unsigned char *out = destination;
    for (size_t i = 0; i < length; ++i) {
        out[i] = (unsigned char)value;
    }
    return destination;
}

void *memcpy(void *destination, const void *source, size_t length)
{
    volatile unsigned char *out = destination;
    const volatile unsigned char *in = source;
    for (size_t i = 0; i < length; ++i) {
        out[i] = in[i];
    }
    return destination;
}
