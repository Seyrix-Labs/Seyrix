#include "core.h"
#include <limits.h>
#include <stddef.h>
#include "render.h"

static void clear_bytes(void *memory,size_t length)
{
    uint8_t *bytes=memory;
    for(size_t i=0;i<length;++i) { bytes[i]=0; }
}

static uint32_t outer_width(const struct aero_state *state,const struct aero_window *window)
{ return (uint32_t)window->width+2u*aero_metrics_for(state->ui_scale)->window_frame_x; }

static uint32_t frame_width(const struct aero_state *state)
{ return 2u*aero_metrics_for(state->ui_scale)->window_frame_x; }

static uint32_t frame_height(const struct aero_state *state)
{
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    return metrics->window_title_height+metrics->window_frame_bottom;
}

static uint32_t outer_height(const struct aero_state *state,const struct aero_window *window)
{
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    return (uint32_t)window->height+metrics->window_title_height+metrics->window_frame_bottom;
}

static int8_t top_visible_window(const struct aero_state *state)
{
    for(int i=(int)AERO_APP_COUNT-1;i>=0;--i) {
        unsigned int slot=state->stacking[i];
        if(state->windows[slot].created && !state->windows[slot].minimized) { return (int8_t)slot; }
    }
    return -1;
}

bool aero_state_init(struct aero_state *state,uint32_t width,uint32_t height)
{
    if(!state || width<64 || height<48 || width>AERO_DISPLAY_WIDTH_MAX || height>AERO_DISPLAY_HEIGHT_MAX ||
       width>INT32_MAX || height>INT32_MAX) { return false; }
    clear_bytes(state,sizeof(*state));
    state->display_width=width; state->display_height=height;
    state->appearance=AERO_APPEARANCE_LIGHT; state->ui_scale=aero_scale_for_display(width);
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) { state->stacking[i]=(uint8_t)i; }
    state->focused=-1; state->pointer_slot=-1; state->last_minimized=-1;
    state->pointer_x=(int32_t)(width/2); state->pointer_y=(int32_t)(height/2);
    return true;
}

bool aero_set_work_area(struct aero_state *state,uint16_t top,uint16_t bottom)
{
    if(!state || (uint32_t)top+bottom+aero_metrics_for(state->ui_scale)->window_title_height+
       aero_metrics_for(state->ui_scale)->window_frame_bottom+AERO_RESIZE_HEIGHT_MIN>state->display_height) { return false; }
    state->work_top=top; state->work_bottom=bottom;
    return true;
}

bool aero_set_appearance(struct aero_state *state,uint8_t appearance)
{
    if(!state || appearance>AERO_APPEARANCE_DARK) { return false; }
    state->appearance=appearance;
    return true;
}

bool aero_create_window(struct aero_state *state,unsigned int slot,uint32_t id,uint16_t width,uint16_t height)
{
    if(!state || slot>=AERO_APP_COUNT || !id || width<8 || width>AERO_CLIENT_WIDTH_MAX ||
       !height || height>AERO_CLIENT_HEIGHT_MAX || state->windows[slot].created) { return false; }
    uint32_t ow=(uint32_t)width+frame_width(state);
    uint32_t oh=(uint32_t)height+frame_height(state);
    if(ow>state->display_width || oh>state->display_height-state->work_top-state->work_bottom) { return false; }
    int32_t x=40+(int32_t)slot*180,y=40+(int32_t)slot*80;
    if((uint64_t)x+ow>state->display_width) { x=(int32_t)(state->display_width-ow); }
    if(y<(int32_t)state->work_top) { y=state->work_top; }
    if((uint64_t)y+oh>state->display_height-state->work_bottom) {
        y=(int32_t)(state->display_height-state->work_bottom-oh);
    }
    if(y<(int32_t)state->work_top) { y=state->work_top; }
    struct aero_window *window=&state->windows[slot];
    clear_bytes(window,sizeof(*window));
    window->id=id; window->width=width; window->height=height;
    window->pixel_width=width; window->pixel_height=height;
    static const char *const default_titles[AERO_APP_COUNT]={"AERO ONE","AERO TWO","Aero UI Demo"};
    const char *title=default_titles[slot];
    uint32_t title_index=0;
    while(title[title_index] && title_index<AERO_WINDOW_TITLE_CAPACITY-1u) {
        window->title[title_index]=title[title_index]; ++title_index;
    }
    window->title[title_index]=0;
    window->x=x; window->y=y; window->created=true;
    uint32_t empty=aero_palette_for(state->appearance)->secondary&0x00ffffffu;
    for(uint32_t i=0;i<(uint32_t)width*height;++i) { window->pixels[i]=empty; }
    return true;
}

bool aero_set_window_title(struct aero_state *state,unsigned int slot,const char *title,uint16_t length)
{
    if(!state || slot>=AERO_APP_COUNT || !state->windows[slot].created || !title ||
       length>=AERO_WINDOW_TITLE_CAPACITY) { return false; }
    struct aero_window *window=&state->windows[slot];
    for(uint16_t i=0;i<length;++i) {
        uint8_t character=(uint8_t)title[i];
        if(character<0x20u || character>0x7eu) { return false; }
        window->title[i]=(char)character;
    }
    window->title[length]=0;
    return true;
}

static uint32_t count_set_bits(uint64_t value)
{
    value-= (value>>1)&UINT64_C(0x5555555555555555);
    value=(value&UINT64_C(0x3333333333333333))+((value>>2)&UINT64_C(0x3333333333333333));
    value=(value+(value>>4))&UINT64_C(0x0f0f0f0f0f0f0f0f);
    return (uint32_t)((value*UINT64_C(0x0101010101010101))>>56);
}

static void clear_frame_coverage(struct aero_window *window)
{
    window->frame_covered_pixels=0;
    for(uint32_t i=0;i<AERO_FRAME_COVERAGE_WORDS;++i) { window->frame_coverage[i]=0; }
}

static void mark_frame_coverage(struct aero_window *window,uint32_t width,uint32_t height,
                                uint32_t offset,uint32_t count)
{
    uint32_t total=width*height;
    if(offset>=total || count>total-offset) { return; }
    while(count) {
        uint32_t bit=offset&63u,span=64u-bit;
        if(span>count) { span=count; }
        uint64_t mask=span==64u ? UINT64_MAX : ((UINT64_C(1)<<span)-1u)<<bit;
        uint64_t *word=&window->frame_coverage[offset>>6];
        window->frame_covered_pixels+=count_set_bits(mask&~*word);
        *word|=mask;
        offset+=span; count-=span;
    }
}

bool aero_initial_frame_complete(const struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT) { return false; }
    const struct aero_window *window=&state->windows[slot];
    uint32_t total=(uint32_t)window->pixel_width*window->pixel_height;
    return window->created && total && window->frame_covered_pixels==total;
}

void aero_remove_window(struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT) { return; }
    clear_bytes(&state->windows[slot],sizeof(state->windows[slot]));
    if(state->pointer_slot==(int8_t)slot) {
        state->pointer_mode=AERO_POINTER_IDLE;
        state->pointer_slot=-1;
        state->resize_edges=0;
        state->resize_changed=false;
        state->left_down=false;
    }
    if(state->last_minimized==(int8_t)slot) { state->last_minimized=-1; }
    if(state->focused==(int8_t)slot) { state->focused=top_visible_window(state); }
    if(state->last_minimized<0) {
        for(int i=(int)AERO_APP_COUNT-1;i>=0;--i) {
            unsigned int candidate=state->stacking[i];
            if(state->windows[candidate].created && state->windows[candidate].minimized) {
                state->last_minimized=(int8_t)candidate;
                break;
            }
        }
    }
}

static bool apply_pixel_message(struct aero_window *window,const struct ipc_message *message,
                                uint32_t *pixels,uint32_t width,uint32_t height,
                                uint32_t expected_generation,bool track_coverage)
{
    if(!window || !message || !pixels || message->version!=IPC_VERSION || message->reserved ||
       (message->type!=AERO_MESSAGE_PIXELS && message->type!=AERO_MESSAGE_PIXEL_RUNS) ||
       message->length<AERO_PIXEL_HEADER_SIZE) { return false; }
    struct aero_pixel_update update;
    const uint8_t *data=message->data;
    uint8_t *header=(uint8_t *)&update;
    for(unsigned int i=0;i<sizeof(update);++i) { header[i]=data[i]; }
    uint32_t total=width*height;
    uint32_t generation=(uint32_t)update.generation_low|((uint32_t)update.generation_high<<16);
    if(!window->created || update.version!=AERO_PROTOCOL_VERSION || generation!=expected_generation ||
       update.window_id!=window->id || !update.count || update.offset>=total) { return false; }
    if(message->type==AERO_MESSAGE_PIXELS) {
        if(update.count>AERO_PIXEL_CHUNK_MAX || update.count>total-update.offset ||
           message->length!=AERO_PIXEL_HEADER_SIZE+(uint32_t)update.count*sizeof(uint32_t)) { return false; }
        for(uint32_t i=0;i<update.count;++i) {
            uint32_t color=0;
            const uint8_t *source=data+AERO_PIXEL_HEADER_SIZE+i*sizeof(color);
            uint8_t *destination=(uint8_t *)&color;
            for(unsigned int b=0;b<sizeof(color);++b) { destination[b]=source[b]; }
            pixels[update.offset+i]=color&0x00ffffffu;
        }
        if(track_coverage) { mark_frame_coverage(window,width,height,update.offset,update.count); }
        return true;
    }
    if(update.count>AERO_PIXEL_RUNS_MAX ||
       message->length!=AERO_PIXEL_HEADER_SIZE+(uint32_t)update.count*AERO_PIXEL_RUN_SIZE) { return false; }
    uint32_t remaining=total-update.offset;
    uint32_t row_remaining=width-update.offset%width;
    for(uint32_t i=0;i<update.count;++i) {
        struct aero_pixel_run run;
        const uint8_t *source=data+AERO_PIXEL_HEADER_SIZE+i*sizeof(run);
        uint8_t *bytes=(uint8_t *)&run;
        for(unsigned int b=0;b<sizeof(run);++b) { bytes[b]=source[b]; }
        if(!run.length || run.reserved || run.length>remaining || run.length>row_remaining) { return false; }
        remaining-=run.length; row_remaining-=run.length;
    }
    uint32_t destination=update.offset;
    for(uint32_t i=0;i<update.count;++i) {
        struct aero_pixel_run run;
        const uint8_t *source=data+AERO_PIXEL_HEADER_SIZE+i*sizeof(run);
        uint8_t *bytes=(uint8_t *)&run;
        for(unsigned int b=0;b<sizeof(run);++b) { bytes[b]=source[b]; }
        uint32_t color=run.color&0x00ffffffu;
        if(track_coverage) { mark_frame_coverage(window,width,height,destination,run.length); }
        for(uint32_t pixel=0;pixel<run.length;++pixel) { pixels[destination++]=color; }
    }
    if(!update.count || destination==update.offset) { return false; }
    return true;
}

bool aero_apply_pixel_message(struct aero_state *state,unsigned int slot,const struct ipc_message *message)
{
    if(!state || slot>=AERO_APP_COUNT) { return false; }
    struct aero_window *window=&state->windows[slot];
    return apply_pixel_message(window,message,window->pixels,window->pixel_width,window->pixel_height,
                               window->frame_generation,!window->ready);
}

bool aero_apply_resize_frame_pixels(struct aero_state *state,unsigned int slot,const struct ipc_message *message,
                                    uint32_t *pixels)
{
    if(!state || slot>=AERO_APP_COUNT) { return false; }
    struct aero_window *window=&state->windows[slot];
    if(!window->resize_pending || !window->resize_ack_received) { return false; }
    return apply_pixel_message(window,message,pixels,window->resize_width,window->resize_height,
                               window->resize_serial,true);
}

bool aero_focus_window(struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT || !state->windows[slot].created || state->windows[slot].minimized) { return false; }
    bool changed=state->focused!=(int8_t)slot || state->stacking[AERO_APP_COUNT-1]!=slot;
    unsigned int position=0;
    while(position<AERO_APP_COUNT && state->stacking[position]!=slot) { ++position; }
    if(position==AERO_APP_COUNT) { return false; }
    if(position<AERO_APP_COUNT-1u) {
        for(unsigned int i=position;i<AERO_APP_COUNT-1u;++i) { state->stacking[i]=state->stacking[i+1u]; }
        state->stacking[AERO_APP_COUNT-1u]=(uint8_t)slot;
    }
    state->focused=(int8_t)slot;
    return changed;
}

int aero_next_focus(const struct aero_state *state)
{
    if(!state) { return -1; }
    for(unsigned int step=1;step<=AERO_APP_COUNT;++step) {
        unsigned int slot=state->focused<0 ? step-1 : ((unsigned int)state->focused+step)%AERO_APP_COUNT;
        if(state->windows[slot].created && !state->windows[slot].minimized) { return (int)slot; }
    }
    return -1;
}

bool aero_window_bounds(const struct aero_state *state,unsigned int slot,struct aero_rect *bounds)
{
    if(!state || !bounds || slot>=AERO_APP_COUNT || !state->windows[slot].created || state->windows[slot].minimized) { return false; }
    const struct aero_window *window=&state->windows[slot];
    if(window->fullscreen) {
        *bounds=(struct aero_rect){0,state->work_top,state->display_width,
            state->display_height-state->work_top-state->work_bottom};
    } else {
        *bounds=(struct aero_rect){window->x,window->y,outer_width(state,window),outer_height(state,window)};
    }
    return true;
}

bool aero_window_damage_bounds(const struct aero_state *state,unsigned int slot,struct aero_rect *bounds)
{
    if(!aero_window_bounds(state,slot,bounds)) { return false; }
    uint32_t extent=aero_metrics_for(state->ui_scale)->shadow_extent;
    if(bounds->x<INT32_MIN+(int32_t)extent || bounds->y<INT32_MIN+(int32_t)extent ||
       bounds->width>UINT32_MAX-2u*extent || bounds->height>UINT32_MAX-2u*extent) { return false; }
    bounds->x-=(int32_t)extent; bounds->y-=(int32_t)extent;
    bounds->width+=2u*extent; bounds->height+=2u*extent;
    return true;
}

bool aero_rect_union(const struct aero_rect *left,const struct aero_rect *right,struct aero_rect *result)
{
    if(!left || !right || !result || !left->width || !left->height || !right->width || !right->height) {
        return false;
    }
    int64_t left_edge=left->x<right->x ? left->x : right->x;
    int64_t top_edge=left->y<right->y ? left->y : right->y;
    int64_t left_right=(int64_t)left->x+left->width;
    int64_t right_right=(int64_t)right->x+right->width;
    int64_t left_bottom=(int64_t)left->y+left->height;
    int64_t right_bottom=(int64_t)right->y+right->height;
    int64_t right_edge=left_right>right_right ? left_right : right_right;
    int64_t bottom_edge=left_bottom>right_bottom ? left_bottom : right_bottom;
    uint64_t width=(uint64_t)(right_edge-left_edge),height=(uint64_t)(bottom_edge-top_edge);
    if(width>UINT32_MAX || height>UINT32_MAX) { return false; }
    *result=(struct aero_rect){(int32_t)left_edge,(int32_t)top_edge,(uint32_t)width,(uint32_t)height};
    return true;
}

int aero_hit_test(const struct aero_state *state,int32_t x,int32_t y)
{
    if(!state) { return -1; }
    for(int i=(int)AERO_APP_COUNT-1;i>=0;--i) {
        unsigned int slot=state->stacking[i];
        struct aero_rect bounds;
        if(!aero_window_bounds(state,slot,&bounds)) { continue; }
        uint32_t radius=aero_metrics_for(state->ui_scale)->window_radius;
        if(aero_round_rect_contains(bounds.x,bounds.y,bounds.width,bounds.height,radius,x,y)) { return (int)slot; }
    }
    return -1;
}

bool aero_minimize_window(struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT || !state->windows[slot].created || state->windows[slot].minimized) { return false; }
    state->windows[slot].minimized=true;
    state->last_minimized=(int8_t)slot;
    if(state->focused==(int8_t)slot) { state->focused=top_visible_window(state); }
    if(state->pointer_slot==(int8_t)slot) {
        state->pointer_slot=-1;
        state->pointer_mode=AERO_POINTER_IDLE;
        state->left_down=false;
    }
    return true;
}

int aero_restore_minimized(struct aero_state *state)
{
    if(!state) { return -1; }
    int slot=state->last_minimized;
    if(slot<0 || (unsigned int)slot>=AERO_APP_COUNT || !state->windows[(unsigned int)slot].created ||
       !state->windows[(unsigned int)slot].minimized) {
        slot=-1;
        for(int i=(int)AERO_APP_COUNT-1;i>=0;--i) {
            unsigned int candidate=state->stacking[i];
            if(state->windows[candidate].created && state->windows[candidate].minimized) { slot=(int)candidate; break; }
        }
    }
    if(slot<0) { state->last_minimized=-1; return -1; }
    return aero_restore_window(state,(unsigned int)slot) ? slot : -1;
}

bool aero_restore_window(struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT || !state->windows[slot].created || !state->windows[slot].minimized) { return false; }
    state->windows[slot].minimized=false;
    state->last_minimized=-1;
    for(int i=(int)AERO_APP_COUNT-1;i>=0;--i) {
        unsigned int candidate=state->stacking[i];
        if(candidate!=slot && state->windows[candidate].created && state->windows[candidate].minimized) {
            state->last_minimized=(int8_t)candidate;
            break;
        }
    }
    (void)aero_focus_window(state,slot);
    return true;
}

bool aero_toggle_fullscreen(struct aero_state *state,unsigned int slot)
{
    if(!state || slot>=AERO_APP_COUNT || !state->windows[slot].created || state->windows[slot].minimized) { return false; }
    struct aero_window *window=&state->windows[slot];
    if(window->fullscreen) {
        window->x=window->saved_x; window->y=window->saved_y;
        window->width=window->saved_width; window->height=window->saved_height;
        window->fullscreen=false;
    } else {
        window->saved_x=window->x; window->saved_y=window->y;
        window->saved_width=window->width; window->saved_height=window->height;
        window->fullscreen=true;
        window->x=0; window->y=0;
    }
    return true;
}

static int control_hit(const struct aero_state *state,const struct aero_window *window,int32_t x,int32_t y)
{
    struct aero_rect bounds;
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    unsigned int slot=state->pointer_slot<0 ? 0u : (unsigned int)state->pointer_slot;
    if(!aero_window_bounds(state,slot,&bounds) || y<bounds.y+(int32_t)metrics->control_top ||
       y>=bounds.y+(int32_t)metrics->control_top+(int32_t)metrics->control_size) { return -1; }
    int32_t margin=(int32_t)metrics->window_radius+2*(int32_t)metrics->scale;
    int32_t start=bounds.x+(int32_t)bounds.width-
        (int32_t)(2u*metrics->control_step+metrics->control_size)-margin;
    for(int control=0;control<3;++control) {
        int32_t left=start+control*(int32_t)metrics->control_step;
        if(x>=left && x<left+(int32_t)metrics->control_size) { return control; }
    }
    (void)window;
    return -1;
}

static uint8_t resize_edges(const struct aero_rect *bounds,int32_t x,int32_t y,uint32_t edge)
{
    uint8_t edges=0;
    int64_t right=(int64_t)bounds->x+bounds->width,bottom=(int64_t)bounds->y+bounds->height;
    if((int64_t)x-bounds->x<(int64_t)edge) { edges|=AERO_RESIZE_LEFT; }
    else if(right-1-x<(int64_t)edge) { edges|=AERO_RESIZE_RIGHT; }
    if((int64_t)y-bounds->y<(int64_t)edge) { edges|=AERO_RESIZE_TOP; }
    else if(bottom-1-y<(int64_t)edge) { edges|=AERO_RESIZE_BOTTOM; }
    return edges;
}

int aero_pointer_press(struct aero_state *state,int32_t x,int32_t y)
{
    if(!state) { return AERO_ACTION_NONE; }
    state->pointer_x=x; state->pointer_y=y; state->pointer_visible=true;
    state->left_down=true; state->pointer_buttons|=1u;
    state->pointer_mode=AERO_POINTER_IDLE; state->resize_edges=0; state->resize_changed=false;
    int slot=aero_hit_test(state,x,y);
    state->pointer_slot=(int8_t)slot;
    if(slot<0) { return AERO_ACTION_NONE; }
    struct aero_window *window=&state->windows[(unsigned int)slot];
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    (void)aero_focus_window(state,(unsigned int)slot);
    int control=control_hit(state,window,x,y);
    if(control==0) { return AERO_ACTION_CLOSE; }
    if(control==1) { (void)aero_minimize_window(state,(unsigned int)slot); return AERO_ACTION_MINIMIZE; }
    if(control==2) { (void)aero_toggle_fullscreen(state,(unsigned int)slot); return AERO_ACTION_FULLSCREEN; }
    if(window->fullscreen) { return AERO_ACTION_NONE; }
    struct aero_rect bounds;
    if(!aero_window_bounds(state,(unsigned int)slot,&bounds)) { return AERO_ACTION_NONE; }
    uint8_t edges=resize_edges(&bounds,x,y,AERO_RESIZE_EDGE*metrics->scale);
    if(edges) {
        state->pointer_mode=AERO_POINTER_RESIZE;
        state->resize_edges=edges;
        state->gesture_x=x; state->gesture_y=y;
        state->gesture_window_x=window->x; state->gesture_window_y=window->y;
        state->gesture_width=window->width; state->gesture_height=window->height;
    } else if(y>=bounds.y && (int64_t)y<(int64_t)bounds.y+metrics->window_title_height) {
        state->pointer_mode=AERO_POINTER_MOVE;
        state->grab_offset_x=x-window->x; state->grab_offset_y=y-window->y;
    }
    return AERO_ACTION_NONE;
}

static int64_t clamp_i64(int64_t value,int64_t minimum,int64_t maximum)
{
    if(value<minimum) { return minimum; }
    if(value>maximum) { return maximum; }
    return value;
}

bool aero_pointer_move(struct aero_state *state,int32_t x,int32_t y,uint32_t buttons)
{
    if(!state) { return false; }
    state->pointer_x=x; state->pointer_y=y; state->pointer_visible=true; state->pointer_buttons=buttons;
    if(!state->left_down || !(buttons&1u) || state->pointer_slot<0 ||
       (unsigned int)state->pointer_slot>=AERO_APP_COUNT) { return false; }
    unsigned int slot=(unsigned int)state->pointer_slot;
    struct aero_window *window=&state->windows[slot];
    if(!window->created || window->minimized || window->fullscreen) { return false; }
    int32_t old_x=window->x,old_y=window->y;
    uint16_t old_width=window->width,old_height=window->height;
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    uint32_t visible_min=AERO_TITLE_VISIBLE_MIN*metrics->scale;
    if(state->pointer_mode==AERO_POINTER_MOVE) {
        int64_t max_x=(int64_t)state->display_width-visible_min;
        int64_t min_x=(int64_t)visible_min-outer_width(state,window);
        int64_t max_y=(int64_t)state->display_height-state->work_bottom-metrics->window_title_height;
        window->x=(int32_t)clamp_i64((int64_t)x-state->grab_offset_x,min_x,max_x);
        window->y=(int32_t)clamp_i64((int64_t)y-state->grab_offset_y,state->work_top,max_y);
    } else if(state->pointer_mode==AERO_POINTER_RESIZE) {
        int64_t dx=(int64_t)x-state->gesture_x,dy=(int64_t)y-state->gesture_y;
        int64_t max_width=(int64_t)state->display_width-frame_width(state);
        int64_t max_height=(int64_t)state->display_height-state->work_top-state->work_bottom-frame_height(state);
        if(max_width>AERO_CLIENT_WIDTH_MAX) { max_width=AERO_CLIENT_WIDTH_MAX; }
        if(max_height>AERO_CLIENT_HEIGHT_MAX) { max_height=AERO_CLIENT_HEIGHT_MAX; }
        if(max_width<AERO_RESIZE_WIDTH_MIN) { max_width=AERO_RESIZE_WIDTH_MIN; }
        if(max_height<AERO_RESIZE_HEIGHT_MIN) { max_height=AERO_RESIZE_HEIGHT_MIN; }
        int64_t width=state->gesture_width,height=state->gesture_height;
        if(state->resize_edges&AERO_RESIZE_LEFT) { width-=dx; }
        else if(state->resize_edges&AERO_RESIZE_RIGHT) { width+=dx; }
        if(state->resize_edges&AERO_RESIZE_TOP) { height-=dy; }
        else if(state->resize_edges&AERO_RESIZE_BOTTOM) { height+=dy; }
        width=clamp_i64(width,AERO_RESIZE_WIDTH_MIN,max_width);
        height=clamp_i64(height,AERO_RESIZE_HEIGHT_MIN,max_height);
        int64_t next_x=state->resize_edges&AERO_RESIZE_LEFT ?
            (int64_t)state->gesture_window_x+state->gesture_width-width : state->gesture_window_x;
        int64_t next_y=state->resize_edges&AERO_RESIZE_TOP ?
            (int64_t)state->gesture_window_y+state->gesture_height-height : state->gesture_window_y;
        int64_t max_x=(int64_t)state->display_width-width-frame_width(state);
        int64_t max_y=(int64_t)state->display_height-state->work_bottom-height-frame_height(state);
        if(max_x<0) { max_x=0; } if(max_y<0) { max_y=0; }
        window->x=(int32_t)clamp_i64(next_x,0,max_x);
        window->y=(int32_t)clamp_i64(next_y,state->work_top,max_y);
        window->width=(uint16_t)width; window->height=(uint16_t)height;
        state->resize_changed=window->width!=state->gesture_width || window->height!=state->gesture_height;
    }
    return old_x!=window->x || old_y!=window->y || old_width!=window->width || old_height!=window->height;
}

int aero_pointer_release(struct aero_state *state,int32_t x,int32_t y,uint32_t buttons)
{
    if(!state) { return -1; }
    (void)aero_pointer_move(state,x,y,buttons|1u);
    int resized=-1;
    if(state->pointer_mode==AERO_POINTER_RESIZE && state->resize_changed && state->pointer_slot>=0 &&
       (unsigned int)state->pointer_slot<AERO_APP_COUNT && state->windows[(unsigned int)state->pointer_slot].created) {
        resized=state->pointer_slot;
    }
    state->pointer_buttons=buttons&~1u;
    state->left_down=false; state->pointer_mode=AERO_POINTER_IDLE;
    state->pointer_slot=-1; state->resize_edges=0; state->resize_changed=false;
    return resized;
}

bool aero_begin_resize_request(struct aero_state *state,unsigned int slot,uint32_t serial,struct aero_resize *request)
{
    if(!state || !request || slot>=AERO_APP_COUNT || !serial) { return false; }
    struct aero_window *window=&state->windows[slot];
    if(!window->created || window->minimized || window->resize_pending ||
       window->width< AERO_RESIZE_WIDTH_MIN || window->width>AERO_CLIENT_WIDTH_MAX ||
       window->height<AERO_RESIZE_HEIGHT_MIN || window->height>AERO_CLIENT_HEIGHT_MAX ||
       (window->width==window->pixel_width && window->height==window->pixel_height)) { return false; }
    window->resize_pending=true; window->resize_width=window->width; window->resize_height=window->height;
    window->resize_ack_received=false;
    window->resize_serial=serial;
    clear_frame_coverage(window);
    window->resize_saved_width=window->pixel_width; window->resize_saved_height=window->pixel_height;
    if(state->gesture_width>=AERO_RESIZE_WIDTH_MIN && state->gesture_height>=AERO_RESIZE_HEIGHT_MIN) {
        window->resize_saved_x=state->gesture_window_x; window->resize_saved_y=state->gesture_window_y;
    } else {
        window->resize_saved_x=window->x; window->resize_saved_y=window->y;
    }
    *request=(struct aero_resize){AERO_PROTOCOL_VERSION,window->width,window->height,0,window->id,serial};
    return true;
}

bool aero_cancel_resize_request(struct aero_state *state,unsigned int slot,uint32_t serial)
{
    if(!state || slot>=AERO_APP_COUNT) { return false; }
    struct aero_window *window=&state->windows[slot];
    if(!window->created || !window->resize_pending || window->resize_serial!=serial) { return false; }
    window->width=window->resize_saved_width; window->height=window->resize_saved_height;
    window->x=window->resize_saved_x; window->y=window->resize_saved_y;
    window->resize_pending=false; window->resize_width=0; window->resize_height=0;
    window->resize_ack_received=false;
    window->resize_saved_width=window->resize_saved_height=0;
    clear_frame_coverage(window);
    return true;
}

static bool decode_resize_ack(struct aero_state *state,unsigned int slot,const struct ipc_message *message,
                              struct aero_resize *ack)
{
    if(!state || !message || slot>=AERO_APP_COUNT || message->version!=IPC_VERSION || message->reserved ||
       message->type!=AERO_MESSAGE_RESIZE_ACK || message->length!=sizeof(struct aero_resize)) { return false; }
    const uint8_t *source=message->data; uint8_t *destination=(uint8_t *)ack;
    for(unsigned int i=0;i<sizeof(*ack);++i) { destination[i]=source[i]; }
    struct aero_window *window=&state->windows[slot];
    return window->created && window->resize_pending && ack->version==AERO_PROTOCOL_VERSION && !ack->reserved &&
       ack->window_id==window->id && ack->serial==window->resize_serial && ack->width==window->resize_width &&
       ack->height==window->resize_height && ack->width>=AERO_RESIZE_WIDTH_MIN && ack->width<=AERO_CLIENT_WIDTH_MAX &&
       ack->height>=AERO_RESIZE_HEIGHT_MIN && ack->height<=AERO_CLIENT_HEIGHT_MAX;
}

bool aero_apply_resize_ack(struct aero_state *state,unsigned int slot,const struct ipc_message *message)
{
    struct aero_resize ack;
    if(!decode_resize_ack(state,slot,message,&ack)) { return false; }
    struct aero_window *window=&state->windows[slot];
    window->pixel_width=ack.width; window->pixel_height=ack.height;
    window->resize_pending=false; window->resize_ack_received=false;
    window->resize_width=0; window->resize_height=0;
    window->resize_saved_width=window->resize_saved_height=0;
    uint32_t total=(uint32_t)ack.width*ack.height;
    uint32_t empty=aero_palette_for(state->appearance)->secondary&0x00ffffffu;
    for(uint32_t i=0;i<total;++i) { window->pixels[i]=empty; }
    clear_frame_coverage(window);
    return true;
}

bool aero_apply_resize_ack_frame(struct aero_state *state,unsigned int slot,const struct ipc_message *message)
{
    struct aero_resize ack;
    if(!decode_resize_ack(state,slot,message,&ack)) { return false; }
    struct aero_window *window=&state->windows[slot];
    if(window->resize_ack_received) { return false; }
    window->resize_ack_received=true;
    clear_frame_coverage(window);
    return true;
}

enum aero_resize_frame_result aero_commit_resize_frame(struct aero_state *state,unsigned int slot,
                                                        const struct ipc_message *message,
                                                        const uint32_t *pixels)
{
    if(!state || !message || slot>=AERO_APP_COUNT || message->version!=IPC_VERSION || message->reserved ||
       message->type!=AERO_MESSAGE_RESIZE_FRAME_READY || message->length!=sizeof(struct aero_resize)) {
        return AERO_RESIZE_FRAME_INVALID;
    }
    struct aero_resize ready;
    const uint8_t *source=message->data; uint8_t *destination=(uint8_t *)&ready;
    for(unsigned int i=0;i<sizeof(ready);++i) { destination[i]=source[i]; }
    struct aero_window *window=&state->windows[slot];
    if(!window->created || ready.version!=AERO_PROTOCOL_VERSION || ready.reserved || ready.window_id!=window->id ||
       ready.width<AERO_RESIZE_WIDTH_MIN || ready.width>AERO_CLIENT_WIDTH_MAX ||
       ready.height<AERO_RESIZE_HEIGHT_MIN || ready.height>AERO_CLIENT_HEIGHT_MAX || !ready.serial) {
        return AERO_RESIZE_FRAME_INVALID;
    }
    if(ready.serial==window->frame_generation && ready.width==window->pixel_width &&
       ready.height==window->pixel_height) { return AERO_RESIZE_FRAME_DUPLICATE; }
    if(!pixels || !window->resize_pending || !window->resize_ack_received ||
       ready.serial!=window->resize_serial || ready.width!=window->resize_width ||
       ready.height!=window->resize_height) { return AERO_RESIZE_FRAME_INVALID; }
    uint32_t total=(uint32_t)ready.width*ready.height;
    if(window->frame_covered_pixels!=total) { return AERO_RESIZE_FRAME_INVALID; }
    for(uint32_t i=0;i<total;++i) { window->pixels[i]=pixels[i]&0x00ffffffu; }
    window->pixel_width=ready.width; window->pixel_height=ready.height; window->frame_generation=ready.serial;
    window->resize_pending=false; window->resize_ack_received=false;
    window->resize_width=window->resize_height=0;
    window->resize_saved_width=window->resize_saved_height=0;
    clear_frame_coverage(window);
    return AERO_RESIZE_FRAME_COMMITTED;
}

static void draw_window(const struct aero_state *state,unsigned int slot,int32_t tx,int32_t ty,
                        uint32_t width,uint32_t height,uint32_t *pixels)
{
    const struct aero_window *window=&state->windows[slot];
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    const struct aero_palette *palette=aero_palette_for(state->appearance);
    struct aero_rect bounds;
    if(!window->ready || !aero_window_bounds(state,slot,&bounds)) { return; }
    bool active=state->focused==(int8_t)slot;
    struct aero_canvas canvas;
    if(!aero_canvas_init(&canvas,pixels,width,height,width,tx,ty)) { return; }
    uint32_t radius=metrics->window_radius;
    uint32_t border=active ? palette->accent : palette->border;
    aero_draw_shadow(&canvas,bounds.x,bounds.y,bounds.width,bounds.height,radius,palette->shadow);
    if(!aero_canvas_push_clip(&canvas,bounds.x,bounds.y,bounds.width,bounds.height,radius,true)) { return; }
    aero_fill_round_rect(&canvas,bounds.x,bounds.y,bounds.width,bounds.height,radius,border);
    if(bounds.width>2u && bounds.height>2u) {
        aero_fill_round_rect(&canvas,bounds.x+1,bounds.y+1,bounds.width-2u,bounds.height-2u,
            radius>1u ? radius-1u : 0u,palette->window);
        if(metrics->window_title_height>2u) {
            aero_fill_round_rect_corners(&canvas,bounds.x+1,bounds.y+1,bounds.width-2u,
                metrics->window_title_height,radius>1u ? radius-1u : 0u,
                AERO_ROUND_TOP_LEFT|AERO_ROUND_TOP_RIGHT,active ? palette->title_active : palette->title_inactive);
            aero_fill_rect(&canvas,bounds.x+1,bounds.y+(int32_t)metrics->window_title_height,
                bounds.width-2u,1u,palette->border);
        }
    }
    int32_t title_y=bounds.y+((int32_t)metrics->window_title_height-
        (int32_t)(AERO_FONT_CELL_HEIGHT*metrics->scale))/2;
    (void)aero_draw_text_weight(&canvas,bounds.x+(int32_t)(8u*metrics->scale),title_y,window->title,
        palette->text,metrics->scale,AERO_FONT_WEIGHT_SEMIBOLD);
    int32_t control_step=metrics->control_step;
    int32_t control_margin=(int32_t)metrics->window_radius+2*(int32_t)metrics->scale;
    int32_t controls_x=bounds.x+(int32_t)bounds.width-
        (2*control_step+(int32_t)metrics->control_size)-control_margin;
    const uint32_t controls[3]={0xfff15c57u,0xffffbd2eu,0xff28c840u};
    for(unsigned int i=0;i<3;++i) {
        int32_t x=controls_x+(int32_t)i*control_step;
        int32_t y=bounds.y+(int32_t)metrics->control_top;
        aero_fill_round_rect(&canvas,x,y,metrics->control_size,metrics->control_size,
            metrics->control_size/2u,controls[i]);
        aero_fill_round_rect(&canvas,x+2*(int32_t)metrics->scale,y+2*(int32_t)metrics->scale,
            metrics->control_size/3u,metrics->control_size/3u,metrics->control_size/6u,0x30ffffffu);
    }

    uint32_t destination_width=bounds.width-frame_width(state);
    uint32_t destination_height=bounds.height-frame_height(state);
    if(!destination_width || !destination_height || !window->pixel_width || !window->pixel_height) {
        aero_canvas_pop_clip(&canvas); return;
    }
    int64_t client_x=(int64_t)bounds.x+metrics->window_frame_x;
    int64_t client_y=(int64_t)bounds.y+metrics->window_title_height;
    int64_t left=client_x>tx ? client_x : tx,top=client_y>ty ? client_y : ty;
    int64_t right=client_x+destination_width,bottom=client_y+destination_height;
    if(right>(int64_t)tx+width) { right=(int64_t)tx+width; }
    if(bottom>(int64_t)ty+height) { bottom=(int64_t)ty+height; }
    if(left<right && top<bottom) {
        uint32_t source_columns[AERO_TILE_WIDTH];
        uint32_t column_count=(uint32_t)(right-left);
        for(int64_t row=top;row<bottom;++row) {
            uint64_t dy=(uint64_t)(row-client_y);
            uint32_t source_y=(uint32_t)(dy*window->pixel_height/destination_height);
            uint64_t source_offset=(uint64_t)source_y*window->pixel_width;
            const uint32_t *source=window->pixels+source_offset;
            for(uint32_t first=0;first<column_count;first+=AERO_TILE_WIDTH) {
                uint32_t count=column_count-first;
                if(count>AERO_TILE_WIDTH) { count=AERO_TILE_WIDTH; }
                for(uint32_t column=0;column<count;++column) {
                    uint64_t dx=(uint64_t)(left+(int64_t)(first+column)-client_x);
                    source_columns[column]=(uint32_t)(dx*window->pixel_width/destination_width);
                }
                uint64_t destination_offset=(uint64_t)(row-ty)*width+(uint64_t)(left-tx)+first;
                uint32_t *destination=pixels+destination_offset;
                /* The client area is inset far enough from the rounded outer corners;
                 * intersections above keep these opaque writes inside this tile. */
                for(uint32_t column=0;column<count;++column) {
                    destination[column]=source[source_columns[column]]&0x00ffffffu;
                }
            }
        }
    }
    aero_canvas_pop_clip(&canvas);
}

static void draw_cursor(const struct aero_state *state,int32_t tx,int32_t ty,
                        uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!state->pointer_visible) { return; }
    struct aero_canvas canvas;
    if(!aero_canvas_init(&canvas,pixels,width,height,width,tx,ty)) { return; }
    for(unsigned int row=0;row<11;++row) {
        unsigned int span=row<7 ? row/2+1 : 4;
        for(unsigned int column=0;column<span;++column) {
            int32_t x=state->pointer_x+(int32_t)column,y=state->pointer_y+(int32_t)row;
            bool edge=column==0 || column+1==span || row==0 || (row>=7 && column==3);
            aero_put_pixel(&canvas,x,y,edge ? 0xff0b1018u : 0xfff5f7f8u);
        }
    }
}

void aero_compose_cursor_tile(const struct aero_state *state,int32_t x,int32_t y,
                              uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(state && pixels && width<=AERO_COMPOSE_WIDTH_MAX && height<=AERO_COMPOSE_HEIGHT_MAX) {
        draw_cursor(state,x,y,width,height,pixels);
    }
}

void aero_compose_base_tile(const struct aero_state *state,int32_t x,int32_t y,
                            uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!pixels || width>AERO_COMPOSE_WIDTH_MAX || height>AERO_COMPOSE_HEIGHT_MAX) { return; }
    struct aero_canvas canvas;
    if(!aero_canvas_init(&canvas,pixels,width,height,width,x,y)) { return; }
    const struct aero_palette *palette=aero_palette_for(state ? state->appearance : AERO_APPEARANCE_LIGHT);
    aero_fill_rect(&canvas,x,y,width,height,palette->desktop);
    if(!state) { return; }
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) { draw_window(state,state->stacking[i],x,y,width,height,pixels); }
}

void aero_compose_tile(const struct aero_state *state,int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels)
{
    aero_compose_base_tile(state,x,y,width,height,pixels);
    if(state) { draw_cursor(state,x,y,width,height,pixels); }
}
