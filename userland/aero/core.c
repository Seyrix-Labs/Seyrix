#include "core.h"
#include <limits.h>

#define AERO_BACKGROUND 0x00151d29u
#define AERO_FRAME_ACTIVE 0x0059a9eau
#define AERO_FRAME_INACTIVE 0x0052606cu
#define AERO_CLIENT_EMPTY 0x00212933u
#define AERO_TITLE_ACTIVE 0x002e78b9u
#define AERO_TITLE_INACTIVE 0x003b4853u

static uint32_t outer_width(const struct aero_window *window) { return (uint32_t)window->width+AERO_FRAME_WIDTH; }
static uint32_t outer_height(const struct aero_window *window) { return (uint32_t)window->height+AERO_FRAME_HEIGHT; }

bool aero_state_init(struct aero_state *state,uint32_t width,uint32_t height)
{
    if(!state || width<64 || height<48 || width>AERO_DISPLAY_WIDTH_MAX || height>AERO_DISPLAY_HEIGHT_MAX ||
       width>INT32_MAX || height>INT32_MAX) { return false; }
    *state=(struct aero_state){.display_width=width,.display_height=height,.stacking={0,1},.focused=-1,
        .pointer_x=(int32_t)(width/2),.pointer_y=(int32_t)(height/2)};
    return true;
}

bool aero_create_window(struct aero_state *state,unsigned int slot,uint32_t id,uint16_t width,uint16_t height)
{
    if(!state || slot>=AERO_APP_COUNT || !id || width<8 || width>AERO_CLIENT_WIDTH_MAX ||
       !height || height>AERO_CLIENT_HEIGHT_MAX || state->windows[slot].created) { return false; }
    uint32_t ow=(uint32_t)width+AERO_FRAME_WIDTH, oh=(uint32_t)height+AERO_FRAME_HEIGHT;
    if(ow>state->display_width || oh>state->display_height) { return false; }
    int32_t x=slot ? 72 : 24, y=slot ? 58 : 32;
    if((uint64_t)x+ow>state->display_width) { x=(int32_t)(state->display_width-ow); }
    if((uint64_t)y+oh>state->display_height) { y=(int32_t)(state->display_height-oh); }
    struct aero_window *window=&state->windows[slot];
    *window=(struct aero_window){.id=id,.width=width,.height=height,.x=x,.y=y,.created=true};
    for(uint32_t i=0;i<(uint32_t)width*height;++i) { window->pixels[i]=AERO_CLIENT_EMPTY; }
    return true;
}

void aero_remove_window(struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT) { return; }
    state->windows[slot]=(struct aero_window){0};
    if(state->focused==(int8_t)slot) {
        unsigned int other=slot^1u;
        state->focused=state->windows[other].created ? (int8_t)other : -1;
    }
}

bool aero_apply_pixel_message(struct aero_state *state,unsigned int slot,const struct ipc_message *message)
{
    if(!state || !message || slot>=AERO_APP_COUNT || message->version!=IPC_VERSION || message->reserved ||
       message->type!=AERO_MESSAGE_PIXELS || message->length<AERO_PIXEL_HEADER_SIZE) { return false; }
    struct aero_pixel_update update;
    const uint8_t *data=message->data;
    uint8_t *header=(uint8_t *)&update;
    for(unsigned int i=0;i<sizeof(update);++i) { header[i]=data[i]; }
    struct aero_window *window=&state->windows[slot];
    uint32_t total=(uint32_t)window->width*window->height;
    if(!window->created || update.version!=AERO_PROTOCOL_VERSION || update.reserved || update.reserved2 ||
       update.window_id!=window->id || !update.count || update.count>AERO_PIXEL_CHUNK_MAX ||
       update.offset>=total || update.count>total-update.offset ||
       message->length!=AERO_PIXEL_HEADER_SIZE+(uint32_t)update.count*sizeof(uint32_t)) { return false; }
    for(uint32_t i=0;i<update.count;++i) {
        uint32_t color=0;
        const uint8_t *source=data+AERO_PIXEL_HEADER_SIZE+i*sizeof(color);
        uint8_t *destination=(uint8_t *)&color;
        for(unsigned int b=0;b<sizeof(color);++b) { destination[b]=source[b]; }
        window->pixels[update.offset+i]=color&0x00ffffffu;
    }
    return true;
}

bool aero_focus_window(struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT || !state->windows[slot].created) { return false; }
    bool changed=state->focused!=(int8_t)slot || state->stacking[1]!=slot;
    if(state->stacking[1]!=slot) {
        uint8_t old_top=state->stacking[1];
        state->stacking[1]=(uint8_t)slot;
        state->stacking[0]=old_top;
    }
    state->focused=(int8_t)slot;
    return changed;
}

int aero_hit_test(const struct aero_state *state,int32_t x,int32_t y)
{
    if(!state) { return -1; }
    for(int i=(int)AERO_APP_COUNT-1;i>=0;--i) {
        unsigned int slot=state->stacking[i];
        const struct aero_window *window=&state->windows[slot];
        if(window->created && x>=window->x && y>=window->y &&
           (uint64_t)(x-window->x)<outer_width(window) && (uint64_t)(y-window->y)<outer_height(window)) { return (int)slot; }
    }
    return -1;
}

static void tile_pixel(uint32_t *pixels,uint32_t width,uint32_t height,int32_t tile_x,int32_t tile_y,int32_t x,int32_t y,uint32_t color)
{
    int64_t dx=(int64_t)x-tile_x,dy=(int64_t)y-tile_y;
    if(dx>=0 && dy>=0 && (uint64_t)dx<width && (uint64_t)dy<height) { pixels[(uint64_t)dy*width+(uint64_t)dx]=color; }
}

static void tile_rect(uint32_t *pixels,uint32_t width,uint32_t height,int32_t tile_x,int32_t tile_y,
                      int32_t x,int32_t y,uint32_t rect_width,uint32_t rect_height,uint32_t color)
{
    int64_t left=x<tile_x ? tile_x : x,top=y<tile_y ? tile_y : y;
    int64_t right=(int64_t)x+rect_width,bottom=(int64_t)y+rect_height;
    int64_t tile_right=(int64_t)tile_x+width,tile_bottom=(int64_t)tile_y+height;
    if(right>tile_right) { right=tile_right; } if(bottom>tile_bottom) { bottom=tile_bottom; }
    for(int64_t row=top;row<bottom;++row) {
        for(int64_t column=left;column<right;++column) {
            pixels[(uint64_t)(row-tile_y)*width+(uint64_t)(column-tile_x)]=color;
        }
    }
}

static void glyph(uint32_t *pixels,uint32_t width,uint32_t height,int32_t tx,int32_t ty,int32_t x,int32_t y,char c,uint32_t color)
{
    static const uint8_t rows[8][5]={
        {2,5,7,5,5},{7,4,6,4,7},{7,5,5,5,7},{6,5,6,5,5},
        {5,7,7,7,5},{7,2,2,2,2},{5,5,5,7,5},{2,6,2,2,7}
    };
    const char letters[8]={'A','E','O','R','N','T','W','1'};
    for(unsigned int i=0;i<8;++i) {
        if(letters[i]!=c) { continue; }
        for(unsigned int row=0;row<5;++row) {
            for(unsigned int column=0;column<3;++column) {
                if(rows[i][row]&(1u<<(2-column))) { tile_pixel(pixels,width,height,tx,ty,x+(int32_t)column,y+(int32_t)row,color); }
            }
        }
    }
}

static void title(uint32_t *pixels,uint32_t width,uint32_t height,int32_t tx,int32_t ty,
                  int32_t x,int32_t y,unsigned int slot,uint32_t color)
{
    const char *text=slot ? "AERO TWO" : "AERO ONE";
    for(unsigned int i=0;text[i];++i) {
        glyph(pixels,width,height,tx,ty,x+(int32_t)(i*4),y,text[i],color);
    }
}

static void draw_window(const struct aero_state *state,unsigned int slot,int32_t tx,int32_t ty,
                        uint32_t width,uint32_t height,uint32_t *pixels)
{
    const struct aero_window *window=&state->windows[slot];
    if(!window->created) { return; }
    bool active=state->focused==(int8_t)slot;
    uint32_t ow=outer_width(window),oh=outer_height(window);
    uint32_t border=active ? AERO_FRAME_ACTIVE : AERO_FRAME_INACTIVE;
    tile_rect(pixels,width,height,tx,ty,window->x,window->y,ow,oh,border);
    tile_rect(pixels,width,height,tx,ty,window->x+1,window->y+1,ow-2,oh-2,AERO_CLIENT_EMPTY);
    tile_rect(pixels,width,height,tx,ty,window->x+1,window->y+1,ow-2,11,active ? AERO_TITLE_ACTIVE : AERO_TITLE_INACTIVE);
    title(pixels,width,height,tx,ty,window->x+5,window->y+4,slot,0x00ffffffu);
    tile_rect(pixels,width,height,tx,ty,window->x+(int32_t)ow-10,window->y+3,6,6,0x00e45c57u);
    for(uint32_t y=0;y<window->height;++y) {
        int64_t dy=(int64_t)window->y+AERO_FRAME_TOP+y-ty;
        if(dy<0 || (uint64_t)dy>=height) { continue; }
        for(uint32_t x=0;x<window->width;++x) {
            int64_t dx=(int64_t)window->x+AERO_FRAME_X+x-tx;
            if(dx>=0 && (uint64_t)dx<width) {
                pixels[(uint64_t)dy*width+(uint64_t)dx]=window->pixels[(uint64_t)y*window->width+x];
            }
        }
    }
}

static void draw_cursor(const struct aero_state *state,int32_t tx,int32_t ty,uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!state->pointer_visible) { return; }
    for(unsigned int row=0;row<11;++row) {
        unsigned int span=row<7 ? row/2+1 : 4;
        for(unsigned int column=0;column<span;++column) {
            int32_t x=state->pointer_x+(int32_t)column,y=state->pointer_y+(int32_t)row;
            bool edge=column==0 || column+1==span || row==0 || (row>=7 && column==3);
            tile_pixel(pixels,width,height,tx,ty,x,y,edge ? 0x000b1018u : 0x00f5f7f8u);
        }
    }
}

void aero_compose_tile(const struct aero_state *state,int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!pixels || width>AERO_TILE_WIDTH || height>AERO_TILE_HEIGHT) { return; }
    for(uint32_t i=0;i<width*height;++i) { pixels[i]=AERO_BACKGROUND; }
    if(!state) { return; }
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) { draw_window(state,state->stacking[i],x,y,width,height,pixels); }
    draw_cursor(state,x,y,width,height,pixels);
}
