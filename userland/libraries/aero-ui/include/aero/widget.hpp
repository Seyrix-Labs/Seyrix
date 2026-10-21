#ifndef SEYRIX_AERO_UI_WIDGET_HPP
#define SEYRIX_AERO_UI_WIDGET_HPP
#include "canvas.hpp"
#include "theme.hpp"

namespace Aero {

class Application;
class Container;
class Window;

enum class PointerType : uint8_t { Move, Press, Release, Scroll };
struct PointerEvent { PointerType type; int32_t x,y; uint32_t buttons,button; int32_t wheel; bool inside; };
struct KeyEvent { uint32_t usage; bool pressed,shift; };

class Widget {
public:
    Widget();
    virtual ~Widget();
    bool setBounds(int32_t x,int32_t y,uint32_t width,uint32_t height);
    Rect bounds() const { return {x_,y_,width_,height_}; }
    bool setVisible(bool visible);
    bool isVisible() const { return visible_; }
    bool setEnabled(bool enabled);
    bool isEnabled() const { return enabled_; }
    bool isFocused() const { return focused_; }
    bool isFocusable() const { return focusable_; }
    bool setStretch(uint8_t weight);
    uint8_t stretch() const { return stretch_; }
    Container *parent() const { return parent_; }
    virtual Size preferredSize() const;
    virtual Size minimumSize() const;
    Point absolutePosition() const;
    virtual uint8_t childCount() const { return 0; }
    virtual Widget *childAt(uint8_t) const { return nullptr; }
    void invalidate();
    void requestFocus();

protected:
    void invalidate(Rect localRectangle);
    virtual void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY);
    virtual bool pointerEvent(const PointerEvent &event);
    virtual bool keyEvent(const KeyEvent &event);
    virtual void onBoundsChanged();
    bool focusable() const { return focusable_; }
    void setFocusable(bool focusable) { focusable_=focusable; }
    const Theme &theme() const;

private:
    Application *application_;
    Window *window_;
    Container *parent_;
    int32_t x_,y_;
    uint32_t width_,height_;
    uint8_t stretch_;
    bool visible_,enabled_,focused_,focusable_;
    void paintTree(Canvas &canvas,int32_t absoluteX,int32_t absoluteY);
    bool contains(int32_t absoluteX,int32_t absoluteY) const;
    virtual Widget *hitTest(int32_t absoluteX,int32_t absoluteY,Rect clip);
    void attach(Application *application,Window *window,Container *parent);
    virtual void setTreeWindow(Window *window);
    friend class Application;
    friend class Container;
    friend class Window;
};

}
#endif
