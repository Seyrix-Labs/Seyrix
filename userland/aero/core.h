#ifndef SEYRIX_AERO_CORE_H
#define SEYRIX_AERO_CORE_H
#include <stdbool.h>
#include <stdint.h>
#include "protocol.h"

#define AERO_APP_COUNT 2u
#define AERO_TILE_WIDTH 128u
#define AERO_TILE_HEIGHT 64u
#define AERO_DISPLAY_WIDTH_MAX 4096u
#define AERO_DISPLAY_HEIGHT_MAX 2160u
#define AERO_FRAME_X 4u
#define AERO_FRAME_TOP 14u
#define AERO_FRAME_BOTTOM 2u
#define AERO_FRAME_WIDTH (AERO_FRAME_X*2u)
#define AERO_FRAME_HEIGHT (AERO_FRAME_TOP+AERO_FRAME_BOTTOM)
#define AERO_WINDOW_WIDTH_MAX (AERO_CLIENT_WIDTH_MAX+AERO_FRAME_WIDTH)
#define AERO_WINDOW_HEIGHT_MAX (AERO_CLIENT_HEIGHT_MAX+AERO_FRAME_HEIGHT)
#define AERO_CLIENT_PIXELS_MAX (AERO_CLIENT_WIDTH_MAX*AERO_CLIENT_HEIGHT_MAX)

struct aero_window {
    uint32_t id;
    uint16_t width, height;
    int32_t x, y;
    bool created, ready;
    uint32_t pixels[AERO_CLIENT_PIXELS_MAX];
};

struct aero_state {
    uint32_t display_width, display_height;
    struct aero_window windows[AERO_APP_COUNT];
    uint8_t stacking[AERO_APP_COUNT];
    int8_t focused;
    int32_t pointer_x, pointer_y;
    bool pointer_visible;
};

bool aero_state_init(struct aero_state *state,uint32_t width,uint32_t height);
bool aero_create_window(struct aero_state *state,unsigned int slot,uint32_t id,uint16_t width,uint16_t height);
void aero_remove_window(struct aero_state *state,unsigned int slot);
bool aero_apply_pixel_message(struct aero_state *state,unsigned int slot,const struct ipc_message *message);
bool aero_focus_window(struct aero_state *state,unsigned int slot);
int aero_hit_test(const struct aero_state *state,int32_t x,int32_t y);
void aero_compose_tile(const struct aero_state *state,int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels);

#endif
