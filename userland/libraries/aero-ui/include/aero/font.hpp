#ifndef SEYRIX_AERO_UI_FONT_HPP
#define SEYRIX_AERO_UI_FONT_HPP
#include "types.hpp"

namespace Aero {

enum class FontWeight : uint8_t { Regular=0, Semibold=1 };

class Font {
public:
    Font();
    static Font System(uint8_t pixelSize=14,FontWeight weight=FontWeight::Regular);
    uint8_t pixelSize() const { return (uint8_t)(14u*scale_); }
    uint8_t scale() const { return scale_; }
    FontWeight weight() const { return weight_; }
    bool isValid() const { return valid_; }
    Size measure(const char *utf8) const;
private:
    Font(uint8_t scale,FontWeight weight,bool valid);
    uint8_t scale_;
    FontWeight weight_;
    bool valid_;
};

}
#endif
