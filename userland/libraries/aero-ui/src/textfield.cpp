#include "aero/textfield.hpp"

namespace Aero {

TextField::TextField(uint8_t capacity) : text_{},capacity_(capacity>Capacity ? Capacity : capacity),length_(0),cursor_(0),
    anchor_(0),scroll_x_(0),dragging_selection_(false)
{
    if(!capacity_) { capacity_=Capacity; }
    setFocusable(true);
}

bool TextField::setText(const char *text)
{
    if(!text) { return false; }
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
    length_=output; cursor_=anchor_=output; text_[length_]=0; ensureCaretVisible(); invalidate();
    return complete;
}

void TextField::clear()
{
    length_=cursor_=anchor_=0; scroll_x_=0; text_[0]=0; dragging_selection_=false; invalidate();
}

Size TextField::preferredSize() const { return {180u,32u}; }
Size TextField::minimumSize() const { return {48u,28u}; }

void TextField::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    Rect area=bounds(); const Theme &colors=theme();
    (void)canvas.fillRoundedRect({absoluteX,absoluteY,area.width,area.height},6u,
        isFocused()?colors.accent:colors.border);
    if(area.width>2u && area.height>2u) {
        (void)canvas.fillRoundedRect({absoluteX+1,absoluteY+1,area.width-2u,area.height-2u},5u,colors.window);
    }
    Font font=Font::System(14);
    int32_t textY=absoluteY+(int32_t)(area.height>20u ? (area.height-20u)/2u : 0u);
    Rect textClip={absoluteX+5,absoluteY+2,area.width>10u?area.width-10u:0u,area.height>4u?area.height-4u:0u};
    if(textClip.width && textClip.height && canvas.pushClip(textClip)) {
        uint8_t start=selectionStart(),end=selectionEnd();
        int32_t textX=absoluteX+6-(int32_t)scroll_x_;
        if(start<end) {
            int32_t selectionX=textX+(int32_t)prefixWidth(start);
            uint32_t selectionWidth=prefixWidth(end)-prefixWidth(start);
            (void)canvas.fillRect({selectionX,textY,selectionWidth,font.measure("M").height},colors.accent);
            char before[Capacity+1u],selected[Capacity+1u],after[Capacity+1u];
            uint8_t n=0; for(;n<start;++n) { before[n]=text_[n]; } before[n]=0;
            uint8_t selected_length=0; for(uint8_t i=start;i<end;++i) { selected[selected_length++]=text_[i]; } selected[selected_length]=0;
            uint8_t after_length=0; for(uint8_t i=end;i<length_;++i) { after[after_length++]=text_[i]; } after[after_length]=0;
            (void)canvas.drawText({textX,textY},before,colors.text,font);
            (void)canvas.drawText({textX+(int32_t)prefixWidth(start),textY},selected,0xfff9fbfdu,font);
            (void)canvas.drawText({textX+(int32_t)prefixWidth(end),textY},after,colors.text,font);
        } else { (void)canvas.drawText({textX,textY},text_,colors.text,font); }
        canvas.popClip();
    }
    if(isFocused() && isEnabled()) {
        int32_t cursorX=absoluteX+6+(int32_t)prefixWidth(cursor_)-(int32_t)scroll_x_;
        (void)canvas.drawLine({cursorX,absoluteY+5},{cursorX,absoluteY+(int32_t)area.height-6},colors.accent);
    }
}

bool TextField::pointerEvent(const PointerEvent &event)
{
    if(event.type==PointerType::Move && dragging_selection_) {
        int32_t target=event.x-6+(int32_t)scroll_x_;
        uint32_t position=0; uint8_t index=0; Font font=Font::System(14);
        while(index<length_) { char one[2]={text_[index],0}; Size advance=font.measure(one);
            if((int64_t)position+(int64_t)advance.width/2>=target) { break; }
            position+=advance.width; ++index; }
        moveCursor(index,true); return true;
    }
    if(event.type==PointerType::Release) { dragging_selection_=false; return true; }
    if(event.type!=PointerType::Press || !event.inside) { return true; }
    int32_t target=event.x-6+(int32_t)scroll_x_;
    uint32_t position=0; uint8_t index=0;
    Font font=Font::System(14);
    while(index<length_) {
        char one[2]={text_[index],0};
        Size advance=font.measure(one);
        if((int64_t)position+(int64_t)advance.width/2>=target) { break; }
        position+=advance.width; ++index;
    }
    cursor_=anchor_=index; dragging_selection_=true; ensureCaretVisible(); invalidate(); return true;
}

void TextField::moveCursor(uint8_t position,bool extend)
{
    if(position>length_) { position=length_; }
    if(cursor_==position && (!extend || anchor_==cursor_)) { return; }
    cursor_=position; if(!extend) { anchor_=cursor_; }
    ensureCaretVisible(); invalidate();
}

void TextField::deleteSelection()
{
    uint8_t start=selectionStart(),end=selectionEnd();
    if(start==end) { return; }
    for(uint8_t index=start;index<=length_-(end-start);++index) { text_[index]=text_[index+(end-start)]; }
    length_=(uint8_t)(length_-(end-start)); cursor_=anchor_=start; text_[length_]=0;
}

void TextField::insert(char character)
{
    if(character<0x20 || character>0x7e) { return; }
    deleteSelection();
    if(length_>=capacity_) { return; }
    for(uint8_t index=length_;index>cursor_;--index) { text_[index]=text_[index-1u]; }
    text_[cursor_++]=character; ++length_; anchor_=cursor_; text_[length_]=0; ensureCaretVisible(); invalidate();
}

void TextField::eraseBeforeCursor()
{
    if(selectionStart()!=selectionEnd()) { deleteSelection(); ensureCaretVisible(); invalidate(); return; }
    if(!cursor_) { return; }
    for(uint8_t index=cursor_-1u;index<length_;++index) { text_[index]=text_[index+1u]; }
    --cursor_; anchor_=cursor_; --length_; ensureCaretVisible(); invalidate();
}

void TextField::eraseAtCursor()
{
    if(selectionStart()!=selectionEnd()) { deleteSelection(); ensureCaretVisible(); invalidate(); return; }
    if(cursor_>=length_) { return; }
    for(uint8_t index=cursor_;index<length_;++index) { text_[index]=text_[index+1u]; }
    --length_; anchor_=cursor_; ensureCaretVisible(); invalidate();
}

uint32_t TextField::prefixWidth(uint8_t length) const
{
    if(length>length_) { length=length_; }
    char prefix[Capacity+1u];
    for(uint8_t index=0;index<length;++index) { prefix[index]=text_[index]; }
    prefix[length]=0;
    return Font::System(14).measure(prefix).width;
}

void TextField::ensureCaretVisible()
{
    Rect area=bounds();
    uint32_t available=area.width>12u?area.width-12u:0u;
    uint32_t position=prefixWidth(cursor_),total=prefixWidth(length_);
    if(position<scroll_x_) { scroll_x_=position; }
    else if(position>scroll_x_+available) { scroll_x_=position-available; }
    uint32_t maximum=total>available?total-available:0u;
    if(scroll_x_>maximum) { scroll_x_=maximum; }
}

bool TextField::keyEvent(const KeyEvent &event)
{
    if(!event.pressed || !isEnabled()) { return false; }
    if(event.usage==42u) { eraseBeforeCursor(); return true; }
    if(event.usage==76u) { eraseAtCursor(); return true; }
    if(event.usage==80u) {
        uint8_t next=cursor_;
        if(!event.shift && selectionStart()!=selectionEnd()) { next=selectionStart(); }
        else if(next) { --next; }
        moveCursor(next,event.shift); return true;
    }
    if(event.usage==79u) {
        uint8_t next=cursor_;
        if(!event.shift && selectionStart()!=selectionEnd()) { next=selectionEnd(); }
        else if(next<length_) { ++next; }
        moveCursor(next,event.shift); return true;
    }
    if(event.usage==74u) { moveCursor(0,event.shift); return true; }
    if(event.usage==77u) { moveCursor(length_,event.shift); return true; }
    if(event.usage>=4u && event.usage<=29u) { char c=(char)('a'+event.usage-4u); insert(event.shift?(char)(c-'a'+'A'):c); return true; }
    if(event.usage>=30u && event.usage<=38u) { insert((char)((event.shift?"!@#$%^&*(":"123456789")[event.usage-30u])); return true; }
    if(event.usage==39u) { insert('0'); return true; }
    if(event.usage==44u) { insert(' '); return true; }
    if(event.usage==45u) { insert(event.shift?'_':'-'); return true; }
    if(event.usage==46u) { insert(event.shift?'+':'='); return true; }
    if(event.usage==47u) { insert(event.shift?'{':'['); return true; }
    if(event.usage==48u) { insert(event.shift?'}':']'); return true; }
    if(event.usage==49u) { insert(event.shift?'|':'\\'); return true; }
    if(event.usage==51u) { insert(event.shift?':':';'); return true; }
    if(event.usage==52u) { insert(event.shift?'"':'\''); return true; }
    if(event.usage==53u) { insert(event.shift?'~':'`'); return true; }
    if(event.usage==54u) { insert(event.shift?'<':','); return true; }
    if(event.usage==55u) { insert(event.shift?'>':'.'); return true; }
    if(event.usage==56u) { insert(event.shift?'?':'/'); return true; }
    return false;
}

void TextField::onBoundsChanged()
{ ensureCaretVisible(); }

}
