#ifndef SEYRIX_AERO_UI_CONTAINER_HPP
#define SEYRIX_AERO_UI_CONTAINER_HPP
#include "widget.hpp"

namespace Aero {

class Container : public Widget {
public:
    static constexpr uint8_t ChildLimit=16;
    Container();
    ~Container() override;
    bool addChild(Widget *child);
    /* Removes and destroys an owned child subtree. Destruction is deferred
     * until the current input callback returns when called during dispatch. */
    virtual bool removeChild(Widget *child);
    void childChanged();
    uint8_t childCount() const override { return child_count_; }
    Widget *childAt(uint8_t index) const override;
    virtual Point childOffset() const { return {0,0}; }
protected:
    void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY) override;
private:
    Widget *children_[ChildLimit];
    uint8_t child_count_;
    Widget *hitTest(int32_t absoluteX,int32_t absoluteY,Rect clip) override;
    void setTreeWindow(Window *window) override;
    friend class Application;
    friend class Window;
};

}
#endif
