#include <seyrix/tty.h>
#include <seyrix/framebuffer.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/usercopy.h>
#include <seyrix/abi.h>
#include <seyrix/log.h>
#include <seyrix/time.h>
#include <seyrix/process.h>
#include <seyrix/syscall.h>
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
#include <seyrix/arch.h>
#endif
#if defined(SEYRIX_4K_RUNBOUND) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
#include <seyrix/memory.h>
#endif
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
#include <seyrix/keyboard.h>
#endif
static bool initialized, overflow;
#if defined(SEYRIX_4K_RUNBOUND) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
static char edit[512],complete[512];
#else
static char edit[256], complete[256];
#endif
static size_t editing, available, consumed;
static uint64_t reader, reader_pid, blocks, blocked_ticks;
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
static bool confirmation_armed;
#endif
uint64_t tty_blocks(void) { return blocks; }
uint64_t tty_block_ticks(void) { return blocked_ticks; }
bool tty_waiting(void) { return reader != 0 && available == 0; }
void tty_cancel(uint64_t pid) { if (reader_pid == pid) { reader = 0; reader_pid = 0; } }
bool tty_ready(void) { return initialized; }
void tty_write(const char *data, size_t size)
{
    irq_state flags = arch_irq_save();
#if SEYRIX_CONSOLE_VISIBILITY >= 3
    if (thread_current_process()) { framebuffer_visibility_write(true,data,size); }
#endif
    framebuffer_console_write(data,size);
#if SEYRIX_CONSOLE_VISIBILITY >= 3
    if (thread_current_process()) { framebuffer_visibility_write(false,data,size); }
#endif
    /* Independent diagnostic mirror, never the display dependency. */
    char staging[2] = {0,0};
    for (size_t i = 0; i < size; ++i) { staging[0] = data[i]; log_text(staging); }
    arch_irq_restore(flags);
}
void tty_clear(void) { framebuffer_console_clear(); }
void tty_init(void)
{
#if !SEYRIX_NVME_DIAGNOSTIC
    framebuffer_console_clear();
#endif
    initialized = true;
}
void tty_key(char c)
{
    irq_state flags = arch_irq_save();
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
    if (!confirmation_armed) { arch_irq_restore(flags); return; }
#endif
    if (available) { arch_irq_restore(flags); return; }
    if (c == '\b') {
        if (editing && !overflow) { --editing; tty_write("\b",1); }
    } else if (c == '\n') {
        tty_write("\n",1);
        if (overflow) { editing = 0; overflow = false; tty_write("Input line too long; discarded.\n",32); }
        edit[editing++] = '\n';
        for (size_t i = 0; i < editing; ++i) { complete[i] = edit[i]; }
        available = editing; consumed = 0; editing = 0; (void)thread_wake(reader);
    } else if ((c >= 32 && c <= 126) || c == '\t') {
        if (editing == sizeof(edit)-1) { overflow = true; }
        if (!overflow) { edit[editing++] = c; tty_write(&c,1); }
    }
    arch_irq_restore(flags);
}
#if (defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE)) && !defined(SEYRIX_PATRIOT_4K)
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
bool tty_acceptance_confirmation(const char *phrase)
{
    irq_state flags=arch_irq_save();
    confirmation_armed=false;
    keyboard_discard_input();
    editing=available=consumed=0; overflow=false;
    static const char prompt[]="Fresh confirmation required. Type exactly (or CANCEL):\n";
    tty_write(prompt,sizeof(prompt)-1);
    size_t n=0; while (phrase[n]) { ++n; }
    tty_write(phrase,n); tty_write("\n> ",3);
    keyboard_discard_input();
    confirmation_armed=true; reader=thread_current_id();
    while (!available) { thread_block_locked(); }
    bool match=!overflow && available==n+1 && complete[n]=='\n';
    for (size_t i=0;match && i<n;++i) { match=complete[i]==phrase[i]; }
    confirmation_armed=false; reader=0; editing=available=consumed=0;
    keyboard_discard_input();
    arch_irq_restore(flags); return match;
}
#else
bool tty_physical_confirmation(void)
{
    static const char phrase[]="PATRIOT BURST DESTRUCTIVE WRITE TEST\n";
    irq_state flags=arch_irq_save();
    keyboard_discard_input();
    editing=available=consumed=0; overflow=false;
    static const char prompt[]="Type exactly: PATRIOT BURST DESTRUCTIVE WRITE TEST\n> ";
    tty_write(prompt,sizeof(prompt)-1);
    confirmation_armed=true; reader=thread_current_id();
    while (!available) { thread_block_locked(); }
    bool match=available==sizeof(phrase)-1;
    for (size_t i=0;match && i<available;++i) { match=complete[i]==phrase[i]; }
    confirmation_armed=false; reader=0; editing=available=consumed=0;
    arch_irq_restore(flags); return match;
}
#endif
#endif
int64_t tty_read(uint64_t destination, size_t size)
{
    if (!size) { return 0; }
    if (reader && reader != thread_current_id()) { return -SEYRIX_ERR_INVAL; }
    while (!available) {
        /* The normal boot's first reader is /bin/sh, after welcome + prompt.
         * This executes inside the real Ring3 read syscall, not at enqueue. */
        framebuffer_startup_checkpoint(24);
        framebuffer_visibility_ready();
        reader = thread_current_id();
        reader_pid = thread_current_process()->pid;
        uint64_t before = kernel_ticks(); ++blocks;
        /* Publish waiter and block atomically with IF clear. GS is restored
         * to the scheduler's ordinary state across the suspension. */
        arch_syscall_block();
        blocked_ticks += kernel_ticks()-before;
    }
    reader = 0; reader_pid = 0;
    size_t n = available < size ? available : size;
    if (!usercopy_to(destination, complete + consumed, n)) { return -SEYRIX_ERR_FAULT; }
    consumed += n; available -= n;
    return (int64_t)n;
}

#if defined(SEYRIX_4K_RUNBOUND) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
bool tty_runbound_line(char *out,size_t capacity)
{
    if (!out || capacity<2) { return false; }
    irq_state flags=arch_irq_save();confirmation_armed=false;keyboard_discard_input();editing=available=consumed=0;overflow=false;
    tty_write("\n> ",3);reader=thread_current_id();confirmation_armed=true;
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    (void)arch_serial_write("USB_RUNBOUND_INPUT_ARMED\n");
#endif
    while (!available) { thread_block_locked(); }
    bool valid=!overflow && available<capacity && available && complete[available-1]=='\n';
    if (valid) { memcpy(out,complete,available-1);out[available-1]=0; }
    confirmation_armed=false;reader=0;editing=available=consumed=0;keyboard_discard_input();arch_irq_restore(flags);return valid;
}
#endif
