#include <seyrix/usb.h>
#include <seyrix/keyboard.h>
static char usage_ascii(uint8_t usage)
{
    if (usage >= 4 && usage <= 29) { return (char)('a'+usage-4); }
    if (usage >= 30 && usage <= 38) { return (char)('1'+usage-30); }
    static const char keys[] = {'0','\n','\x1b','\b','\t',' ','-','=','[',']','\\',0,';','\'','`',',','.','/'};
    return usage >= 39 && usage < 39+sizeof(keys) ? keys[usage-39] : 0;
}
bool hid_keyboard_events(struct hid_keyboard *k, const uint8_t *r, size_t size, hid_emit emit, hid_key_emit key, void *context)
{
    if (!k || !r || size != 8 || !emit || r[1]) { return false; }
    /* ErrorRollOver/POSTFail/ErrorUndefined invalidate the entire array.
     * Retain prior state so recovery cannot synthesize duplicate held keys. */
    for (unsigned int i = 2; i < 8; ++i) { if (r[i] && r[i] <= 3) { return false; } }
    if (key) {
        for (unsigned int i=0;i<8;++i) {
            if ((k->previous[6]^r[0])&(1u<<i)) { key((uint8_t)(224+i),(r[0]&(1u<<i))!=0,context); }
        }
        for (unsigned int i=0;i<6;++i) {
            bool held=false, duplicate=false;
            for (unsigned int j=2;j<8;++j) { if (r[j]==k->previous[i]) { held=true; } }
            for (unsigned int j=0;j<i;++j) { if (k->previous[j]==k->previous[i]) { duplicate=true; } }
            if (k->previous[i] && !held && !duplicate) { key(k->previous[i],false,context); }
        }
    }
    for (unsigned int i = 2; i < 8; ++i) {
        if (!r[i]) { continue; }
        bool seen = false;
        for (unsigned int j = 0; j < 6; ++j) { if (k->previous[j] == r[i]) { seen = true; } }
        for (unsigned int j = 2; j < i; ++j) { if (r[j] == r[i]) { seen = true; } }
        char c = keyboard_translate(usage_ascii(r[i]),(r[0] & 0x22) != 0,false);
        char navigation=keyboard_navigation(r[i],(r[0]&0x22)!=0);
        if (navigation) { c=navigation; }
        if (!seen && key) { key(r[i],true,context); }
        if (!seen && c && c != '\x1b') { emit(c,context); }
    }
    for (unsigned int i = 0; i < 6; ++i) { k->previous[i] = r[i+2]; }
    k->previous[6]=r[0];
    return true;
}

bool hid_keyboard_report(struct hid_keyboard *k,const uint8_t *r,size_t n,hid_emit emit,void *context)
{ return hid_keyboard_events(k,r,n,emit,0,context); }
bool hid_mouse_report(const uint8_t *r,size_t n,int8_t *dx,int8_t *dy,uint8_t *buttons)
{ int8_t wheel; return hid_mouse_report_ex(r,n,dx,dy,buttons,&wheel); }
bool hid_mouse_report_ex(const uint8_t *r,size_t n,int8_t *dx,int8_t *dy,uint8_t *buttons,int8_t *wheel)
{
    /* HID boot mouse defines a three-byte prefix; appended data is allowed. */
    if (!r || n<3 || !dx || !dy || !buttons || !wheel || (r[0]&0xf8)) { return false; }
    *dx=(int8_t)r[1]; *dy=(int8_t)r[2]; *buttons=r[0]; *wheel=n>=4 ? (int8_t)r[3] : 0; return true;
}
