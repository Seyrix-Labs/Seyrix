#include <seyrix/keyboard.h>
#include <seyrix/graphics.h>
#include <seyrix/tty.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/usb.h>
#include <seyrix/framebuffer.h>
#define CAPACITY 128u
static char queue[CAPACITY];
static unsigned int head, tail, used, dropped;
static uint64_t worker_id;
char keyboard_translate(char c, bool shift, bool caps)
{
    if (c >= 'a' && c <= 'z') { return shift != caps ? (char)(c-'a'+'A') : c; }
    const char plain[] = "1234567890-=[];\'`\\,./";
    const char upper[] = "!@#$%^&*()_+{}:\"~|<>?";
    if (shift) {
        for (unsigned int i = 0; i < sizeof(plain)-1; ++i) { if (c == plain[i]) { return upper[i]; } }
    }
    return c;
}
void keyboard_push(char c)
{
    if (graphics_active()) { return; }
    /* IRQ producer: drop newest, retain FIFO order, never allocate. */
    if (used == CAPACITY) { ++dropped; return; }
    queue[tail] = c; tail = (tail + 1) % CAPACITY; ++used;
    (void)thread_wake(worker_id);
}
static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        irq_state flags = arch_irq_save();
        while (!used) { thread_block_locked(); }
        char c = queue[head]; head = (head + 1) % CAPACITY; --used;
        arch_irq_restore(flags);
        if (graphics_active()) { continue; }
        int event=(int8_t)c;
        if (event<0 && event>=-(int)CONSOLE_END) { framebuffer_console_navigate((enum console_navigation)-event); }
#if !defined(SEYRIX_AUTH_DIAGNOSTIC) || defined(SEYRIX_PHYSICAL_ACCEPTANCE) || defined(SEYRIX_4K_RUNBOUND_VERIFY)
        else { tty_key(c); }
#endif
#ifndef SEYRIX_STORAGE_IDENTITY
        usb_input_notice();
#endif
    }
}
void keyboard_init(void)
{
    irq_state flags = arch_irq_save();
    for (unsigned int i = 0; i < CAPACITY+1; ++i) { keyboard_push((char)(i%95+32)); }
    if (used != CAPACITY || dropped != 1) { kernel_panic("Keyboard bounded queue"); }
    for (unsigned int i = 0; i < CAPACITY; ++i) {
        if (queue[head] != (char)(i%95+32)) { kernel_panic("Keyboard FIFO order"); }
        head = (head+1)%CAPACITY; --used;
    }
    head = 0; tail = 0; dropped = 0;
    log_text("PASS: Phase5C keyboard queue FIFO and drop-newest overflow.\n");
    worker_id = thread_create(worker, 0);
    if (!worker_id) { kernel_panic("Keyboard worker allocation"); }
    arch_irq_restore(flags);
}
unsigned int keyboard_dropped(void) { return dropped; }
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
void keyboard_discard_input(void) { irq_state f=arch_irq_save(); head=tail=used=0; arch_irq_restore(f); }
#endif
