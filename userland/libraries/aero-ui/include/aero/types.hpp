#ifndef SEYRIX_AERO_UI_TYPES_HPP
#define SEYRIX_AERO_UI_TYPES_HPP
#include <stdint.h>

namespace Aero {

struct Size { uint32_t width, height; };
struct Point { int32_t x, y; };
struct Rect { int32_t x, y; uint32_t width, height; };

}
#endif
