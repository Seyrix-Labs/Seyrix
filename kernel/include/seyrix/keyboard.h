#ifndef SEYRIX_KEYBOARD_H
#define SEYRIX_KEYBOARD_H
#include <stdbool.h>
#include <stdint.h>
#include <seyrix/console.h>
/* Negative byte events travel through the existing bounded FIFO and USB emit
 * callback. They are interpreted by the worker, never sent to TTY stdin. */
static inline char keyboard_navigation(unsigned int usage,bool shift)
{
    unsigned int key=0;
    if (usage==0x4b) { key=CONSOLE_PAGE_UP; }
    else if (usage==0x4e) { key=CONSOLE_PAGE_DOWN; }
    else if (usage==0x4a) { key=CONSOLE_HOME; }
    else if (usage==0x4d) { key=CONSOLE_END; }
    else if (shift && usage==0x52) { key=CONSOLE_UP; }
    else if (shift && usage==0x51) { key=CONSOLE_DOWN; }
    return key ? (char)(-(int)key) : 0;
}
struct ps2_decoder { bool left,right,caps,caps_down,extended; unsigned int pause; };
char ps2_keyboard_decode(struct ps2_decoder *,uint8_t);
bool ps2_keyboard_init(void);
void keyboard_push(char c);
void keyboard_init(void);
#if defined(SEYRIX_PHYSICAL_WRITE) || defined(SEYRIX_PHYSICAL_ACCEPTANCE) || defined(SEYRIX_4K_RUNBOUND_VERIFY) || defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
void keyboard_discard_input(void);
#endif
unsigned int keyboard_dropped(void);
char keyboard_translate(char base, bool shift, bool caps);
#endif
