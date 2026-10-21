#ifndef SEYRIX_AERO_ICONS_H
#define SEYRIX_AERO_ICONS_H
#include <stdint.h>
#include "render.h"

#define AERO_ICON_SOURCE_WIDTH 24u
#define AERO_ICON_SOURCE_HEIGHT 24u
#define AERO_ICON_COUNT 4u

enum aero_icon_id {
    AERO_ICON_LAUNCHER=0, AERO_ICON_APP_ONE=1, AERO_ICON_APP_TWO=2, AERO_ICON_APP_UI_DEMO=3
};

/* Immutable, trusted 24x24 straight-alpha 0xAARRGGBB pixels. */
struct aero_icon {
    uint8_t width,height;
    const uint32_t *argb;
};

const struct aero_icon *aero_icon_get(enum aero_icon_id id);
void aero_draw_icon(struct aero_canvas *canvas,const struct aero_icon *icon,int32_t x,int32_t y,
                    uint32_t width,uint32_t height);

#endif
