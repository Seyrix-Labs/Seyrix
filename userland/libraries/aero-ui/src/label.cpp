#include "aero/label.hpp"

namespace Aero {

Label::Label(const char *text,Font font) : text_{},font_(font),alignment_(Alignment::Left)
{ setFocusable(false); (void)setText(text); }

bool Label::setText(const char *text)
{
    if(!text) { return false; }
    char replacement[128]; uint32_t length=0;
    while(length<127u && text[length]) { replacement[length]=text[length]; ++length; }
    replacement[length]=0;
    bool complete=text[length]==0;
    for(uint32_t i=0;i<=length;++i) { text_[i]=replacement[i]; }
    invalidate();
    return complete;
}

bool Label::setFont(Font font)
{
    if(!font.isValid()) { return false; }
    font_=font; invalidate(); return true;
}

bool Label::setAlignment(Alignment alignment)
{
    if(alignment!=Alignment::Left && alignment!=Alignment::Center && alignment!=Alignment::Right) { return false; }
    alignment_=alignment; invalidate(); return true;
}

Size Label::preferredSize() const
{
    Size measured=font_.measure(text_);
    return {measured.width,measured.height};
}

void Label::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    Rect area=bounds(); Size measured=font_.measure(text_);
    int32_t x=absoluteX;
    if(alignment_==Alignment::Center && area.width>measured.width) {
        x+=(int32_t)((area.width-measured.width)/2u);
    } else if(alignment_==Alignment::Right && area.width>measured.width) {
        x+=(int32_t)(area.width-measured.width);
    }
    int32_t y=absoluteY;
    if(area.height>measured.height) { y+=(int32_t)((area.height-measured.height)/2u); }
    (void)canvas.drawText({x,y},text_,theme().text,font_);
}

}
