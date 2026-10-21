#ifndef SEYRIX_AERO_CORE_H
#define SEYRIX_AERO_CORE_H
#include <stdbool.h>
#include <stdint.h>
#include "protocol.h"
#include "appearance.h"

#define AERO_APP_COUNT 3u
#define AERO_TILE_WIDTH 256u
#define AERO_TILE_HEIGHT 128u
#define AERO_COMPOSE_WIDTH_MAX 768u
#define AERO_COMPOSE_HEIGHT_MAX 512u
#define AERO_DISPLAY_WIDTH_MAX 4096u
#define AERO_DISPLAY_HEIGHT_MAX 2160u
#define AERO_FRAME_X 4u
#define AERO_FRAME_TOP 16u
#define AERO_FRAME_BOTTOM 2u
#define AERO_FRAME_WIDTH (AERO_FRAME_X*2u)
#define AERO_FRAME_HEIGHT (AERO_FRAME_TOP+AERO_FRAME_BOTTOM)
#define AERO_WINDOW_WIDTH_MAX (AERO_CLIENT_WIDTH_MAX+AERO_FRAME_WIDTH)
#define AERO_WINDOW_HEIGHT_MAX (AERO_CLIENT_HEIGHT_MAX+AERO_FRAME_HEIGHT)
#define AERO_CLIENT_PIXELS_MAX (AERO_CLIENT_WIDTH_MAX*AERO_CLIENT_HEIGHT_MAX)
#define AERO_FRAME_COVERAGE_WORDS ((AERO_CLIENT_PIXELS_MAX+63u)/64u)
#define AERO_TITLE_VISIBLE_MIN 32u
#define AERO_RESIZE_EDGE 5u
#define AERO_CONTROL_SIZE 10u
#define AERO_CONTROL_GAP 4u
#define AERO_WINDOW_TITLE_CAPACITY 64u

#define AERO_RESIZE_LEFT 1u
#define AERO_RESIZE_RIGHT 2u
#define AERO_RESIZE_TOP 4u
#define AERO_RESIZE_BOTTOM 8u

enum aero_pointer_mode { AERO_POINTER_IDLE=0, AERO_POINTER_MOVE=1, AERO_POINTER_RESIZE=2 };
enum aero_pointer_action { AERO_ACTION_NONE=0, AERO_ACTION_CLOSE=1, AERO_ACTION_MINIMIZE=2, AERO_ACTION_FULLSCREEN=3 };

struct aero_rect { int32_t x, y; uint32_t width, height; };

struct aero_window {
    uint32_t id;
    uint16_t width, height;
    uint16_t pixel_width, pixel_height;
    int32_t x, y;
    int32_t saved_x, saved_y;
    uint16_t saved_width, saved_height;
    uint16_t resize_width, resize_height;
    uint16_t resize_saved_width, resize_saved_height;
    uint32_t resize_serial, frame_generation;
    uint32_t frame_covered_pixels;
    int32_t resize_saved_x, resize_saved_y;
    bool created, ready, minimized, fullscreen, resize_pending, resize_ack_received;
    char title[AERO_WINDOW_TITLE_CAPACITY];
    uint32_t pixels[AERO_CLIENT_PIXELS_MAX];
    uint64_t frame_coverage[AERO_FRAME_COVERAGE_WORDS];
};

struct aero_state {
    uint32_t display_width, display_height;
    uint16_t work_top, work_bottom;
    uint8_t appearance, ui_scale;
    struct aero_window windows[AERO_APP_COUNT];
    uint8_t stacking[AERO_APP_COUNT];
    int8_t focused, pointer_slot, last_minimized;
    uint8_t pointer_mode, resize_edges;
    uint32_t pointer_buttons;
    int32_t pointer_x, pointer_y;
    int32_t grab_x, grab_y;
    int32_t gesture_x, gesture_y;
    int32_t gesture_window_x, gesture_window_y;
    int32_t grab_offset_x, grab_offset_y;
    uint16_t gesture_width, gesture_height;
    bool pointer_visible, left_down, resize_changed;
};

bool aero_state_init(struct aero_state *state,uint32_t width,uint32_t height);
bool aero_set_work_area(struct aero_state *state,uint16_t top,uint16_t bottom);
bool aero_set_appearance(struct aero_state *state,uint8_t appearance);
bool aero_create_window(struct aero_state *state,unsigned int slot,uint32_t id,uint16_t width,uint16_t height);
bool aero_set_window_title(struct aero_state *state,unsigned int slot,const char *title,uint16_t length);
void aero_remove_window(struct aero_state *state,unsigned int slot);
bool aero_apply_pixel_message(struct aero_state *state,unsigned int slot,const struct ipc_message *message);
bool aero_initial_frame_complete(const struct aero_state *state,unsigned int slot);
bool aero_focus_window(struct aero_state *state,unsigned int slot);
int aero_next_focus(const struct aero_state *state);
int aero_hit_test(const struct aero_state *state,int32_t x,int32_t y);
bool aero_window_bounds(const struct aero_state *state,unsigned int slot,struct aero_rect *bounds);
bool aero_window_damage_bounds(const struct aero_state *state,unsigned int slot,struct aero_rect *bounds);
bool aero_rect_union(const struct aero_rect *left,const struct aero_rect *right,struct aero_rect *result);
bool aero_minimize_window(struct aero_state *state,unsigned int slot);
int aero_restore_minimized(struct aero_state *state);
bool aero_restore_window(struct aero_state *state,unsigned int slot);
bool aero_toggle_fullscreen(struct aero_state *state,unsigned int slot);
int aero_pointer_press(struct aero_state *state,int32_t x,int32_t y);
bool aero_pointer_move(struct aero_state *state,int32_t x,int32_t y,uint32_t buttons);
int aero_pointer_release(struct aero_state *state,int32_t x,int32_t y,uint32_t buttons);
bool aero_begin_resize_request(struct aero_state *state,unsigned int slot,uint32_t serial,struct aero_resize *request);
bool aero_cancel_resize_request(struct aero_state *state,unsigned int slot,uint32_t serial);
bool aero_apply_resize_ack(struct aero_state *state,unsigned int slot,const struct ipc_message *message);
bool aero_apply_resize_ack_frame(struct aero_state *state,unsigned int slot,const struct ipc_message *message);
bool aero_apply_resize_frame_pixels(struct aero_state *state,unsigned int slot,const struct ipc_message *message,
                                    uint32_t *pixels);
enum aero_resize_frame_result { AERO_RESIZE_FRAME_INVALID=0, AERO_RESIZE_FRAME_COMMITTED=1,
                                AERO_RESIZE_FRAME_DUPLICATE=2 };
enum aero_resize_frame_result aero_commit_resize_frame(struct aero_state *state,unsigned int slot,
                                                        const struct ipc_message *message,
                                                        const uint32_t *pixels);
void aero_compose_tile(const struct aero_state *state,int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels);
void aero_compose_base_tile(const struct aero_state *state,int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels);
void aero_compose_cursor_tile(const struct aero_state *state,int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels);

#endif
