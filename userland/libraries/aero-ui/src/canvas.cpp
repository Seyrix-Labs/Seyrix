#include "aero/canvas.hpp"
#include <limits.h>

namespace Aero {

Canvas::Canvas(uint32_t *pixels,uint32_t width,uint32_t height,uint32_t stride)
    : native_{},valid_(false)
{
    valid_=aero_canvas_init(&native_,pixels,width,height,stride,0,0);
}

bool Canvas::validRect(Rect bounds) const
{
    if(!valid_ || bounds.x < -4096 || bounds.x > 4096 || bounds.y < -4096 || bounds.y > 4096 ||
       bounds.width>AERO_RENDER_WIDTH_MAX || bounds.height>AERO_RENDER_HEIGHT_MAX) { return false; }
    int64_t right=(int64_t)bounds.x+bounds.width,bottom=(int64_t)bounds.y+bounds.height;
    return right<=4096 && bottom<=4096;
}

bool Canvas::pushClip(Rect bounds)
{
    return validRect(bounds) && aero_canvas_push_clip(&native_,bounds.x,bounds.y,bounds.width,bounds.height,0,false);
}

bool Canvas::pushRoundedClip(Rect bounds,uint32_t radius)
{
    return validRect(bounds) && radius<=64u &&
        aero_canvas_push_clip(&native_,bounds.x,bounds.y,bounds.width,bounds.height,radius,true);
}

void Canvas::popClip() { if(valid_) { aero_canvas_pop_clip(&native_); } }

bool Canvas::fillRect(Rect bounds,uint32_t argb)
{
    if(!validRect(bounds)) { return false; }
    aero_fill_rect(&native_,bounds.x,bounds.y,bounds.width,bounds.height,argb);
    return true;
}

bool Canvas::fillRoundedRect(Rect bounds,uint32_t radius,uint32_t argb)
{
    if(!validRect(bounds) || radius>64u) { return false; }
    aero_fill_round_rect(&native_,bounds.x,bounds.y,bounds.width,bounds.height,radius,argb);
    return true;
}

bool Canvas::drawLine(Point from,Point to,uint32_t argb)
{
    if(!valid_ || from.x < -4096 || from.x > 4096 || from.y < -4096 || from.y > 4096 ||
       to.x < -4096 || to.x > 4096 || to.y < -4096 || to.y > 4096) { return false; }
    int64_t x=from.x,y=from.y,x2=to.x,y2=to.y;
    int64_t dx=x2>x ? x2-x : x-x2, sx=x<x2 ? 1 : -1;
    int64_t dy=y2>y ? y-y2 : y2-y, sy=y<y2 ? 1 : -1;
    int64_t error=dx+dy;
    for(unsigned int steps=0;steps<16384u;++steps) {
        aero_put_pixel(&native_,(int32_t)x,(int32_t)y,argb);
        if(x==x2 && y==y2) { return true; }
        int64_t twice=2*error;
        if(twice>=dy) { error+=dy; x+=sx; }
        if(twice<=dx) { error+=dx; y+=sy; }
    }
    return false;
}

bool Canvas::drawText(Point at,const char *utf8,uint32_t argb,const Font &font)
{
    if(!valid_ || !utf8 || !font.isValid() || at.x < -4096 || at.x > 4096 ||
       at.y < -4096 || at.y > 4096) { return false; }
    uint32_t length=0;
    while(length<1024u && utf8[length]) { ++length; }
    if(length==1024u) { return false; }
    uint8_t weight=font.weight()==FontWeight::Semibold ? AERO_FONT_WEIGHT_SEMIBOLD : AERO_FONT_WEIGHT_REGULAR;
    (void)aero_draw_text_weight(&native_,at.x,at.y,utf8,argb,font.scale(),weight);
    return true;
}

bool Canvas::blit(Point at,const ImageView &image)
{
    if(!valid_ || !image.argb || !image.width || !image.height ||
       image.width>AERO_RENDER_WIDTH_MAX || image.height>AERO_RENDER_HEIGHT_MAX ||
       image.stride<image.width || image.stride>AERO_RENDER_WIDTH_MAX ||
       at.x < -4096 || at.x > 4096 || at.y < -4096 || at.y > 4096 ||
       (int64_t)at.x+image.width>4096 || (int64_t)at.y+image.height>4096) { return false; }
    uint64_t pixels=(uint64_t)image.width*image.height;
    if(pixels>(uint64_t)AERO_RENDER_WIDTH_MAX*AERO_RENDER_HEIGHT_MAX) { return false; }
    for(uint32_t y=0;y<image.height;++y) {
        for(uint32_t x=0;x<image.width;++x) {
            uint64_t offset=(uint64_t)y*image.stride+x;
            aero_put_pixel(&native_,at.x+(int32_t)x,at.y+(int32_t)y,image.argb[offset]);
        }
    }
    return true;
}

}
