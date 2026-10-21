#ifndef SEYRIX_AERO_UI_SCROLLVIEW_HPP
#define SEYRIX_AERO_UI_SCROLLVIEW_HPP
#include "container.hpp"

namespace Aero {

class ScrollView : public Container {
public:
    ScrollView();
    bool setContent(Widget *widget);
    bool removeChild(Widget *widget) override;
    uint32_t scrollOffset() const { return scroll_offset_; }
    uint32_t contentHeight() const;
    bool setContentHeight(uint32_t height);
    void scrollTo(uint32_t offset);
    void scrollBy(int32_t amount);
    Point childOffset() const override;
    Size minimumSize() const override { return {64u,48u}; }
protected:
    void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY) override;
    bool pointerEvent(const PointerEvent &event) override;
    void onBoundsChanged() override;
private:
    uint32_t explicit_content_height_,scroll_offset_;
    Widget *content_root_;
    bool dragging_scrollbar_;
    int32_t drag_start_y_;
    uint32_t drag_start_offset_;
    uint32_t maximumOffset() const;
    uint32_t thumbHeight(uint32_t trackHeight) const;
    uint32_t thumbTop(uint32_t trackHeight) const;
};

}
#endif
