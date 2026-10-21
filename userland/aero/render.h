#ifndef SEYRIX_AERO_RENDER_H
#define SEYRIX_AERO_RENDER_H
#include <stdbool.h>
#include <stdint.h>

#define AERO_RENDER_WIDTH_MAX 768u
#define AERO_RENDER_HEIGHT_MAX 512u
#define AERO_RENDER_CLIP_DEPTH_MAX 16u
#define AERO_FONT_CELL_WIDTH 16u
#define AERO_FONT_CELL_HEIGHT 20u
#define AERO_FONT_FIRST_CODEPOINT 32u
#define AERO_FONT_ASCII_COUNT 95u
#define AERO_FONT_FALLBACK_LATIN1_FIRST 160u
#define AERO_FONT_FALLBACK_LATIN1_COUNT 96u
#define AERO_FONT_FALLBACK_REPLACEMENT_INDEX 191u
#define AERO_FONT_FALLBACK_GLYPH_COUNT 192u
#define AERO_FONT_WEIGHT_REGULAR 0u
#define AERO_FONT_WEIGHT_SEMIBOLD 1u

#define AERO_ROUND_TOP_LEFT 0x01u
#define AERO_ROUND_TOP_RIGHT 0x02u
#define AERO_ROUND_BOTTOM_RIGHT 0x04u
#define AERO_ROUND_BOTTOM_LEFT 0x08u
#define AERO_ROUND_ALL_CORNERS 0x0fu

struct aero_render_clip {
    int32_t x,y;
    uint32_t width,height;
    uint16_t radius;
    bool rounded;
};

struct aero_canvas {
    uint32_t *pixels;
    uint32_t width,height,stride;
    int32_t origin_x,origin_y;
    struct aero_render_clip clips[AERO_RENDER_CLIP_DEPTH_MAX];
    uint8_t clip_depth;
};

#ifdef __cplusplus
extern "C" {
#endif
bool aero_canvas_init(struct aero_canvas *canvas,uint32_t *pixels,uint32_t width,uint32_t height,
                     uint32_t stride,int32_t origin_x,int32_t origin_y);
uint32_t aero_blend_pixel(uint32_t destination,uint32_t source);
bool aero_round_rect_contains(int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t radius,
                              int32_t px,int32_t py);
bool aero_canvas_push_clip(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                           uint32_t height,uint32_t radius,bool rounded);
void aero_canvas_pop_clip(struct aero_canvas *canvas);
void aero_put_pixel(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t argb);
void aero_fill_rect(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,uint32_t height,
                    uint32_t argb);
void aero_fill_round_rect(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                          uint32_t height,uint32_t radius,uint32_t argb);
void aero_fill_round_rect_corners(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                                  uint32_t height,uint32_t radius,uint8_t corners,uint32_t argb);
void aero_draw_shadow(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                      uint32_t height,uint32_t radius,uint32_t argb);
int32_t aero_text_width(const char *utf8,uint8_t scale);
int32_t aero_draw_text(struct aero_canvas *canvas,int32_t x,int32_t y,const char *utf8,
                       uint32_t argb,uint8_t scale);
int32_t aero_text_width_weight(const char *utf8,uint8_t scale,uint8_t weight);
int32_t aero_draw_text_weight(struct aero_canvas *canvas,int32_t x,int32_t y,const char *utf8,
                              uint32_t argb,uint8_t scale,uint8_t weight);
#ifdef __cplusplus
}
#endif

#endif
