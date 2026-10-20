#ifndef SEYRIX_AERO_APPEARANCE_H
#define SEYRIX_AERO_APPEARANCE_H
#include <stdint.h>

enum aero_appearance_id {
    AERO_APPEARANCE_LIGHT = 0,
    AERO_APPEARANCE_DARK = 1
};

/* Colors use straight-alpha 0xAARRGGBB. Surfaces are opaque unless a panel
 * explicitly uses a lower alpha value. */
struct aero_palette {
    uint32_t desktop, menu, window, secondary, text, muted, accent, border;
    uint32_t dock, hover, shadow, title_active, title_inactive;
};

/* One compact, deterministic set of design dimensions. All values scale by
 * the selected 1x or 2x display scale. */
struct aero_metrics {
    uint8_t scale;
    uint16_t menu_height, dock_height, dock_icon, dock_gap, menu_item_height;
    uint16_t window_frame_x, window_title_height, window_frame_bottom;
    uint16_t window_radius, shadow_extent, control_size, control_gap, control_top, control_step;
    uint16_t spacing_small, spacing_medium, spacing_large;
};

const struct aero_palette *aero_palette_for(uint8_t appearance);
const struct aero_metrics *aero_metrics_for(uint8_t scale);
uint8_t aero_scale_for_display(uint32_t width);

#endif
