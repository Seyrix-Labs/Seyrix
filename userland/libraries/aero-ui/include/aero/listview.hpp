#ifndef SEYRIX_AERO_UI_LISTVIEW_HPP
#define SEYRIX_AERO_UI_LISTVIEW_HPP
#include "widget.hpp"

namespace Aero {

class ListView : public Widget {
public:
    static constexpr uint16_t ItemLimit=128;
    static constexpr uint8_t ItemTextLimit=63;
    static constexpr uint16_t RowHeight=26;
    ListView();
    void clear();
    bool addItem(const char *text);
    uint16_t itemCount() const { return count_; }
    int16_t selectedIndex() const { return selected_; }
    bool setSelected(int16_t index);
    uint32_t scrollOffset() const { return scroll_offset_; }
    void scrollTo(uint32_t offset);
    Size preferredSize() const override { return {240u,180u}; }
    Size minimumSize() const override { return {96u,72u}; }
protected:
    void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY) override;
    bool pointerEvent(const PointerEvent &event) override;
    bool keyEvent(const KeyEvent &event) override;
    void onBoundsChanged() override;
private:
    char items_[ItemLimit][ItemTextLimit+1u];
    uint16_t count_;
    int16_t selected_,hovered_;
    uint32_t scroll_offset_;
    bool dragging_scrollbar_;
    int32_t drag_start_y_;
    uint32_t drag_start_offset_;
    uint32_t contentHeight() const;
    uint32_t maximumOffset() const;
    uint32_t trackHeight() const;
    uint32_t thumbHeight() const;
    uint32_t thumbTop() const;
    void ensureSelectedVisible();
    void invalidateRow(int16_t index);
};

}
#endif
