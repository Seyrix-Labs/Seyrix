#include "aero/textfield.hpp"

namespace Aero {

TextField::TextField(uint8_t capacity) : text_{},capacity_(capacity>Capacity ? Capacity : capacity),length_(0),cursor_(0)
{
    if(!capacity_) { capacity_=Capacity; }
    setFocusable(true);
}

bool TextField::setText(const char *text)
{
    if(!text) { return false; }
    uint32_t oldCursorX=6u+prefixWidth(cursor_);
    uint32_t oldEndX=6u+prefixWidth(length_);
    uint32_t source=0; uint8_t output=0; bool complete=true;
    while(source<1024u && text[source]) {
        uint8_t byte=(uint8_t)text[source]; char character='?'; uint32_t step=1;
        if(byte>=0x20u && byte<=0x7eu) { character=(char)byte; }
        else if(byte<0x20u || byte==0x7fu) { character=0; }
        else if(byte>=0xc2u && byte<=0xf4u) {
            uint32_t expected=byte<0xe0u ? 2u : byte<0xf0u ? 3u : 4u;
            bool valid=source+expected<=1024u;
            for(uint32_t i=1;valid && i<expected;++i) {
                uint8_t continuation=(uint8_t)text[source+i];
                if(!continuation || (continuation&0xc0u)!=0x80u) { valid=false; break; }
                if(i==1u && ((byte==0xe0u && continuation<0xa0u) ||
                   (byte==0xedu && continuation>=0xa0u) ||
                   (byte==0xf0u && continuation<0x90u) ||
                   (byte==0xf4u && continuation>0x8fu))) { valid=false; break; }
            }
            if(valid) { step=expected; }
        }
        if(character && output<capacity_) { text_[output++]=character; }
        else if(character) { complete=false; }
        source+=step;
    }
    if(source==1024u) { complete=false; }
    length_=output; cursor_=output; text_[length_]=0;
    invalidateEdit(6u,oldEndX,oldCursorX);
    return complete;
}

void TextField::clear()
{
    uint32_t oldCursorX=6u+prefixWidth(cursor_);
    uint32_t oldEndX=6u+prefixWidth(length_);
    length_=cursor_=0; text_[0]=0;
    invalidateEdit(6u,oldEndX,oldCursorX);
}

Size TextField::preferredSize() const { return {180u,32u}; }
Size TextField::minimumSize() const { return {48u,28u}; }

void TextField::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    Rect area=bounds(); const Theme &colors=theme();
    (void)canvas.fillRect({absoluteX,absoluteY,area.width,area.height},colors.border);
    if(area.width>2u && area.height>2u) {
        (void)canvas.fillRect({absoluteX+1,absoluteY+1,area.width-2u,area.height-2u},colors.window);
    }
    Font font=Font::System(14);
    int32_t textY=absoluteY+(int32_t)(area.height>20u ? (area.height-20u)/2u : 0u);
    (void)canvas.drawText({absoluteX+6,textY},text_,colors.text,font);
    if(isFocused() && isEnabled()) {
        char prefix[Capacity+1u];
        for(uint8_t i=0;i<cursor_;++i) { prefix[i]=text_[i]; }
        prefix[cursor_]=0;
        Size cursorSize=font.measure(prefix);
        int32_t cursorX=absoluteX+6+(int32_t)cursorSize.width;
        (void)canvas.drawLine({cursorX,absoluteY+5},{cursorX,absoluteY+(int32_t)area.height-6},colors.accent);
    }
}

bool TextField::pointerEvent(const PointerEvent &event)
{
    if(event.type!=PointerType::Press || !event.inside) { return true; }
    uint32_t oldX=6u+prefixWidth(cursor_);
    int32_t target=event.x-6;
    uint32_t position=0; uint8_t index=0;
    Font font=Font::System(14);
    while(index<length_) {
        char one[2]={text_[index],0};
        Size advance=font.measure(one);
        if((int64_t)position+(int64_t)advance.width/2>=target) { break; }
        position+=advance.width; ++index;
    }
    cursor_=index; invalidateCaret(oldX,6u+prefixWidth(cursor_)); return true;
}

void TextField::insert(char character)
{
    if(length_>=capacity_ || character<0x20 || character>0x7e) { return; }
    uint32_t oldCursorX=6u+prefixWidth(cursor_);
    uint32_t oldEndX=6u+prefixWidth(length_);
    for(uint8_t index=length_;index>cursor_;--index) { text_[index]=text_[index-1u]; }
    text_[cursor_++]=character; ++length_; text_[length_]=0;
    invalidateEdit(oldCursorX,oldEndX,oldCursorX);
}

void TextField::eraseBeforeCursor()
{
    if(!cursor_) { return; }
    uint32_t oldCursorX=6u+prefixWidth(cursor_);
    uint32_t oldEndX=6u+prefixWidth(length_);
    uint32_t changedX=6u+prefixWidth(cursor_-1u);
    for(uint8_t index=cursor_-1u;index<length_;++index) { text_[index]=text_[index+1u]; }
    --cursor_; --length_; invalidateEdit(changedX,oldEndX,oldCursorX);
}

void TextField::eraseAtCursor()
{
    if(cursor_>=length_) { return; }
    uint32_t oldCursorX=6u+prefixWidth(cursor_);
    uint32_t oldEndX=6u+prefixWidth(length_);
    for(uint8_t index=cursor_;index<length_;++index) { text_[index]=text_[index+1u]; }
    --length_; invalidateEdit(oldCursorX,oldEndX,oldCursorX);
}

uint32_t TextField::prefixWidth(uint8_t length) const
{
    if(length>length_) { length=length_; }
    char prefix[Capacity+1u];
    for(uint8_t index=0;index<length;++index) { prefix[index]=text_[index]; }
    prefix[length]=0;
    return Font::System(14).measure(prefix).width;
}

void TextField::invalidateCaret(uint32_t oldX,uint32_t newX)
{
    Rect area=bounds();
    uint32_t caretHeight=area.height>10u ? area.height-10u : area.height;
    invalidate({(int32_t)oldX,5u,2u,caretHeight});
    invalidate({(int32_t)newX,5u,2u,caretHeight});
}

void TextField::invalidateEdit(uint32_t startX,uint32_t oldEndX,uint32_t oldCursorX)
{
    Rect area=bounds();
    uint32_t newCursorX=6u+prefixWidth(cursor_);
    uint32_t newEndX=6u+prefixWidth(length_);
    uint32_t endX=oldEndX>newEndX ? oldEndX : newEndX;
    if(endX<startX+2u) { endX=startX+2u; }
    if(area.width>6u && endX>area.width-6u) { endX=area.width-6u; }
    uint32_t textY=area.height>20u ? (area.height-20u)/2u : 0u;
    uint32_t textHeight=Font::System(14).measure("M").height;
    if(startX<endX) { invalidate({(int32_t)startX,(int32_t)textY,endX-startX,textHeight}); }
    invalidateCaret(oldCursorX,newCursorX);
}

bool TextField::keyEvent(const KeyEvent &event)
{
    if(!event.pressed || !isEnabled()) { return false; }
    if(event.usage==42u) { eraseBeforeCursor(); return true; }
    if(event.usage==76u) { eraseAtCursor(); return true; }
    if(event.usage==80u) { if(cursor_) { uint32_t oldX=6u+prefixWidth(cursor_); --cursor_; invalidateCaret(oldX,6u+prefixWidth(cursor_)); } return true; }
    if(event.usage==79u) { if(cursor_<length_) { uint32_t oldX=6u+prefixWidth(cursor_); ++cursor_; invalidateCaret(oldX,6u+prefixWidth(cursor_)); } return true; }
    if(event.usage>=4u && event.usage<=29u) { insert((char)('a'+event.usage-4u)); return true; }
    if(event.usage>=30u && event.usage<=38u) { insert((char)('1'+event.usage-30u)); return true; }
    if(event.usage==39u) { insert('0'); return true; }
    if(event.usage==44u) { insert(' '); return true; }
    if(event.usage==45u) { insert('-'); return true; }
    if(event.usage==46u) { insert('='); return true; }
    if(event.usage==47u) { insert('['); return true; }
    if(event.usage==48u) { insert(']'); return true; }
    if(event.usage==49u) { insert('\\'); return true; }
    if(event.usage==51u) { insert(';'); return true; }
    if(event.usage==52u) { insert('\''); return true; }
    if(event.usage==53u) { insert('`'); return true; }
    if(event.usage==54u) { insert(','); return true; }
    if(event.usage==55u) { insert('.'); return true; }
    if(event.usage==56u) { insert('/'); return true; }
    return false;
}

}
