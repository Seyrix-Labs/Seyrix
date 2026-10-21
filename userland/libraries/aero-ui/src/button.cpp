#include "aero/button.hpp"

namespace Aero {

Button::Button(const char *label) : label_{},click_(nullptr),context_(nullptr),hovered_(false),pressed_(false)
{ setFocusable(true); (void)setLabel(label); }

bool Button::setLabel(const char *label)
{
    if(!label) { return false; }
    uint32_t length=0;
    while(length<sizeof(label_)-1u && label[length]) { label_[length]=label[length]; ++length; }
    label_[length]=0; bool complete=label[length]==0; invalidate(); return complete;
}

void Button::setOnClick(ClickHandler handler,void *context)
{ click_=handler; context_=context; }

Size Button::preferredSize() const
{
    Size text=Font::System(14,FontWeight::Semibold).measure(label_);
    return {text.width+20u,32u};
}

void Button::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    Rect area=bounds(); Rect shape={absoluteX,absoluteY,area.width,area.height};
    const Theme &colors=theme();
    uint32_t fill=!isEnabled() ? colors.disabled : pressed_ ? colors.accent :
        hovered_ ? colors.hover : colors.secondary;
    (void)canvas.fillRoundedRect(shape,6u,isFocused() ? colors.accent : colors.border);
    if(shape.width>2u && shape.height>2u) {
        (void)canvas.fillRoundedRect({shape.x+1,shape.y+1,shape.width-2u,shape.height-2u},5u,fill);
    }
    Size measured=Font::System(14,FontWeight::Semibold).measure(label_);
    int32_t x=absoluteX+(int32_t)(area.width>measured.width ? (area.width-measured.width)/2u : 4u);
    int32_t y=absoluteY+(int32_t)(area.height>measured.height ? (area.height-measured.height)/2u : 0u);
    uint32_t foreground=!isEnabled() ? colors.muted : pressed_ ? 0xfff9fbfdu : colors.text;
    (void)canvas.drawText({x,y},label_,foreground,Font::System(14,FontWeight::Semibold));
}

bool Button::pointerEvent(const PointerEvent &event)
{
    if(event.type==PointerType::Move) {
        if(hovered_!=event.inside) { hovered_=event.inside; invalidate(); }
        if(pressed_ && !isEnabled()) { pressed_=false; invalidate(); }
        return true;
    }
    if(event.type==PointerType::Press) {
        if(!isEnabled()) { return true; }
        pressed_=event.inside; hovered_=event.inside; invalidate(); return true;
    }
    if(event.type==PointerType::Release) {
        bool activate=pressed_ && event.inside && isEnabled();
        pressed_=false; hovered_=event.inside; invalidate();
        if(activate && click_) { click_(context_); }
        return true;
    }
    return false;
}

bool Button::keyEvent(const KeyEvent &event)
{
    if(!event.pressed || !isEnabled() || (event.usage!=40u && event.usage!=44u)) { return false; }
    if(click_) { click_(context_); }
    return true;
}

}
