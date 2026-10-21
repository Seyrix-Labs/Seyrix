#ifndef SEYRIX_AERO_UI_CANVAS_HPP
#define SEYRIX_AERO_UI_CANVAS_HPP
#include <stdint.h>
#include "font.hpp"
#include "types.hpp"
#include "render.h"

namespace Aero {

struct ImageView { const uint32_t *argb; uint32_t width,height,stride; };

class Canvas {
public:
    Canvas(uint32_t *pixels,uint32_t width,uint32_t height,uint32_t stride);
    bool isValid() const { return valid_; }
    uint32_t width() const { return native_.width; }
    uint32_t height() const { return native_.height; }
    bool pushClip(Rect bounds);
    bool pushRoundedClip(Rect bounds,uint32_t radius);
    void popClip();
    bool fillRect(Rect bounds,uint32_t argb);
    bool fillRoundedRect(Rect bounds,uint32_t radius,uint32_t argb);
    bool drawLine(Point from,Point to,uint32_t argb);
    bool drawText(Point at,const char *utf8,uint32_t argb,const Font &font);
    bool blit(Point at,const ImageView &image);
private:
    struct aero_canvas native_;
    bool valid_;
    bool validRect(Rect bounds) const;
    friend class Window;
};

}
#endif
