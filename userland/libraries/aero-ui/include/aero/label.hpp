#ifndef SEYRIX_AERO_UI_LABEL_HPP
#define SEYRIX_AERO_UI_LABEL_HPP
#include "widget.hpp"

namespace Aero {

enum class Alignment : uint8_t { Left, Center, Right };

class Label : public Widget {
public:
    explicit Label(const char *text="",Font font=Font::System());
    bool setText(const char *text);
    const char *text() const { return text_; }
    bool setFont(Font font);
    bool setAlignment(Alignment alignment);
    Size preferredSize() const override;
protected:
    void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY) override;
private:
    char text_[128];
    Font font_;
    Alignment alignment_;
};

}
#endif
