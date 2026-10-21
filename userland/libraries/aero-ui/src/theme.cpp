#include "aero/theme.hpp"

namespace Aero {

Theme Theme::Light()
{
    return {Appearance::Light,0xffe8eef5u,0xeaf8fafcu,0xfffdfefeu,0xffedf1f5u,
        0xff24313du,0xff667787u,0xff287bd1u,0xffb8c4d0u,0x353a8fe8u,0xffd5dce3u};
}

Theme Theme::Dark()
{
    return {Appearance::Dark,0xff151d27u,0xe9232c37u,0xff252d38u,0xff303a47u,
        0xfff1f4f7u,0xffaab7c5u,0xff62a9f5u,0xff4d5a69u,0x405ba9f5u,0xff394552u};
}

}
