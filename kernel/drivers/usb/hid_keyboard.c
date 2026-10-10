#include <seyrix/usb.h>
#include <seyrix/keyboard.h>
static char usage_ascii(uint8_t usage)
{
    if (usage >= 4 && usage <= 29) { return (char)('a'+usage-4); }
    if (usage >= 30 && usage <= 38) { return (char)('1'+usage-30); }
    static const char keys[] = {'0','\n','\x1b','\b','\t',' ','-','=','[',']','\\',0,';','\'','`',',','.','/'};
    return usage >= 39 && usage < 39+sizeof(keys) ? keys[usage-39] : 0;
}
bool hid_keyboard_report(struct hid_keyboard *k, const uint8_t *r, size_t size, hid_emit emit, void *context)
{
    if (!k || !r || size != 8 || !emit || r[1]) { return false; }
    /* ErrorRollOver/POSTFail/ErrorUndefined invalidate the entire array.
     * Retain prior state so recovery cannot synthesize duplicate held keys. */
    for (unsigned int i = 2; i < 8; ++i) { if (r[i] && r[i] <= 3) { return false; } }
    for (unsigned int i = 2; i < 8; ++i) {
        if (!r[i]) { continue; }
        bool seen = false;
        for (unsigned int j = 0; j < 6; ++j) { if (k->previous[j] == r[i]) { seen = true; } }
        for (unsigned int j = 2; j < i; ++j) { if (r[j] == r[i]) { seen = true; } }
        char c = keyboard_translate(usage_ascii(r[i]),(r[0] & 0x22) != 0,false);
        char navigation=keyboard_navigation(r[i],(r[0]&0x22)!=0);
        if (navigation) { c=navigation; }
        if (!seen && c && c != '\x1b') { emit(c,context); }
    }
    for (unsigned int i = 0; i < 6; ++i) { k->previous[i] = r[i+2]; }
    return true;
}
