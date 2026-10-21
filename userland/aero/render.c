#include "render.h"
#include <limits.h>

#include "font_atlas.h"

static int64_t max_i64(int64_t a,int64_t b) { return a>b ? a : b; }
static int64_t min_i64(int64_t a,int64_t b) { return a<b ? a : b; }

bool aero_canvas_init(struct aero_canvas *canvas,uint32_t *pixels,uint32_t width,uint32_t height,
                      uint32_t stride,int32_t origin_x,int32_t origin_y)
{
    if(!canvas || !pixels || !width || !height || width>AERO_RENDER_WIDTH_MAX ||
       height>AERO_RENDER_HEIGHT_MAX || stride<width) { return false; }
    *canvas=(struct aero_canvas){.pixels=pixels,.width=width,.height=height,.stride=stride,
        .origin_x=origin_x,.origin_y=origin_y};
    return true;
}

uint32_t aero_blend_pixel(uint32_t destination,uint32_t source)
{
    uint32_t alpha=source>>24;
    if(alpha==255u) { return source&0x00ffffffu; }
    if(!alpha) { return destination&0x00ffffffu; }
    uint32_t inverse=255u-alpha;
    uint32_t red=(((source>>16)&255u)*alpha+((destination>>16)&255u)*inverse+127u)/255u;
    uint32_t green=(((source>>8)&255u)*alpha+((destination>>8)&255u)*inverse+127u)/255u;
    uint32_t blue=((source&255u)*alpha+(destination&255u)*inverse+127u)/255u;
    return (red<<16)|(green<<8)|blue;
}

static uint32_t clamp_radius(uint32_t width,uint32_t height,uint32_t radius)
{
    if(radius>32767u) { radius=32767u; }
    uint32_t limit=width/2u;
    if(height/2u<limit) { limit=height/2u; }
    return radius<limit ? radius : limit;
}

bool aero_round_rect_contains(int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t radius,
                              int32_t px,int32_t py)
{
    int64_t right=(int64_t)x+width,bottom=(int64_t)y+height;
    if((int64_t)px<x || (int64_t)px>=right || (int64_t)py<y || (int64_t)py>=bottom) { return false; }
    radius=clamp_radius(width,height,radius);
    if(!radius) { return true; }
    int64_t r=(int64_t)radius*2;
    int64_t sample_x=(int64_t)px*2+1,sample_y=(int64_t)py*2+1;
    int64_t left=(int64_t)x*2,top=(int64_t)y*2;
    int64_t right2=right*2,bottom2=bottom*2;
    int64_t cx=sample_x<left+r ? left+r : sample_x>=right2-r ? right2-r : sample_x;
    int64_t cy=sample_y<top+r ? top+r : sample_y>=bottom2-r ? bottom2-r : sample_y;
    int64_t dx=sample_x-cx,dy=sample_y-cy;
    return dx*dx+dy*dy<=r*r;
}

static bool round_sample(int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t radius,
                         uint8_t corners,int64_t px4,int64_t py4)
{
    int64_t left=(int64_t)x*4,top=(int64_t)y*4;
    int64_t right=(int64_t)(x+(int64_t)width)*4,bottom=(int64_t)(y+(int64_t)height)*4;
    if(px4<left || px4>=right || py4<top || py4>=bottom) { return false; }
    radius=clamp_radius(width,height,radius);
    if(!radius) { return true; }
    int64_t r=(int64_t)radius*4;
    uint8_t corner=0;
    if(px4<left+r && py4<top+r) { corner=AERO_ROUND_TOP_LEFT; }
    else if(px4>=right-r && py4<top+r) { corner=AERO_ROUND_TOP_RIGHT; }
    else if(px4>=right-r && py4>=bottom-r) { corner=AERO_ROUND_BOTTOM_RIGHT; }
    else if(px4<left+r && py4>=bottom-r) { corner=AERO_ROUND_BOTTOM_LEFT; }
    if(corner && !(corners&corner)) { return true; }
    int64_t cx=px4<left+r ? left+r : px4>=right-r ? right-r : px4;
    int64_t cy=py4<top+r ? top+r : py4>=bottom-r ? bottom-r : py4;
    int64_t dx=px4-cx,dy=py4-cy;
    return dx*dx+dy*dy<=r*r;
}

static uint8_t round_coverage(int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t radius,
                              uint8_t corners,int32_t px,int32_t py)
{
    int64_t right=(int64_t)x+width,bottom=(int64_t)y+height;
    if((int64_t)px<x || (int64_t)px>=right || (int64_t)py<y || (int64_t)py>=bottom) { return 0; }
    radius=clamp_radius(width,height,radius);
    if(!radius || ((int64_t)px>=x+(int64_t)radius && (int64_t)px<right-radius) ||
       ((int64_t)py>=y+(int64_t)radius && (int64_t)py<bottom-radius)) { return 255; }
    unsigned int hits=0;
    for(unsigned int sy=1;sy<=3;sy+=2) {
        for(unsigned int sx=1;sx<=3;sx+=2) {
            if(round_sample(x,y,width,height,radius,corners,(int64_t)px*4+sx,(int64_t)py*4+sy)) { ++hits; }
        }
    }
    return hits ? (uint8_t)((hits*255u+2u)/4u) : 0u;
}

bool aero_canvas_push_clip(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                           uint32_t height,uint32_t radius,bool rounded)
{
    if(!canvas || canvas->clip_depth>=AERO_RENDER_CLIP_DEPTH_MAX || !width || !height) { return false; }
    canvas->clips[canvas->clip_depth++]=(struct aero_render_clip){x,y,width,height,
        (uint16_t)(radius>UINT16_MAX ? UINT16_MAX : radius),rounded};
    return true;
}

void aero_canvas_pop_clip(struct aero_canvas *canvas)
{
    if(canvas && canvas->clip_depth) { --canvas->clip_depth; }
}

static void canvas_bounds(const struct aero_canvas *canvas,int64_t *left,int64_t *top,
                          int64_t *right,int64_t *bottom)
{
    *left=canvas->origin_x; *top=canvas->origin_y;
    *right=(int64_t)canvas->origin_x+canvas->width;
    *bottom=(int64_t)canvas->origin_y+canvas->height;
    for(unsigned int i=0;i<canvas->clip_depth;++i) {
        const struct aero_render_clip *clip=&canvas->clips[i];
        *left=max_i64(*left,clip->x); *top=max_i64(*top,clip->y);
        *right=min_i64(*right,(int64_t)clip->x+clip->width);
        *bottom=min_i64(*bottom,(int64_t)clip->y+clip->height);
    }
}

static uint8_t clip_coverage(const struct aero_canvas *canvas,int32_t x,int32_t y)
{
    uint32_t coverage=255;
    for(unsigned int i=0;i<canvas->clip_depth;++i) {
        const struct aero_render_clip *clip=&canvas->clips[i];
        uint8_t current;
        if(clip->rounded) {
            current=round_coverage(clip->x,clip->y,clip->width,clip->height,clip->radius,
                AERO_ROUND_ALL_CORNERS,x,y);
        } else {
            int64_t dx=(int64_t)x-clip->x,dy=(int64_t)y-clip->y;
            current=dx>=0 && dy>=0 && (uint64_t)dx<clip->width && (uint64_t)dy<clip->height ? 255u : 0u;
        }
        coverage=(coverage*current+127u)/255u;
        if(!coverage) { return 0; }
    }
    return (uint8_t)coverage;
}

static void put_coverage(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t argb,uint8_t coverage)
{
    if(!canvas || !canvas->pixels || !coverage) { return; }
    int64_t dx=(int64_t)x-canvas->origin_x,dy=(int64_t)y-canvas->origin_y;
    if(dx<0 || dy<0 || (uint64_t)dx>=canvas->width || (uint64_t)dy>=canvas->height) { return; }
    uint8_t clipped=clip_coverage(canvas,x,y);
    uint32_t source_alpha=argb>>24;
    uint32_t alpha=(source_alpha*coverage*clipped+32512u)/65025u;
    if(!alpha) { return; }
    uint32_t source=(argb&0x00ffffffu)|(alpha<<24);
    uint64_t offset=(uint64_t)dy*canvas->stride+(uint64_t)dx;
    canvas->pixels[offset]=aero_blend_pixel(canvas->pixels[offset],source);
}

void aero_put_pixel(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t argb)
{
    put_coverage(canvas,x,y,argb,255u);
}

void aero_fill_rect(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,uint32_t height,
                    uint32_t argb)
{
    if(!canvas || !canvas->pixels || !width || !height) { return; }
    int64_t left,top,right,bottom;
    canvas_bounds(canvas,&left,&top,&right,&bottom);
    left=max_i64(left,x); top=max_i64(top,y);
    right=min_i64(right,(int64_t)x+width); bottom=min_i64(bottom,(int64_t)y+height);
    for(int64_t row=top;row<bottom;++row) {
        for(int64_t column=left;column<right;++column) {
            put_coverage(canvas,(int32_t)column,(int32_t)row,argb,255u);
        }
    }
}

void aero_fill_round_rect(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                          uint32_t height,uint32_t radius,uint32_t argb)
{
    aero_fill_round_rect_corners(canvas,x,y,width,height,radius,AERO_ROUND_ALL_CORNERS,argb);
}

void aero_fill_round_rect_corners(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                                  uint32_t height,uint32_t radius,uint8_t corners,uint32_t argb)
{
    if(!canvas || !canvas->pixels || !width || !height) { return; }
    int64_t left,top,right,bottom;
    canvas_bounds(canvas,&left,&top,&right,&bottom);
    left=max_i64(left,x); top=max_i64(top,y);
    right=min_i64(right,(int64_t)x+width); bottom=min_i64(bottom,(int64_t)y+height);
    for(int64_t row=top;row<bottom;++row) {
        for(int64_t column=left;column<right;++column) {
            uint8_t coverage=round_coverage(x,y,width,height,radius,corners,(int32_t)column,(int32_t)row);
            put_coverage(canvas,(int32_t)column,(int32_t)row,argb,coverage);
        }
    }
}

static uint32_t with_alpha(uint32_t argb,uint32_t factor)
{
    uint32_t alpha=((argb>>24)*factor+127u)/255u;
    return (argb&0x00ffffffu)|(alpha<<24);
}

void aero_draw_shadow(struct aero_canvas *canvas,int32_t x,int32_t y,uint32_t width,
                      uint32_t height,uint32_t radius,uint32_t argb)
{
    if(!canvas || !width || !height || width>UINT32_MAX-12u || height>UINT32_MAX-12u ||
       radius>UINT32_MAX-6u || (int64_t)x-6<INT32_MIN || (int64_t)y-6<INT32_MIN ||
       (int64_t)x+width+6>INT32_MAX || (int64_t)y+height+6>INT32_MAX) { return; }
    static const uint8_t expansion[3]={6,4,2};
    static const uint8_t opacity[3]={72,116,164};
    for(unsigned int layer=0;layer<3;++layer) {
        uint32_t pad=expansion[layer];
        int32_t offset=(int32_t)(pad/2u);
        uint32_t shadow_width=width+pad*2u,shadow_height=height+pad*2u;
        uint32_t shadow_radius=radius+pad;
        aero_fill_round_rect(canvas,x-(int32_t)pad,y-(int32_t)pad+offset,
            shadow_width,shadow_height,shadow_radius,with_alpha(argb,opacity[layer]));
    }
}

static const uint8_t *next_utf8(const uint8_t *text,uint32_t *codepoint)
{
    uint8_t first=*text++;
    if(first<0x80u) { *codepoint=first; return text; }
    unsigned int count=first>=0xc2u && first<=0xdfu ? 1u :
        first>=0xe0u && first<=0xefu ? 2u : first>=0xf0u && first<=0xf4u ? 3u : 0u;
    if(!count) { *codepoint=0xfffdu; return text; }
    uint32_t value=first&((1u<<(6u-count))-1u);
    for(unsigned int i=0;i<count;++i) {
        uint8_t next=text[i];
        if(!next || (next&0xc0u)!=0x80u || (i==0 && first==0xe0u && next<0xa0u) ||
           (i==0 && first==0xedu && next>=0xa0u) || (i==0 && first==0xf0u && next<0x90u) ||
           (i==0 && first==0xf4u && next>=0x90u)) { *codepoint=0xfffdu; return text; }
        value=(value<<6)|(next&0x3fu);
    }
    *codepoint=value; return text+count;
}

struct aero_glyph { const uint8_t *coverage,*advances; unsigned int index; };

static struct aero_glyph font_glyph(uint32_t codepoint,uint8_t weight)
{
    if(codepoint>=AERO_FONT_FIRST_CODEPOINT &&
       codepoint<AERO_FONT_FIRST_CODEPOINT+AERO_FONT_ASCII_COUNT) {
        if(weight==AERO_FONT_WEIGHT_SEMIBOLD) {
            return (struct aero_glyph){aero_inter_semibold_coverage_4bpp,aero_inter_semibold_advance,
                (unsigned int)(codepoint-AERO_FONT_FIRST_CODEPOINT)};
        }
        return (struct aero_glyph){aero_inter_regular_coverage_4bpp,aero_inter_regular_advance,
            (unsigned int)(codepoint-AERO_FONT_FIRST_CODEPOINT)};
    }
    unsigned int index=AERO_FONT_FALLBACK_REPLACEMENT_INDEX;
    if(codepoint>=AERO_FONT_FALLBACK_LATIN1_FIRST &&
       codepoint<AERO_FONT_FALLBACK_LATIN1_FIRST+AERO_FONT_FALLBACK_LATIN1_COUNT) {
        index=AERO_FONT_ASCII_COUNT+(unsigned int)(codepoint-AERO_FONT_FALLBACK_LATIN1_FIRST);
    }
    return (struct aero_glyph){aero_noto_fallback_coverage_4bpp,aero_noto_fallback_advance,index};
}

static uint8_t font_sample(const struct aero_glyph *glyph,int32_t x,int32_t y)
{
    if(x<0 || y<0 || x>=(int32_t)AERO_FONT_CELL_WIDTH || y>=(int32_t)AERO_FONT_CELL_HEIGHT) { return 0; }
    uint64_t pixel=(uint64_t)glyph->index*AERO_FONT_CELL_WIDTH*AERO_FONT_CELL_HEIGHT+
        (uint64_t)(unsigned int)y*AERO_FONT_CELL_WIDTH+(unsigned int)x;
    uint8_t packed=glyph->coverage[pixel/2u];
    uint8_t value=(pixel&1u) ? (packed&15u) : (packed>>4);
    return (uint8_t)(value*17u);
}

static uint8_t font_sample_scaled(const struct aero_glyph *glyph,int32_t x,int32_t y,uint8_t scale)
{
    if(scale<=1) { return font_sample(glyph,x,y); }
    int32_t fx=((2*x+1)*128)/(int32_t)scale-128;
    int32_t fy=((2*y+1)*128)/(int32_t)scale-128;
    int32_t x0=fx>=0 ? fx/256 : -((-fx+255)/256);
    int32_t y0=fy>=0 ? fy/256 : -((-fy+255)/256);
    uint32_t wx=(uint32_t)(fx-x0*256),wy=(uint32_t)(fy-y0*256);
    uint32_t a=font_sample(glyph,x0,y0),b=font_sample(glyph,x0+1,y0);
    uint32_t c=font_sample(glyph,x0,y0+1),d=font_sample(glyph,x0+1,y0+1);
    uint32_t top=(a*(256u-wx)+b*wx+128u)/256u;
    uint32_t bottom=(c*(256u-wx)+d*wx+128u)/256u;
    return (uint8_t)((top*(256u-wy)+bottom*wy+128u)/256u);
}

static int32_t glyph_advance(const struct aero_glyph *glyph,uint8_t scale)
{ return (int32_t)glyph->advances[glyph->index]*(scale ? scale : 1u); }

int32_t aero_text_width_weight(const char *utf8,uint8_t scale,uint8_t weight)
{
    if(!utf8) { return 0; }
    if(!scale) { scale=1; }
    if(scale>3) { scale=3; }
    int64_t width=0; const uint8_t *at=(const uint8_t *)utf8;
    while(*at) {
        uint32_t codepoint=0; at=next_utf8(at,&codepoint);
        struct aero_glyph glyph=font_glyph(codepoint,weight);
        width+=glyph_advance(&glyph,scale);
        if(width>INT32_MAX) { return INT32_MAX; }
    }
    return (int32_t)width;
}

int32_t aero_text_width(const char *utf8,uint8_t scale)
{ return aero_text_width_weight(utf8,scale,AERO_FONT_WEIGHT_REGULAR); }

int32_t aero_draw_text_weight(struct aero_canvas *canvas,int32_t x,int32_t y,const char *utf8,
                              uint32_t argb,uint8_t scale,uint8_t weight)
{
    if(!canvas || !utf8) { return x; }
    if(!scale) { scale=1; }
    if(scale>3) { scale=3; }
    int64_t clip_left,clip_top,clip_right,clip_bottom;
    canvas_bounds(canvas,&clip_left,&clip_top,&clip_right,&clip_bottom);
    int64_t cursor=x; const uint8_t *at=(const uint8_t *)utf8;
    while(*at) {
        uint32_t codepoint=0; at=next_utf8(at,&codepoint);
        struct aero_glyph glyph=font_glyph(codepoint,weight);
        int64_t glyph_width=(int64_t)AERO_FONT_CELL_WIDTH*scale;
        int64_t glyph_height=(int64_t)AERO_FONT_CELL_HEIGHT*scale;
        int64_t left=max_i64(cursor,clip_left),right=min_i64(cursor+glyph_width,clip_right);
        int64_t top=max_i64(y,clip_top),bottom=min_i64((int64_t)y+glyph_height,clip_bottom);
        for(int64_t target_y=top;target_y<bottom;++target_y) {
            uint32_t row=(uint32_t)(target_y-y);
            for(int64_t target_x=left;target_x<right;++target_x) {
                if(target_x<INT32_MIN || target_x>INT32_MAX || target_y<INT32_MIN || target_y>INT32_MAX) { continue; }
                uint32_t column=(uint32_t)(target_x-cursor);
                uint8_t coverage=font_sample_scaled(&glyph,(int32_t)column,(int32_t)row,scale);
                if(coverage) { put_coverage(canvas,(int32_t)target_x,(int32_t)target_y,argb,coverage); }
            }
        }
        cursor+=glyph_advance(&glyph,scale);
        if(cursor>INT32_MAX) { return INT32_MAX; }
    }
    return (int32_t)cursor;
}

int32_t aero_draw_text(struct aero_canvas *canvas,int32_t x,int32_t y,const char *utf8,
                       uint32_t argb,uint8_t scale)
{ return aero_draw_text_weight(canvas,x,y,utf8,argb,scale,AERO_FONT_WEIGHT_REGULAR); }
