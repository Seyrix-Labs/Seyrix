#include "aero/font.hpp"
#include "render.h"

namespace Aero {

Font::Font() : scale_(1),weight_(FontWeight::Regular),valid_(true) {}

Font::Font(uint8_t scale,FontWeight weight,bool valid)
    : scale_(scale),weight_(weight),valid_(valid) {}

Font Font::System(uint8_t pixelSize,FontWeight weight)
{
    if(weight!=FontWeight::Regular && weight!=FontWeight::Semibold) {
        return Font(1,FontWeight::Regular,false);
    }
    if(pixelSize==14) { return Font(1,weight,true); }
    if(pixelSize==28) { return Font(2,weight,true); }
    if(pixelSize==42) { return Font(3,weight,true); }
    return Font(1,weight,false);
}

Size Font::measure(const char *utf8) const
{
    if(!valid_ || !utf8) { return {0,0}; }
    uint32_t length=0;
    while(length<1024u && utf8[length]) { ++length; }
    if(length==1024u) { return {640u,(uint32_t)AERO_FONT_CELL_HEIGHT*scale_}; }
    uint8_t weight=weight_==FontWeight::Semibold ? AERO_FONT_WEIGHT_SEMIBOLD : AERO_FONT_WEIGHT_REGULAR;
    int32_t measured=aero_text_width_weight(utf8,scale_,weight);
    uint32_t width=measured<0 ? 0u : (uint32_t)measured;
    if(width>640u) { width=640u; }
    return {width,(uint32_t)AERO_FONT_CELL_HEIGHT*scale_};
}

}
