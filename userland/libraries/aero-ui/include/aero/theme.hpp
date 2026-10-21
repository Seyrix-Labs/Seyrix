#ifndef SEYRIX_AERO_UI_THEME_HPP
#define SEYRIX_AERO_UI_THEME_HPP
#include <stdint.h>

namespace Aero {

enum class Appearance : uint8_t { Light=0, Dark=1 };

struct Theme {
    Appearance appearance;
    uint32_t desktop, menu, window, secondary, text, muted, accent, border, hover, disabled;
    static Theme Light();
    static Theme Dark();
};

}
#endif
