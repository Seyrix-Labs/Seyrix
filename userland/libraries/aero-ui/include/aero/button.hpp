#ifndef SEYRIX_AERO_UI_BUTTON_HPP
#define SEYRIX_AERO_UI_BUTTON_HPP
#include "widget.hpp"

namespace Aero {

using ClickHandler=void (*)(void *context);

class Button : public Widget {
public:
    explicit Button(const char *label="Button");
    bool setLabel(const char *label);
    const char *label() const { return label_; }
    void setOnClick(ClickHandler handler,void *context=nullptr);
    bool isHovered() const { return hovered_; }
    bool isPressed() const { return pressed_; }
    Size preferredSize() const override;
protected:
    void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY) override;
    bool pointerEvent(const PointerEvent &event) override;
    bool keyEvent(const KeyEvent &event) override;
private:
    char label_[64];
    ClickHandler click_;
    void *context_;
    bool hovered_,pressed_;
};

}
#endif
