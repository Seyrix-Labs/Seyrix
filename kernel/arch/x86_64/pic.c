#include <seyrix/irq.h>
#include <seyrix/panic.h>
#include <seyrix/sync.h>
#include "io.h"
static bool initialized;
static void write_slow(uint16_t port, uint8_t value)
{
    outb(port, value);
    outb(0x80, 0);
}
static int pic_line(uint64_t vector)
{
    return vector >= 32 && vector < 48 ? (int)(vector - 32) : -1;
}
static bool pic_mask(unsigned int line, bool masked)
{
    if (line >= 16 || line == 2) { return false; }
    uint16_t port = line < 8 ? 0x21 : 0xa1;
    uint8_t bit = (uint8_t)(1u << (line % 8));
    uint8_t value = inb(port);
    outb(port, masked ? (uint8_t)(value | bit) : (uint8_t)(value & (uint8_t)~bit));
    /* Cascade enabled only when a slave source is enabled. */
    if (line >= 8) {
        uint8_t master = inb(0x21);
        outb(0x21, inb(0xa1) == 0xff ? (uint8_t)(master | 4) : (uint8_t)(master & 0xfb));
    }
    return true;
}
static bool pic_is_masked(unsigned int line)
{
    return line >= 16 || (inb(line < 8 ? 0x21 : 0xa1) & (1u << (line % 8))) != 0;
}
static bool pic_begin(unsigned int line)
{
    if (line == 7 || line == 15) {
        uint16_t port = line == 7 ? 0x20 : 0xa0;
        outb(port, 0x0b);
        if ((inb(port) & 0x80) == 0) {
            if (line == 15) { outb(0x20, 0x20); }
            return false; /* Spurious IRQ7: no EOI; IRQ15: master only. */
        }
    }
    return true;
}
static void pic_end(unsigned int line)
{
    if (line >= 8) { outb(0xa0, 0x20); }
    outb(0x20, 0x20);
}
const struct irq_controller *arch_interrupt_controller_init(void)
{
    static const struct irq_controller controller = {
        16, pic_line, pic_mask, pic_is_masked, pic_begin, pic_end
    };
    if (initialized || arch_irq_enabled()) { kernel_panic("Invalid PIC initialization state"); }
    outb(0x21, 0xff); outb(0xa1, 0xff);
    write_slow(0x20, 0x11); write_slow(0xa0, 0x11);
    write_slow(0x21, 32); write_slow(0xa1, 40);
    write_slow(0x21, 4); write_slow(0xa1, 2);
    write_slow(0x21, 1); write_slow(0xa1, 1);
    outb(0x21, 0xff); outb(0xa1, 0xff);
    initialized = true;
    return &controller;
}
