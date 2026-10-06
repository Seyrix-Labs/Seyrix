#include <seyrix/keyboard.h>
#include <seyrix/irq.h>
#include "../arch/x86_64/io.h"
static const char normal[58] = {
    [2]='1',[3]='2',[4]='3',[5]='4',[6]='5',[7]='6',[8]='7',[9]='8',[10]='9',[11]='0',
    [12]='-',[13]='=',[14]='\b',[15]='\t',[16]='q',[17]='w',[18]='e',[19]='r',[20]='t',
    [21]='y',[22]='u',[23]='i',[24]='o',[25]='p',[26]='[',[27]=']',[28]='\n',
    [30]='a',[31]='s',[32]='d',[33]='f',[34]='g',[35]='h',[36]='j',[37]='k',[38]='l',
    [39]=';',[40]='\'',[41]='`',[43]='\\',[44]='z',[45]='x',[46]='c',[47]='v',[48]='b',
    [49]='n',[50]='m',[51]=',',[52]='.',[53]='/',[57]=' '
};
static bool left, right, caps, caps_down;
static unsigned int discard;
static const char owner;
static void input(void *context)
{
    (void)context;
    uint8_t status = inb(0x64);
    if (!(status & 1)) { return; }
    uint8_t code = inb(0x60);
    if (status & 0xe0) { return; }
    if (discard) { --discard; return; }
    if (code == 0xe0 || code == 0xe1) { discard = code == 0xe0 ? 1u : 5u; return; }
    bool release = (code & 0x80) != 0; code &= 0x7f;
    if (code == 42) { left = !release; return; }
    if (code == 54) { right = !release; return; }
    if (code == 58) { if (!release && !caps_down) { caps = !caps; } caps_down = !release; return; }
    if (release) { return; }
    if (code >= sizeof(normal)) { return; }
    char c = keyboard_translate(normal[code],left || right,caps);
    if (c) { keyboard_push(c); }
}
static bool command(uint8_t value)
{
    for (unsigned int i = 0; i < 100000; ++i) {
        if (!(inb(0x64) & 2)) { outb(0x64, value); return true; }
    }
    return false;
}
bool ps2_keyboard_init(void)
{
    if (!command(0xad)) { return false; }
    for (unsigned int i = 0; i < 256 && (inb(0x64) & 1); ++i) { (void)inb(0x60); }
    if (!command(0x20)) { return false; }
    uint8_t config = 0; bool got = false;
    for (unsigned int i = 0; i < 100000; ++i) {
        if (inb(0x64) & 1) { config = inb(0x60); got = true; break; }
    }
    if (!got || !command(0x60)) { return false; }
    bool sent = false;
    for (unsigned int i = 0; i < 100000; ++i) {
        if (!(inb(0x64) & 2)) { outb(0x60, (uint8_t)((config | 0x41) & ~0x10)); sent = true; break; }
    }
    return sent && command(0xae) && irq_register(1, &owner, input, 0) && irq_set_mask(1, &owner, false);
}
