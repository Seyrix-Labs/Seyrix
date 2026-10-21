#ifndef SEYRIX_AERO_UI_TEXTFIELD_HPP
#define SEYRIX_AERO_UI_TEXTFIELD_HPP
#include "widget.hpp"

namespace Aero {

class TextField : public Widget {
public:
    static constexpr uint8_t Capacity=64;
    explicit TextField(uint8_t capacity=Capacity);
    bool setText(const char *text);
    const char *text() const { return text_; }
    uint8_t length() const { return length_; }
    uint8_t cursor() const { return cursor_; }
    uint8_t selectionStart() const { return cursor_<anchor_ ? cursor_ : anchor_; }
    uint8_t selectionEnd() const { return cursor_>anchor_ ? cursor_ : anchor_; }
    uint32_t horizontalOffset() const { return scroll_x_; }
    uint8_t capacity() const { return capacity_; }
    void clear();
    Size preferredSize() const override;
    Size minimumSize() const override;
protected:
    void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY) override;
    bool pointerEvent(const PointerEvent &event) override;
    bool keyEvent(const KeyEvent &event) override;
    void onBoundsChanged() override;
private:
    char text_[Capacity+1u];
    uint8_t capacity_,length_,cursor_,anchor_;
    uint32_t scroll_x_;
    bool dragging_selection_;
    uint32_t prefixWidth(uint8_t length) const;
    void ensureCaretVisible();
    void moveCursor(uint8_t position,bool extend);
    void deleteSelection();
    void insert(char character);
    void eraseBeforeCursor();
    void eraseAtCursor();
};

}
#endif
