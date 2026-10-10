#include <seyrix/arch.h>
#include "io.h"

#define COM1 0x3f8
#define POLL_LIMIT 1000000u

static bool serial_ready;

bool arch_serial_init(void)
{
    serial_ready = false;
    /* An absent UART commonly reads all ones. Do not spend per-byte budgets
     * on it, or mistake the floating THRE bit for a functioning port. */
    if (inb(COM1 + 5) == 0xff) { return false; }
    outb(COM1 + 1, 0x00); /* Mask UART interrupts. */
    outb(COM1 + 3, 0x80); /* Divisor latch. */
    outb(COM1 + 0, 0x01); /* 115200 baud. */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); /* 8 data bits, no parity, 1 stop bit. */
    outb(COM1 + 2, 0xc7); /* Enable and clear FIFOs. */
    outb(COM1 + 4, 0x1e); /* Loopback self-check. */
    outb(COM1 + 0, 0xae);
    /* Loopback transmission takes time on real UARTs. Wait for receive-ready,
     * independently bounded while interrupts and the kernel timer are absent. */
    for (unsigned int i = 0; i < POLL_LIMIT; ++i) {
        uint8_t status = inb(COM1 + 5);
        if (status == 0xff) { break; }
        if (status & 1) { serial_ready = inb(COM1 + 0) == 0xae; break; }
        __asm__ volatile ("pause");
    }
    outb(COM1 + 4, 0x03); /* Normal mode, DTR and RTS. */
    return serial_ready;
}

static bool serial_putc(char c)
{
    for (unsigned int i = 0; i < POLL_LIMIT; ++i) {
        uint8_t status = inb(COM1 + 5);
        if (status == 0xff) { return false; }
        if ((status & 0x20) != 0) {
            outb(COM1, (uint8_t)c);
            return true;
        }
        __asm__ volatile ("pause");
    }
    return false;
}

bool arch_serial_write(const char *text)
{
    if (!serial_ready) {
        return false;
    }
    while (*text != '\0') {
        if (*text == '\n' && !serial_putc('\r')) {
            serial_ready = false;
            return false;
        }
        if (!serial_putc(*text++)) {
            serial_ready = false;
            return false;
        }
    }
    return true;
}
