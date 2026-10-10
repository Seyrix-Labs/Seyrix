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
static struct ps2_decoder decoder;
static const char owner;
char ps2_keyboard_decode(struct ps2_decoder *d,uint8_t code)
{
    if (d->pause) { --d->pause; return 0; }
    if (code==0xe1) { d->pause=5; d->extended=false; return 0; }
    if (code==0xe0) { d->extended=true; return 0; }
    bool extended=d->extended; d->extended=false;
    bool release=(code&0x80)!=0; code&=0x7f;
    if (extended) {
        if (release) { return 0; }
        unsigned int usage=0;
        switch(code) {
        case 0x49: usage=0x4b; break; case 0x51: usage=0x4e; break;
        case 0x47: usage=0x4a; break; case 0x4f: usage=0x4d; break;
        case 0x48: usage=0x52; break; case 0x50: usage=0x51; break;
        case 0x1c: return '\n'; case 0x35: return '/'; default: return 0;
        }
        return keyboard_navigation(usage,d->left || d->right);
    }
    if (code==42) { d->left=!release; return 0; }
    if (code==54) { d->right=!release; return 0; }
    if (code==58) { if (!release && !d->caps_down) { d->caps=!d->caps; } d->caps_down=!release; return 0; }
    if (release || code>=sizeof(normal)) { return 0; }
    return keyboard_translate(normal[code],d->left || d->right,d->caps);
}
static void input(void *context)
{
    (void)context;
    uint8_t status = inb(0x64);
    if (!(status & 1)) { return; }
    uint8_t code = inb(0x60);
    if (status & 0xe0) { return; }
    char c=ps2_keyboard_decode(&decoder,code);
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
