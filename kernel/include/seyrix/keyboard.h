#ifndef SEYRIX_KEYBOARD_H
#define SEYRIX_KEYBOARD_H
#include <stdbool.h>
bool ps2_keyboard_init(void);
void keyboard_push(char c);
void keyboard_init(void);
unsigned int keyboard_dropped(void);
char keyboard_translate(char base, bool shift, bool caps);
#endif
