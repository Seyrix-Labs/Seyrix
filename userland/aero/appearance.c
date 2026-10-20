#include "appearance.h"

static const struct aero_palette light_palette={
    .desktop=0xffe8eef5u, .menu=0xeaf8fafcu, .window=0xfffdfefeu,
    .secondary=0xffedf1f5u, .text=0xff24313du, .muted=0xff667787u,
    .accent=0xff287bd1u, .border=0xffb8c4d0u, .dock=0xd9f8fafcu,
    .hover=0x353a8fe8u, .shadow=0x350b1d34u,
    .title_active=0xffeef5fbu, .title_inactive=0xfff1f3f6u
};

static const struct aero_palette dark_palette={
    .desktop=0xff151d27u, .menu=0xe9232c37u, .window=0xff252d38u,
    .secondary=0xff303a47u, .text=0xfff1f4f7u, .muted=0xffaab7c5u,
    .accent=0xff62a9f5u, .border=0xff4d5a69u, .dock=0xd9232c37u,
    .hover=0x405ba9f5u, .shadow=0x55000000u,
    .title_active=0xff2c3948u, .title_inactive=0xff29313bu
};

static const struct aero_metrics metrics_1x={
    1,24,52,38,10,24,4,16,2,9,7,10,4,3,9,6,10,16
};
static const struct aero_metrics metrics_2x={
    2,48,104,76,20,48,8,32,4,18,14,20,8,6,18,12,20,32
};

const struct aero_palette *aero_palette_for(uint8_t appearance)
{
    return appearance==AERO_APPEARANCE_DARK ? &dark_palette : &light_palette;
}

const struct aero_metrics *aero_metrics_for(uint8_t scale)
{
    return scale>=2 ? &metrics_2x : &metrics_1x;
}

uint8_t aero_scale_for_display(uint32_t width)
{
    return width>=1920u ? 2u : 1u;
}
