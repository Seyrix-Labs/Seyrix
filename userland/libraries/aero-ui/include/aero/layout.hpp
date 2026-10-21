#ifndef SEYRIX_AERO_UI_LAYOUT_HPP
#define SEYRIX_AERO_UI_LAYOUT_HPP
#include "container.hpp"

namespace Aero {

enum class Direction : uint8_t { Vertical, Horizontal };

class Layout : public Container {
public:
    explicit Layout(Direction direction=Direction::Vertical,uint16_t padding=8,uint16_t spacing=6);
    bool setDirection(Direction direction);
    bool setPadding(uint16_t padding);
    bool setSpacing(uint16_t spacing);
    bool setMinimumSize(uint16_t width,uint16_t height);
    bool add(Widget *child,uint16_t minimumMain=0);
    void arrange();
    Size preferredSize() const override;
    Size minimumSize() const override;
protected:
    void onBoundsChanged() override;
private:
    Direction direction_;
    uint16_t padding_,spacing_,minimum_width_,minimum_height_;
    uint16_t minimum_main_[ChildLimit];
};

}
#endif
