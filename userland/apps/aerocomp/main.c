#include <seyrix/libc.h>
#include <seyrix/graphics.h>
#include <seyrix/ipc.h>
#include <seyrix/memory.h>
#include <limits.h>
#include "../../aero/core.h"
#include "../../aero/appearance.c"
#include "../../aero/render.c"
#include "../../aero/icons.c"
#include "../../aero/core.c"
#include "../../aero/shell.h"
#include "../../aero/shell.c"

#define AERO_DAMAGE_TILE_COLUMNS ((AERO_DISPLAY_WIDTH_MAX+AERO_TILE_WIDTH-1u)/AERO_TILE_WIDTH)
#define AERO_DAMAGE_TILE_ROWS ((AERO_DISPLAY_HEIGHT_MAX+AERO_TILE_HEIGHT-1u)/AERO_TILE_HEIGHT)
#define AERO_DAMAGE_TILE_COUNT (AERO_DAMAGE_TILE_COLUMNS*AERO_DAMAGE_TILE_ROWS)
#define AERO_DAMAGE_TILE_WORDS ((AERO_DAMAGE_TILE_COUNT+63u)/64u)
#define AERO_PERF_FRAME_BUCKETS 64u
#define AERO_DAMAGE_BATCH_TILES 2u

static const struct { const char *path,*name; uint32_t id; } registry[AERO_APP_COUNT]={
    {"/bin/aero-one","aero-one",AERO_APP_ONE},
    {"/bin/aero-two","aero-two",AERO_APP_TWO},
    {"/bin/aero-ui-demo","aero-ui-demo",AERO_APP_UI_DEMO}
};

struct aero_client {
    uint64_t channel;
    int64_t pid;
    uint32_t app_id;
    uint32_t capabilities;
    int32_t damage_x,damage_y;
    uint32_t damage_width,damage_height;
    uint32_t *resize_pixels;
    uint64_t resize_pixel_capacity_bytes;
    uint64_t damage_tiles[AERO_DAMAGE_TILE_WORDS];
    uint64_t frame_messages,frame_payload_bytes,frame_pixels,frame_receive_batches;
    uint64_t resize_frame_messages,resize_frame_pixels,resize_frame_payload_bytes;
    bool connected, registered, ready, close_requested, close_pending;
    bool damage_pending;
    bool initial_frame_pending, resize_frame_pending_presentation;
};

static struct aero_state desktop;
static struct aero_shell shell;
static struct aero_client clients[AERO_APP_COUNT];
static uint64_t desktop_damage_tiles[AERO_DAMAGE_TILE_WORDS];
static struct gfx_display display;
static uint32_t tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT];
static uint32_t *initial_frame_pixels;
static uint32_t cursor_pixels[12u*14u];
static struct ipc_message client_message_batch[IPC_DEPTH];
static uint64_t lease, output_surface, damage_surface, cursor_surface, next_window_id=1;
static bool ready_reported, fatal_error, suppress_left_release;
static int8_t client_pointer_capture=-1;
static bool legacy_mode, perf_enabled, perf_in_input, mouse_diag_enabled;
static unsigned int mouse_diag_events;

enum aero_perf_route_class {
    AERO_PERF_DESKTOP_MOVE=0,
    AERO_PERF_WINDOW_MOVE=1,
    AERO_PERF_WINDOW_DRAG=2,
    AERO_PERF_WINDOW_RESIZE=3,
    AERO_PERF_SHELL_MOVE=4,
    AERO_PERF_BUTTON=5,
    AERO_PERF_ROUTE_CLASS_COUNT=6
};

struct aero_perf_bucket {
    uint64_t events,elapsed_ns,elapsed_max_ns,presentations,pixels;
};

static struct aero_perf_bucket perf_buckets[AERO_APP_COUNT+1][2][AERO_PERF_ROUTE_CLASS_COUNT];
static uint64_t perf_mouse_events,perf_mouse_moves,perf_mouse_buttons,perf_mouse_during_client_damage;
static uint64_t perf_presentations,perf_presented_pixels,perf_input_presentations,perf_input_pixels;
static uint64_t perf_pixel_messages,perf_pixel_values,perf_client_messages;
static uint64_t perf_ipc_batches,perf_ipc_batch_max,perf_ipc_batch_max_ns;
static uint64_t perf_damage_tiles,perf_damage_batches,perf_damage_batch_max_tiles,perf_damage_batch_max_ns;
static uint64_t perf_frame_time_histogram[AERO_PERF_FRAME_BUCKETS];
static uint64_t perf_frame_time_samples,perf_frame_time_max_ns;
static uint64_t perf_clock_resolution_ns,perf_clock_tsc_hz;
static uint64_t perf_drag_input_ns,perf_drag_damage_presentations,perf_drag_damage_pixels;
static uint64_t perf_drag_input_to_present_max_ns;
static unsigned int next_damage_slot;
static void disconnect_client(unsigned int slot);
static void reap_clients(void);
static bool redraw_rect(int32_t x,int32_t y,uint32_t width,uint32_t height);
static void mark_damage_tiles(uint64_t *tiles,int32_t x,int32_t y,uint32_t width,uint32_t height,
                              uint32_t extent);

static void log_number(const char *prefix,int64_t value)
{
    (void)print(prefix); print_integer(value); (void)putchar('\n');
}

static bool release_resize_pixels(struct aero_client *client)
{
    if(!client || !client->resize_pixels) { return true; }
    if(seyrix_region_free(client->resize_pixels)<0) { return false; }
    client->resize_pixels=0;
    client->resize_pixel_capacity_bytes=0;
    return true;
}

static bool generation_is_older(uint32_t generation,uint32_t current)
{
    return generation!=current && current-generation<UINT32_C(0x80000000);
}

static uint64_t perf_clock(void)
{
    int64_t result=gfx_call(GFX_CLOCK,lease,0);
    return result>0 ? (uint64_t)result : 0;
}

static void record_perf_frame_time(uint64_t elapsed)
{
    if(!perf_enabled) { return; }
    unsigned int bucket=0;
    uint64_t upper=1;
    while(elapsed>upper && bucket+1u<AERO_PERF_FRAME_BUCKETS) { ++bucket; upper<<=1; }
    if(perf_frame_time_histogram[bucket]<UINT64_MAX) { ++perf_frame_time_histogram[bucket]; }
    if(perf_frame_time_samples<UINT64_MAX) { ++perf_frame_time_samples; }
    if(elapsed>perf_frame_time_max_ns) { perf_frame_time_max_ns=elapsed; }
}

static uint64_t perf_frame_time_percentile_upper(uint32_t percent)
{
    if(!perf_frame_time_samples || !percent || percent>100u) { return 0; }
    if(!perf_clock_tsc_hz) { return UINT64_MAX; }
    uint64_t rank=(perf_frame_time_samples/100u)*percent+
        ((perf_frame_time_samples%100u)*percent+99u)/100u;
    uint64_t cumulative=0;
    for(unsigned int bucket=0;bucket<AERO_PERF_FRAME_BUCKETS;++bucket) {
        uint64_t count=perf_frame_time_histogram[bucket];
        cumulative=UINT64_MAX-cumulative<count ? UINT64_MAX : cumulative+count;
        if(cumulative>=rank) {
            return bucket==63u ? UINT64_MAX : UINT64_C(1)<<bucket;
        }
    }
    return UINT64_MAX;
}

static unsigned int visible_window_count(void)
{
    unsigned int count=0;
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
        if(desktop.windows[i].created && !desktop.windows[i].minimized) { ++count; }
    }
    return count;
}

static uint8_t perf_route_class(const struct gfx_event *event)
{
    if(event->type==GFX_BUTTON) { return AERO_PERF_BUTTON; }
    if(!legacy_mode && (shell.mouse_capture ||
       aero_shell_hit_test(&shell,&desktop,event->x,event->y).kind!=AERO_SHELL_NONE)) {
        return AERO_PERF_SHELL_MOVE;
    }
    if(desktop.pointer_mode==AERO_POINTER_MOVE) { return AERO_PERF_WINDOW_DRAG; }
    if(desktop.pointer_mode==AERO_POINTER_RESIZE) { return AERO_PERF_WINDOW_RESIZE; }
    return aero_hit_test(&desktop,event->x,event->y)>=0 ?
        AERO_PERF_WINDOW_MOVE : AERO_PERF_DESKTOP_MOVE;
}

static void emit_perf_summary(void)
{
    static const char *const classes[AERO_PERF_ROUTE_CLASS_COUNT]={
        "desktop_move","window_move","window_drag","window_resize","shell_move","button"};
    if(!perf_enabled) { return; }
    puts("AERO_PERF_SUMMARY_BEGIN");
    log_number("AERO_PERF_MOUSE_EVENTS ",perf_mouse_events);
    log_number("AERO_PERF_MOUSE_MOVES ",perf_mouse_moves);
    log_number("AERO_PERF_MOUSE_BUTTONS ",perf_mouse_buttons);
    log_number("AERO_PERF_MOUSE_DURING_CLIENT_DAMAGE ",perf_mouse_during_client_damage);
    log_number("AERO_PERF_PRESENTATIONS ",perf_presentations);
    log_number("AERO_PERF_PRESENTED_PIXELS ",perf_presented_pixels);
    log_number("AERO_PERF_INPUT_PRESENTATIONS ",perf_input_presentations);
    log_number("AERO_PERF_INPUT_PIXELS ",perf_input_pixels);
    log_number("AERO_PERF_CLIENT_MESSAGES ",perf_client_messages);
    log_number("AERO_PERF_PIXEL_MESSAGES ",perf_pixel_messages);
    log_number("AERO_PERF_PIXEL_VALUES ",perf_pixel_values);
    log_number("AERO_PERF_IPC_BATCHES ",perf_ipc_batches);
    log_number("AERO_PERF_IPC_BATCH_MAX ",perf_ipc_batch_max);
    log_number("AERO_PERF_IPC_BATCH_MAX_NS ",perf_ipc_batch_max_ns);
    log_number("AERO_PERF_DAMAGE_TILES ",perf_damage_tiles);
    log_number("AERO_PERF_DAMAGE_BATCHES ",perf_damage_batches);
    log_number("AERO_PERF_DAMAGE_BATCH_MAX_TILES ",perf_damage_batch_max_tiles);
    log_number("AERO_PERF_DAMAGE_BATCH_MAX_NS ",perf_damage_batch_max_ns);
    log_number("AERO_PERF_REGION_PRESENT_SAMPLES ",perf_frame_time_samples);
    log_number("AERO_PERF_REGION_PRESENT_P50_UPPER_NS ",perf_frame_time_percentile_upper(50u));
    log_number("AERO_PERF_REGION_PRESENT_P95_UPPER_NS ",perf_frame_time_percentile_upper(95u));
    log_number("AERO_PERF_REGION_PRESENT_MAX_NS ",perf_frame_time_max_ns);
    log_number("AERO_PERF_REGION_CLOCK_RESOLUTION_NS ",perf_clock_resolution_ns);
    log_number("AERO_PERF_REGION_TSC_HZ ",perf_clock_tsc_hz);
    log_number("AERO_PERF_DRAG_DAMAGE_PRESENTATIONS ",perf_drag_damage_presentations);
    log_number("AERO_PERF_DRAG_DAMAGE_PIXELS ",perf_drag_damage_pixels);
    log_number("AERO_PERF_DRAG_INPUT_TO_PRESENT_MAX_NS ",perf_drag_input_to_present_max_ns);
    int64_t written_bytes=gfx_present_bytes(lease);
    if(written_bytes>=0) { log_number("AERO_PERF_FRAMEBUFFER_BYTES_WRITTEN ",written_bytes); }
    for(unsigned int windows=0;windows<=AERO_APP_COUNT;++windows) {
        for(unsigned int appearance=0;appearance<2;++appearance) {
            for(unsigned int route=0;route<AERO_PERF_ROUTE_CLASS_COUNT;++route) {
                const struct aero_perf_bucket *bucket=&perf_buckets[windows][appearance][route];
                if(!bucket->events) { continue; }
                (void)print("AERO_PERF_BUCKET windows="); print_integer(windows);
                (void)print(" appearance="); print(appearance ? "dark" : "light");
                (void)print(" route="); print(classes[route]);
                (void)print(" events="); print_integer(bucket->events);
                (void)print(" elapsed_ns="); print_integer(bucket->elapsed_ns);
                (void)print(" max_ns="); print_integer(bucket->elapsed_max_ns);
                (void)print(" presentations="); print_integer(bucket->presentations);
                (void)print(" pixels="); print_integer(bucket->pixels);
                (void)putchar('\n');
            }
        }
    }
    struct gfx_diagnostics diagnostics;
    if(gfx_call(GFX_DIAGNOSTICS,lease,(uint64_t)&diagnostics)==0) {
        log_number("AERO_PERF_QUEUE_PEAK ",diagnostics.queue_peak);
        log_number("AERO_PERF_EVENT_AGE_MAX_NS ",diagnostics.event_age_max_ns);
        log_number("AERO_PERF_COALESCED_MOVES ",diagnostics.coalesced);
        log_number("AERO_PERF_QUEUE_DROPS ",diagnostics.dropped);
        log_number("AERO_PERF_REPORT_INTERVALS ",diagnostics.report_intervals);
        log_number("AERO_PERF_PRESENT_MAX_NS ",diagnostics.present_max_ns);
        log_number("AERO_PERF_RENDER_MAX_NS ",diagnostics.render_max_ns);
        log_number("AERO_PERF_CLOCK_PERIOD_NS ",diagnostics.clock_period_ns);
    }
    struct gfx_latency_diagnostics latency;
    if(gfx_call(GFX_LATENCY_DIAGNOSTICS,lease,(uint64_t)&latency)==0) {
        log_number("AERO_PERF_TSC_HZ ",latency.tsc_hz);
        log_number("AERO_PERF_INPUT_QUEUE_P95_NS ",latency.stages[GFX_STAGE_AGE].p95_upper_ns);
        log_number("AERO_PERF_WAKE_P95_NS ",latency.stages[GFX_STAGE_WAKE].p95_upper_ns);
        log_number("AERO_PERF_RECEIVE_P95_NS ",latency.stages[GFX_STAGE_RECEIVE].p95_upper_ns);
        log_number("AERO_PERF_PROCESS_P95_NS ",latency.stages[GFX_STAGE_CURSOR].p95_upper_ns);
        log_number("AERO_PERF_INPUT_TO_CURSOR_MAX_NS ",latency.stages[GFX_STAGE_CURSOR].max_ns);
        log_number("AERO_PERF_RENDER_P50_UPPER_NS ",latency.stages[GFX_STAGE_RENDER].p50_upper_ns);
        log_number("AERO_PERF_RENDER_P95_UPPER_NS ",latency.stages[GFX_STAGE_RENDER].p95_upper_ns);
        log_number("AERO_PERF_RENDER_MAX_NS ",latency.stages[GFX_STAGE_RENDER].max_ns);
        log_number("AERO_PERF_COPY_P95_NS ",latency.stages[GFX_STAGE_COPY].p95_upper_ns);
        log_number("AERO_PERF_COPY_MAX_NS ",latency.stages[GFX_STAGE_COPY].max_ns);
        log_number("AERO_PERF_PRESENT_P95_NS ",latency.stages[GFX_STAGE_PRESENT].p95_upper_ns);
        log_number("AERO_PERF_PRESENT_MAX_NS ",latency.stages[GFX_STAGE_PRESENT].max_ns);
    }
    puts("AERO_PERF_SUMMARY_END");
}

static bool compose_region(int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(legacy_mode) { aero_compose_tile(&desktop,x,y,width,height,pixels); }
    else {
        aero_compose_base_tile(&desktop,x,y,width,height,pixels);
        aero_shell_compose_tile(&shell,&desktop,x,y,width,height,pixels);
        aero_compose_cursor_tile(&desktop,x,y,width,height,pixels);
    }
    return true;
}

static bool present_region(int32_t x,int32_t y,uint32_t width,uint32_t height,
                           uint32_t *pixels,uint64_t surface)
{
    uint64_t frame_start=perf_enabled ? perf_clock() : 0;
    uint64_t render_start=frame_start;
    if(!compose_region(x,y,width,height,pixels)) { return false; }
    if(perf_enabled && render_start) {
        uint64_t render_end=perf_clock();
        if(render_end>=render_start) { (void)gfx_call(GFX_RENDER_TIME,lease,render_end-render_start); }
    }
    if(gfx_present(lease,surface,x,y)<0) { fatal_error=true; return false; }
    uint64_t area=(uint64_t)width*height;
    if(perf_enabled) {
        ++perf_presentations;
        perf_presented_pixels+=area;
        if(perf_in_input) {
            ++perf_input_presentations;
            perf_input_pixels+=area;
        }
        uint64_t frame_end=perf_clock();
        if(frame_start && frame_end>=frame_start) { record_perf_frame_time(frame_end-frame_start); }
        if(desktop.pointer_mode==AERO_POINTER_MOVE && perf_drag_input_ns) {
            if(perf_drag_damage_presentations<UINT64_MAX) { ++perf_drag_damage_presentations; }
            perf_drag_damage_pixels=UINT64_MAX-perf_drag_damage_pixels<area ?
                UINT64_MAX : perf_drag_damage_pixels+area;
            uint64_t elapsed=frame_end>=perf_drag_input_ns ? frame_end-perf_drag_input_ns : 0;
            if(elapsed>perf_drag_input_to_present_max_ns) { perf_drag_input_to_present_max_ns=elapsed; }
        }
    }
    return true;
}

static bool present_tile(int32_t x,int32_t y)
{ return present_region(x,y,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile,output_surface); }

static bool present_damage_pair(int32_t x,int32_t y)
{ return present_region(x,y,AERO_DAMAGE_BATCH_TILES*AERO_TILE_WIDTH,AERO_TILE_HEIGHT,
                        initial_frame_pixels,damage_surface); }

static bool present_complete_window_frame(unsigned int slot,bool resized)
{
    if(slot>=AERO_APP_COUNT || (resized ? !clients[slot].resize_frame_pending_presentation :
                                           !clients[slot].initial_frame_pending)) { return true; }
    struct aero_client *client=&clients[slot];
    struct aero_rect bounds;
    if(!aero_window_damage_bounds(&desktop,slot,&bounds) ||
       bounds.width>AERO_COMPOSE_WIDTH_MAX || bounds.height>AERO_COMPOSE_HEIGHT_MAX) {
        if(resized) { client->resize_frame_pending_presentation=false; }
        else { client->initial_frame_pending=false; }
        return false;
    }
    struct gfx_surface surface={.buffer=(uint64_t)initial_frame_pixels,
        .width=bounds.width,.height=bounds.height,.stride=bounds.width*4u,.format=GFX_XRGB8888};
    int64_t created=gfx_create_frame(lease,&surface);
    if(created<=0) { fatal_error=true; return false; }
    uint64_t surface_handle=(uint64_t)created;
    if(!resized) { (void)print("AERO_INITIAL_COMPOSE_BEGIN id="); print_integer(client->app_id); (void)putchar('\n'); }
    uint64_t render_started=perf_enabled ? perf_clock() : 0;
    aero_compose_base_tile(&desktop,bounds.x,bounds.y,bounds.width,bounds.height,initial_frame_pixels);
    if(!legacy_mode) {
        aero_shell_compose_tile(&shell,&desktop,bounds.x,bounds.y,bounds.width,bounds.height,initial_frame_pixels);
    }
    aero_compose_cursor_tile(&desktop,bounds.x,bounds.y,bounds.width,bounds.height,initial_frame_pixels);
    uint64_t render_ended=perf_enabled ? perf_clock() : 0;
    if(perf_enabled && render_started && render_ended>=render_started) {
        (void)gfx_call(GFX_RENDER_TIME,lease,render_ended-render_started);
    }
    if(!resized) {
        (void)print("AERO_INITIAL_COMPOSE_COMPLETE id="); print_integer(client->app_id); (void)putchar('\n');
        (void)print("AERO_INITIAL_PRESENT_BEGIN id="); print_integer(client->app_id); (void)putchar('\n');
    }
    int64_t presented=gfx_present(lease,surface_handle,bounds.x,bounds.y);
    uint64_t frame_ended=perf_enabled ? perf_clock() : 0;
    if(perf_enabled && render_started && frame_ended>=render_started) {
        record_perf_frame_time(frame_ended-render_started);
    }
    int64_t destroyed=gfx_destroy(lease,surface_handle);
    if(presented<0 || destroyed<0) {
        fatal_error=true;
        return false;
    }
    if(!resized) { (void)print("AERO_INITIAL_PRESENT_COMPLETE id="); print_integer(client->app_id); (void)putchar('\n'); }
    uint64_t pixels=(uint64_t)bounds.width*bounds.height;
    if(perf_enabled) {
        ++perf_presentations; perf_presented_pixels+=pixels;
    }
    if(resized) { client->resize_frame_pending_presentation=false; }
    else { client->initial_frame_pending=false; }
    client->damage_pending=false; client->damage_width=client->damage_height=0;
    memset(client->damage_tiles,0,sizeof(client->damage_tiles));
    if(resized) {
        (void)print("AERO_RESIZE_FRAME_PRESENTED id="); print_integer(client->app_id);
        (void)print(" generation="); print_integer(desktop.windows[slot].frame_generation);
        (void)print(" presentations=1 surface_pixels="); print_integer((int64_t)pixels);
        (void)putchar('\n');
    } else {
        (void)print("AERO_FRAME_PRESENTED id="); print_integer(client->app_id);
        (void)print(" presentations=1 surface_pixels="); print_integer((int64_t)pixels);
        (void)print(" buffer_capacity_pixels=");
        print_integer((int64_t)((uint64_t)AERO_COMPOSE_WIDTH_MAX*AERO_COMPOSE_HEIGHT_MAX));
        (void)print(" messages="); print_integer(client->frame_messages);
        (void)print(" receive_batches="); print_integer(client->frame_receive_batches);
        (void)print(" payload_bytes="); print_integer(client->frame_payload_bytes);
        (void)print(" pixels="); print_integer(client->frame_pixels); (void)putchar('\n');
    }
    return true;
}

static bool present_initial_frame(unsigned int slot)
{ return present_complete_window_frame(slot,false); }

static bool present_resize_frame(unsigned int slot)
{ return present_complete_window_frame(slot,true); }

static bool present_cursor_damage(int32_t x,int32_t y,bool overlay)
{
    int32_t left=x-1,top=y-1;
    uint64_t frame_start=perf_enabled ? perf_clock() : 0;
    uint64_t render_start=frame_start;
    aero_compose_base_tile(&desktop,left,top,12,14,cursor_pixels);
    if(!legacy_mode) { aero_shell_compose_tile(&shell,&desktop,left,top,12,14,cursor_pixels); }
    if(perf_enabled && render_start) {
        uint64_t render_end=perf_clock();
        if(render_end>=render_start) { (void)gfx_call(GFX_RENDER_TIME,lease,render_end-render_start); }
    }
    if(gfx_present(lease,cursor_surface,left,top)<0) { fatal_error=true; return false; }
    uint64_t frame_end=perf_enabled ? perf_clock() : 0;
    if(perf_enabled && frame_start && frame_end>=frame_start) { record_perf_frame_time(frame_end-frame_start); }
    if(perf_enabled) {
        ++perf_presentations; perf_presented_pixels+=12u*14u;
        if(perf_in_input) { ++perf_input_presentations; perf_input_pixels+=12u*14u; }
    }
    if(overlay && !legacy_mode) {
        frame_start=perf_enabled ? perf_clock() : 0;
        aero_compose_cursor_tile(&desktop,left,top,12,14,cursor_pixels);
        if(gfx_present(lease,cursor_surface,left,top)<0) { fatal_error=true; return false; }
        frame_end=perf_enabled ? perf_clock() : 0;
        if(perf_enabled && frame_start && frame_end>=frame_start) { record_perf_frame_time(frame_end-frame_start); }
        if(perf_enabled) {
            ++perf_presentations; perf_presented_pixels+=12u*14u;
            if(perf_in_input) { ++perf_input_presentations; perf_input_pixels+=12u*14u; }
        }
    }
    return true;
}

static void redraw_cursor_damage(int32_t x,int32_t y,bool overlay)
{
    if(legacy_mode) { (void)redraw_rect(x-1,y-1,12,14); }
    else { (void)present_cursor_damage(x,y,overlay); }
}

static bool redraw_rect_internal(int32_t x,int32_t y,uint32_t width,uint32_t height,bool include_shadow)
{
    if(!width || !height) { return true; }
    uint32_t extent=include_shadow && !legacy_mode ? aero_metrics_for(desktop.ui_scale)->shadow_extent : 0u;
    int64_t left=x,top=y,right=(int64_t)x+width,bottom=(int64_t)y+height;
    left-=extent; top-=extent; right+=extent; bottom+=extent;
    if(left<0) { left=0; } if(top<0) { top=0; }
    if(right>(int64_t)desktop.display_width) { right=desktop.display_width; }
    if(bottom>(int64_t)desktop.display_height) { bottom=desktop.display_height; }
    if(left>=right || top>=bottom) { return true; }
    uint64_t first_x=((uint64_t)left/AERO_TILE_WIDTH)*AERO_TILE_WIDTH;
    uint64_t first_y=((uint64_t)top/AERO_TILE_HEIGHT)*AERO_TILE_HEIGHT;
    for(uint64_t row=first_y;row<(uint64_t)bottom;row+=AERO_TILE_HEIGHT) {
        for(uint64_t column=first_x;column<(uint64_t)right;column+=AERO_TILE_WIDTH) {
            if(!present_tile((int32_t)column,(int32_t)row)) { return false; }
        }
    }
    return true;
}

static bool redraw_rect(int32_t x,int32_t y,uint32_t width,uint32_t height)
{ return redraw_rect_internal(x,y,width,height,true); }

static bool redraw_window(unsigned int slot)
{
    struct aero_rect bounds;
    if(!aero_window_bounds(&desktop,slot,&bounds)) { return true; }
    return redraw_rect(bounds.x,bounds.y,bounds.width,bounds.height);
}

static bool queue_client_span_damage(unsigned int slot,uint32_t offset,uint32_t count)
{
    if(slot>=AERO_APP_COUNT || !count || !desktop.windows[slot].created) { return true; }
    const struct aero_window *window=&desktop.windows[slot];
    /* The initial buffer stays hidden until READY and is presented as one
     * complete region. Its uploaded spans need no damage-tile work. */
    if(!window->ready) { return true; }
    struct aero_rect bounds;
    if(!aero_window_bounds(&desktop,slot,&bounds) || !window->pixel_width || !window->pixel_height) { return true; }
    const struct aero_metrics *metrics=aero_metrics_for(desktop.ui_scale);
    uint32_t frame_width=2u*metrics->window_frame_x;
    uint32_t frame_height=metrics->window_title_height+metrics->window_frame_bottom;
    uint32_t destination_width=bounds.width-frame_width;
    uint32_t destination_height=bounds.height-frame_height;
    uint32_t total=(uint32_t)window->pixel_width*window->pixel_height;
    if(offset>=total || count>total-offset) { return false; }
    uint32_t first_row=offset/window->pixel_width;
    uint32_t first_column=offset%window->pixel_width;
    uint32_t last_offset=offset+count-1;
    uint32_t last_row=last_offset/window->pixel_width;
    uint32_t last_column=last_offset%window->pixel_width;
    int64_t left=(int64_t)first_column*destination_width/window->pixel_width;
    int64_t top=(int64_t)first_row*destination_height/window->pixel_height;
    int64_t right=((int64_t)last_column+1)*destination_width/window->pixel_width;
    int64_t bottom=((int64_t)last_row+1)*destination_height/window->pixel_height;
    if(right<=left) { right=left+1; }
    if(bottom<=top) { bottom=top+1; }
    int32_t damage_x=bounds.x+(int32_t)metrics->window_frame_x+(int32_t)left;
    int32_t damage_y=bounds.y+(int32_t)metrics->window_title_height+(int32_t)top;
    uint32_t damage_width=(uint32_t)(right-left),damage_height=(uint32_t)(bottom-top);
    struct aero_client *client=&clients[slot];
    if(!client->damage_pending) {
        client->damage_x=damage_x; client->damage_y=damage_y;
        client->damage_width=damage_width; client->damage_height=damage_height;
        client->damage_pending=true;
    } else {
        int64_t left_edge=client->damage_x<damage_x ? client->damage_x : damage_x;
        int64_t top_edge=client->damage_y<damage_y ? client->damage_y : damage_y;
        int64_t old_right=(int64_t)client->damage_x+client->damage_width;
        int64_t new_right=(int64_t)damage_x+damage_width;
        int64_t old_bottom=(int64_t)client->damage_y+client->damage_height;
        int64_t new_bottom=(int64_t)damage_y+damage_height;
        int64_t right_edge=old_right>new_right ? old_right : new_right;
        int64_t bottom_edge=old_bottom>new_bottom ? old_bottom : new_bottom;
        client->damage_x=(int32_t)left_edge; client->damage_y=(int32_t)top_edge;
        client->damage_width=(uint32_t)(right_edge-left_edge);
        client->damage_height=(uint32_t)(bottom_edge-top_edge);
    }
    return true;
}

static void mark_damage_tiles(uint64_t *tiles,int32_t x,int32_t y,uint32_t width,uint32_t height,
                              uint32_t extent)
{
    if(!tiles || !width || !height) { return; }
    int64_t left=(int64_t)x-extent,top=(int64_t)y-extent;
    int64_t right=(int64_t)x+width+extent,bottom=(int64_t)y+height+extent;
    if(left<0) { left=0; } if(top<0) { top=0; }
    if(right>(int64_t)desktop.display_width) { right=desktop.display_width; }
    if(bottom>(int64_t)desktop.display_height) { bottom=desktop.display_height; }
    if(left<right && top<bottom) {
        uint32_t first_x=(uint32_t)left/AERO_TILE_WIDTH;
        uint32_t last_x=(uint32_t)(right-1)/AERO_TILE_WIDTH;
        uint32_t first_y=(uint32_t)top/AERO_TILE_HEIGHT;
        uint32_t last_y=(uint32_t)(bottom-1)/AERO_TILE_HEIGHT;
        for(uint32_t row=first_y;row<=last_y;++row) {
            for(uint32_t column=first_x;column<=last_x;++column) {
                uint32_t index=row*AERO_DAMAGE_TILE_COLUMNS+column;
                tiles[index/64u]|=UINT64_C(1)<<(index%64u);
            }
        }
    }
}

static void schedule_client_damage(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT || !clients[slot].damage_pending) { return; }
    struct aero_client *client=&clients[slot];
    mark_damage_tiles(client->damage_tiles,client->damage_x,client->damage_y,
        client->damage_width,client->damage_height,0);
    client->damage_pending=false; client->damage_width=client->damage_height=0;
}

static void queue_desktop_damage(int32_t x,int32_t y,uint32_t width,uint32_t height)
{
    uint32_t extent=legacy_mode ? 0u : aero_metrics_for(desktop.ui_scale)->shadow_extent;
    mark_damage_tiles(desktop_damage_tiles,x,y,width,height,extent);
}

static void queue_window_damage(unsigned int slot)
{
    struct aero_rect bounds;
    if(slot<AERO_APP_COUNT && desktop.windows[slot].ready && aero_window_bounds(&desktop,slot,&bounds)) {
        queue_desktop_damage(bounds.x,bounds.y,bounds.width,bounds.height);
    }
}

static bool damage_tiles_pending(const uint64_t *tiles)
{
    for(unsigned int word=0;word<AERO_DAMAGE_TILE_WORDS;++word) {
        if(tiles[word]) { return true; }
    }
    return false;
}

static bool any_pending_damage(void)
{
    bool pending=damage_tiles_pending(desktop_damage_tiles);
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        schedule_client_damage(slot);
        pending|=damage_tiles_pending(clients[slot].damage_tiles);
    }
    return pending;
}

static bool client_damage_pending(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        if(clients[slot].damage_pending || damage_tiles_pending(clients[slot].damage_tiles)) { return true; }
    }
    return false;
}

static bool present_next_damage(void)
{
    const unsigned int damage_sources=AERO_APP_COUNT+1u;
    for(unsigned int step=0;step<damage_sources;++step) {
        unsigned int slot=(next_damage_slot+step)%damage_sources;
        uint64_t *tiles;
        if(slot==AERO_APP_COUNT) { tiles=desktop_damage_tiles; }
        else {
            schedule_client_damage(slot);
            tiles=clients[slot].damage_tiles;
        }
        for(unsigned int word=0;word<AERO_DAMAGE_TILE_WORDS;++word) {
            uint64_t bits=tiles[word];
            if(!bits) { continue; }
            unsigned int bit=0;
            while(!(bits&(UINT64_C(1)<<bit))) { ++bit; }
            uint32_t index=word*64u+bit;
            uint32_t column=index%AERO_DAMAGE_TILE_COLUMNS,row=index/AERO_DAMAGE_TILE_COLUMNS;
            uint64_t selected_mask=UINT64_C(1)<<bit;
            bool pair=column+1u<AERO_DAMAGE_TILE_COLUMNS && bit<63u &&
                (tiles[word]&(selected_mask<<1))!=0;
            if(pair) { tiles[word]&=~(selected_mask|(selected_mask<<1)); }
            else { tiles[word]&=~selected_mask; }
            next_damage_slot=(slot+1u)%damage_sources;
            uint64_t started=perf_enabled ? perf_clock() : 0;
            int32_t x=(int32_t)(column*AERO_TILE_WIDTH),y=(int32_t)(row*AERO_TILE_HEIGHT);
            bool ok=pair ? present_damage_pair(x,y) : present_tile(x,y);
            if(perf_enabled) {
                uint64_t ended=perf_clock();
                uint64_t elapsed=started && ended>=started ? ended-started : 0;
                perf_damage_tiles+=pair ? AERO_DAMAGE_BATCH_TILES : 1u;
                ++perf_damage_batches;
                if((pair ? AERO_DAMAGE_BATCH_TILES : 1u)>perf_damage_batch_max_tiles) {
                    perf_damage_batch_max_tiles=pair ? AERO_DAMAGE_BATCH_TILES : 1u;
                }
                if(elapsed>perf_damage_batch_max_ns) { perf_damage_batch_max_ns=elapsed; }
            }
            return ok;
        }
    }
    return true;
}

static bool redraw_desktop(void)
{
    for(uint64_t y=0;y<desktop.display_height;y+=AERO_TILE_HEIGHT) {
        for(uint64_t x=0;x<desktop.display_width;x+=AERO_TILE_WIDTH) {
            if(!present_tile((int32_t)x,(int32_t)y)) { return false; }
        }
    }
    return true;
}

static void redraw_shell_chrome(void)
{
    if(legacy_mode) { return; }
    const struct aero_metrics *metrics=aero_metrics_for(desktop.ui_scale);
    (void)redraw_rect(0,0,desktop.display_width,metrics->menu_height);
    struct aero_rect dock=aero_shell_dock_rect(&desktop);
    (void)redraw_rect(dock.x,dock.y,dock.width,dock.height);
}

static void redraw_shell_transition(uint8_t previous_menu,bool previous_launcher)
{
    if(legacy_mode) { return; }
    redraw_shell_chrome();
    if(previous_menu) {
        struct aero_rect old=aero_shell_menu_rect(&desktop,previous_menu);
        (void)redraw_rect(old.x,old.y,old.width,old.height);
    }
    if(shell.menu_open) {
        struct aero_rect now=aero_shell_menu_rect(&desktop,shell.menu_open);
        (void)redraw_rect(now.x,now.y,now.width,now.height);
    }
    if(previous_launcher || shell.launcher_open) {
        struct aero_rect box=aero_shell_launcher_rect(&desktop);
        (void)redraw_rect(box.x,box.y,box.width,box.height);
    }
}

static int send_to_client(unsigned int slot,uint32_t type,const void *payload,uint32_t length)
{
    if(slot>=AERO_APP_COUNT || !clients[slot].connected || length>IPC_PAYLOAD) { return -SEYRIX_ERR_BADF; }
    struct ipc_message message={.version=IPC_VERSION,.type=type,.length=length};
    if(length) { memcpy(message.data,payload,length); }
    /* A stopped or uncooperative client cannot stall the compositor. Input is
     * bounded by the IPC queue and may be dropped when that queue is full. */
    return (int)ipc_send(clients[slot].channel,&message,IPC_NONBLOCK);
}

static void request_client_close(unsigned int slot)
{
    if(slot<AERO_APP_COUNT && clients[slot].connected && desktop.windows[slot].created) {
        clients[slot].close_requested=true;
    }
}

static void flush_client_actions(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        struct aero_client *client=&clients[slot];
        struct aero_window *window=&desktop.windows[slot];
        if(!client->connected || !window->created) { continue; }
        if(client->close_requested && !client->close_pending) {
            struct aero_close request={AERO_PROTOCOL_VERSION,0,window->id};
            int result=send_to_client(slot,AERO_MESSAGE_CLOSE_REQUEST,&request,sizeof(request));
            if(result==0) { client->close_requested=false; client->close_pending=true; }
            else if(result!=-SEYRIX_ERR_AGAIN) { disconnect_client(slot); continue; }
        }
        if(!(client->capabilities&AERO_CAP_RESIZE) || window->resize_pending ||
           (window->width==window->pixel_width && window->height==window->pixel_height)) { continue; }
        uint32_t serial=window->resize_serial+1;
        if(!serial) { serial=1; }
        struct aero_resize request;
        if(!aero_begin_resize_request(&desktop,slot,serial,&request)) { continue; }
        if(client->capabilities&AERO_CAP_RESIZE_FRAME) {
            uint64_t bytes=(uint64_t)request.width*request.height*sizeof(uint32_t);
            if(bytes>SIZE_MAX) {
                (void)aero_cancel_resize_request(&desktop,slot,serial);
                queue_window_damage(slot);
                continue;
            }
            if(client->resize_pixels && client->resize_pixel_capacity_bytes<bytes &&
               !release_resize_pixels(client)) {
                fatal_error=true;
                (void)aero_cancel_resize_request(&desktop,slot,serial);
                continue;
            }
            if(!client->resize_pixels) {
                client->resize_pixels=seyrix_region_allocate((size_t)bytes);
                if(client->resize_pixels) { client->resize_pixel_capacity_bytes=bytes; }
            }
            if(!client->resize_pixels) {
                (void)aero_cancel_resize_request(&desktop,slot,serial);
                queue_window_damage(slot);
                log_number("AERO_RESIZE_STAGE_ALLOC_FAILED id=",client->app_id);
                continue;
            }
            client->resize_frame_messages=client->resize_frame_pixels=client->resize_frame_payload_bytes=0;
        }
        int result=send_to_client(slot,AERO_MESSAGE_RESIZE,&request,sizeof(request));
        if(result==0) { continue; }
        if(result!=-SEYRIX_ERR_AGAIN && !release_resize_pixels(client)) { fatal_error=true; }
        (void)aero_cancel_resize_request(&desktop,slot,serial);
        if(result==-SEYRIX_ERR_AGAIN) { queue_window_damage(slot); }
        if(result!=-SEYRIX_ERR_AGAIN) { disconnect_client(slot); }
    }
}

static void send_focus_state(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        if(!clients[slot].connected || !desktop.windows[slot].created) { continue; }
        struct aero_focus focus={AERO_PROTOCOL_VERSION,desktop.focused==(int8_t)slot,desktop.windows[slot].id};
        (void)send_to_client(slot,AERO_MESSAGE_FOCUS,&focus,sizeof(focus));
    }
}

static void send_appearance(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT || !clients[slot].connected || !clients[slot].registered ||
       !(clients[slot].capabilities&AERO_CAP_APPEARANCE)) { return; }
    const struct aero_palette *palette=aero_palette_for(desktop.appearance);
    struct aero_appearance_update update={AERO_PROTOCOL_VERSION,desktop.appearance,0,
        palette->desktop,palette->menu,palette->window,palette->secondary,palette->text,
        palette->muted,palette->accent,palette->border};
    (void)send_to_client(slot,AERO_MESSAGE_APPEARANCE,&update,sizeof(update));
}

static void broadcast_appearance(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) { send_appearance(slot); }
}

static void toggle_appearance(void)
{
    uint8_t appearance=desktop.appearance==AERO_APPEARANCE_DARK ?
        AERO_APPEARANCE_LIGHT : AERO_APPEARANCE_DARK;
    if(aero_set_appearance(&desktop,appearance)) {
        (void)print("AERO_APPEARANCE ");
        puts(appearance==AERO_APPEARANCE_DARK ? "DARK" : "LIGHT");
        (void)redraw_desktop();
        broadcast_appearance();
    }
}

static void change_focus(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT || !desktop.windows[slot].created) { return; }
    if(!aero_focus_window(&desktop,slot)) { return; }
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) { queue_window_damage(i); }
    send_focus_state();
    redraw_shell_chrome();
}

static void sync_focus(int8_t previous_focus,uint8_t previous_top)
{
    if(previous_focus==desktop.focused && previous_top==desktop.stacking[AERO_APP_COUNT-1]) { return; }
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) { queue_window_damage(i); }
    send_focus_state();
    redraw_shell_chrome();
}

static int64_t start_client(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT) { return -SEYRIX_ERR_INVAL; }
    if(clients[slot].pid>0 || clients[slot].connected) { return clients[slot].pid; }
    (void)print("AERO_APP_ACTIVATING id="); print_integer(registry[slot].id); (void)putchar('\n');
    struct ipc_pair pair;
    int64_t error=ipc_pair_create(&pair);
    if(error<0) { return error; }
    const char *argv[]={registry[slot].name};
    int64_t pid=spawn_ipc(registry[slot].path,1,argv,pair.side[1]);
    if(pid<0) {
        (void)ipc_close(pair.side[0]); (void)ipc_close(pair.side[1]);
        return pid;
    }
    clients[slot]=(struct aero_client){.channel=pair.side[0],.pid=pid,.app_id=registry[slot].id,.connected=true};
    shell.running[slot]=1;
    (void)print("AERO_APP_LAUNCH id="); print_integer(registry[slot].id);
    (void)print(" pid="); print_integer(pid); (void)putchar('\n');
    redraw_shell_chrome();
    return pid;
}

static void disconnect_client(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT) { return; }
    if(client_pointer_capture==(int8_t)slot) { client_pointer_capture=-1; }
    struct aero_client *client=&clients[slot];
    if(!release_resize_pixels(client)) { fatal_error=true; }
    int8_t old_focus=desktop.focused; uint8_t old_top=desktop.stacking[AERO_APP_COUNT-1];
    int32_t x=0,y=0; uint32_t width=0,height=0;
    struct aero_rect bounds;
    if(aero_window_bounds(&desktop,slot,&bounds)) {
        x=bounds.x; y=bounds.y; width=bounds.width; height=bounds.height;
        aero_remove_window(&desktop,slot);
        (void)redraw_rect(x,y,width,height);
    } else if(desktop.windows[slot].created) {
        aero_remove_window(&desktop,slot);
    }
    sync_focus(old_focus,old_top);
    if(client->connected) { (void)ipc_close(client->channel); }
    client->connected=false; client->channel=0; client->registered=false; client->ready=false;
    client->damage_pending=false; client->damage_width=client->damage_height=0;
    memset(client->damage_tiles,0,sizeof(client->damage_tiles));
    client->initial_frame_pending=false; client->resize_frame_pending_presentation=false;
    if(!legacy_mode) { redraw_shell_chrome(); }
}

static void reap_clients(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        struct aero_client *client=&clients[slot];
        if(client->connected || client->pid<=0) { continue; }
        int64_t status=wait_nonblock(client->pid);
        if(status==-SEYRIX_ERR_AGAIN) { continue; }
        if(status<0) {
            log_number("AERO_APP_REAP_ERROR id=",client->app_id);
            fatal_error=true; client->pid=0; continue;
        }
        (void)print("AERO_APP_EXIT id="); print_integer(client->app_id);
        (void)print(" status="); print_integer(status); (void)putchar('\n');
        client->pid=0;
        shell.running[slot]=0;
        redraw_shell_chrome();
    }
}

static void launch_registered(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT) { return; }
    reap_clients();
    if(clients[slot].pid>0 || clients[slot].connected) {
        if(desktop.windows[slot].created) {
            if(desktop.windows[slot].minimized) {
                (void)aero_restore_window(&desktop,slot);
                for(unsigned int i=0;i<AERO_APP_COUNT;++i) { (void)redraw_window(i); }
                send_focus_state();
                redraw_shell_chrome();
            } else { change_focus(slot); }
        }
        shell.launch_failed=false;
        return;
    }
    int64_t result=start_client(slot);
    shell.launch_failed=result<0;
    if(result<0) {
        (void)print("AERO_APP_LAUNCH_FAILED id="); print_integer(registry[slot].id);
        (void)print(" error="); print_integer(result); (void)putchar('\n');
    }
}

static void disconnect_protocol_error(unsigned int slot)
{
    (void)print("AERO_PROTOCOL_ERROR id="); print_integer(slot+1); (void)putchar('\n');
    disconnect_client(slot);
}

static bool validate_control(const struct ipc_message *message,uint32_t type,uint32_t length)
{
    return message->version==IPC_VERSION && !message->reserved && message->type==type && message->length==length;
}

static void handle_client_message(unsigned int slot,const struct ipc_message *message)
{
    struct aero_client *client=&clients[slot];
    if(message->version!=IPC_VERSION || message->reserved || message->length>IPC_PAYLOAD) {
        disconnect_protocol_error(slot); return;
    }
    if(message->type==AERO_MESSAGE_REGISTER) {
        struct aero_register request;
        if(client->registered || !validate_control(message,AERO_MESSAGE_REGISTER,sizeof(request))) { disconnect_protocol_error(slot); return; }
        memcpy(&request,message->data,sizeof(request));
        if(request.version!=AERO_PROTOCOL_VERSION || (request.capabilities&~AERO_CAPABILITIES_SUPPORTED) ||
           request.app_id!=client->app_id) { disconnect_protocol_error(slot); return; }
        client->capabilities=request.capabilities;
        client->registered=true;
        struct aero_registered response={AERO_PROTOCOL_VERSION,0,client->app_id};
        if(send_to_client(slot,AERO_MESSAGE_REGISTERED,&response,sizeof(response))<0) { disconnect_protocol_error(slot); }
        return;
    }
    if(message->type==AERO_MESSAGE_APPEARANCE_QUERY) {
        struct aero_appearance_query request;
        if(!client->registered || !(client->capabilities&AERO_CAP_APPEARANCE) ||
           !validate_control(message,AERO_MESSAGE_APPEARANCE_QUERY,sizeof(request))) {
            disconnect_protocol_error(slot); return;
        }
        memcpy(&request,message->data,sizeof(request));
        if(request.version!=AERO_PROTOCOL_VERSION || request.reserved) {
            disconnect_protocol_error(slot); return;
        }
        send_appearance(slot);
        return;
    }
    if(message->type==AERO_MESSAGE_TITLE) {
        struct aero_title request;
        if(!client->registered || !(client->capabilities&AERO_CAP_TITLE) ||
           !desktop.windows[slot].created ||
           !validate_control(message,AERO_MESSAGE_TITLE,sizeof(request))) {
            disconnect_protocol_error(slot); return;
        }
        memcpy(&request,message->data,sizeof(request));
        if(request.version!=AERO_PROTOCOL_VERSION || request.length>AERO_TITLE_MAX ||
           request.window_id!=desktop.windows[slot].id || request.text[request.length]!=0) {
            disconnect_protocol_error(slot); return;
        }
        for(uint16_t i=request.length;i<AERO_TITLE_MAX;++i) {
            if(request.text[i+1u]!=0) { disconnect_protocol_error(slot); return; }
        }
        if(!aero_set_window_title(&desktop,slot,request.text,request.length)) {
            disconnect_protocol_error(slot); return;
        }
        queue_window_damage(slot);
        return;
    }
    if(message->type==AERO_MESSAGE_CREATE) {
        struct aero_create request;
        if(!client->registered || desktop.windows[slot].created ||
           !validate_control(message,AERO_MESSAGE_CREATE,sizeof(request))) { disconnect_protocol_error(slot); return; }
        memcpy(&request,message->data,sizeof(request));
        if(request.version!=AERO_PROTOCOL_VERSION || request.reserved || next_window_id>UINT32_MAX || !next_window_id ||
           !aero_create_window(&desktop,slot,(uint32_t)next_window_id,request.width,request.height)) {
            disconnect_protocol_error(slot); return;
        }
        uint32_t id=(uint32_t)next_window_id++;
        bool focused=!legacy_mode || desktop.focused<0 || slot==AERO_APP_TWO-1;
        if(focused) {
            (void)aero_focus_window(&desktop,slot);
            for(unsigned int i=0;i<AERO_APP_COUNT;++i) { queue_window_damage(i); }
        } else { queue_window_damage(slot); }
        struct aero_created response={AERO_PROTOCOL_VERSION,0,id};
        if(send_to_client(slot,AERO_MESSAGE_CREATED,&response,sizeof(response))<0) { disconnect_protocol_error(slot); return; }
        if(focused) { send_focus_state(); }
        return;
    }
    if(message->type==AERO_MESSAGE_PIXELS || message->type==AERO_MESSAGE_PIXEL_RUNS) {
        bool runs=message->type==AERO_MESSAGE_PIXEL_RUNS;
        if(runs && !(client->capabilities&AERO_CAP_PIXEL_RUNS)) { disconnect_protocol_error(slot); return; }
        if(message->length<AERO_PIXEL_HEADER_SIZE) { disconnect_protocol_error(slot); return; }
        struct aero_pixel_update update; uint32_t pixel_count; bool staged=false;
        memcpy(&update,message->data,sizeof(update));
        struct aero_window *window=&desktop.windows[slot];
        uint32_t generation=(uint32_t)update.generation_low|((uint32_t)update.generation_high<<16);
        if(client->capabilities&AERO_CAP_RESIZE_FRAME) {
            if(window->resize_pending && window->resize_ack_received && generation==window->resize_serial) {
                if(!client->resize_pixels ||
                   !aero_apply_resize_frame_pixels(&desktop,slot,message,client->resize_pixels)) {
                    disconnect_protocol_error(slot); return;
                }
                staged=true;
            } else if(generation!=window->frame_generation) {
                if(generation_is_older(generation,window->frame_generation)) { return; }
                disconnect_protocol_error(slot); return;
            } else if(!aero_apply_pixel_message(&desktop,slot,message)) {
                disconnect_protocol_error(slot); return;
            }
        } else if(!aero_apply_pixel_message(&desktop,slot,message)) {
            disconnect_protocol_error(slot); return;
        }
        pixel_count=update.count;
        if(runs) {
            pixel_count=0;
            for(uint32_t index=0;index<update.count;++index) {
                struct aero_pixel_run run;
                memcpy(&run,message->data+AERO_PIXEL_HEADER_SIZE+index*sizeof(run),sizeof(run));
                if(run.length>UINT32_MAX-pixel_count) { disconnect_protocol_error(slot); return; }
                pixel_count+=run.length;
            }
        }
        if(client->frame_messages<UINT64_MAX) { ++client->frame_messages; }
        if(client->frame_payload_bytes<=UINT64_MAX-message->length) { client->frame_payload_bytes+=message->length; }
        if(client->frame_pixels<=UINT64_MAX-pixel_count) { client->frame_pixels+=pixel_count; }
        if(staged) {
            if(client->resize_frame_messages<UINT64_MAX) { ++client->resize_frame_messages; }
            if(client->resize_frame_pixels<=UINT64_MAX-pixel_count) { client->resize_frame_pixels+=pixel_count; }
            if(client->resize_frame_payload_bytes<=UINT64_MAX-message->length) {
                client->resize_frame_payload_bytes+=message->length;
            }
        }
        if(perf_enabled) { ++perf_pixel_messages; perf_pixel_values+=pixel_count; }
        if(!staged && !queue_client_span_damage(slot,update.offset,pixel_count)) { disconnect_protocol_error(slot); }
        return;
    }
    if(message->type==AERO_MESSAGE_READY) {
        struct aero_ready ready;
        if(client->ready || !validate_control(message,AERO_MESSAGE_READY,sizeof(ready)) ||
           !desktop.windows[slot].created) { disconnect_protocol_error(slot); return; }
        memcpy(&ready,message->data,sizeof(ready));
        if(ready.version!=AERO_PROTOCOL_VERSION || ready.reserved || ready.window_id!=desktop.windows[slot].id ||
           !aero_initial_frame_complete(&desktop,slot)) { disconnect_protocol_error(slot); return; }
        client->ready=true; desktop.windows[slot].ready=true;
        client->initial_frame_pending=true;
        (void)print("AERO_FRAME_READY id="); print_integer(client->app_id);
        (void)print(" messages="); print_integer(client->frame_messages);
        (void)print(" payload_bytes="); print_integer(client->frame_payload_bytes);
        (void)print(" pixels="); print_integer(client->frame_pixels); (void)putchar('\n');
        (void)print("AERO_APP_READY id="); print_integer(client->app_id); (void)putchar('\n');
        if(legacy_mode && !ready_reported && clients[0].ready && clients[1].ready) {
            puts("AERO_COMPOSITOR_READY"); ready_reported=true;
        }
        return;
    }
    if(message->type==AERO_MESSAGE_CLOSE_REQUEST) {
        struct aero_close request;
        if(!validate_control(message,AERO_MESSAGE_CLOSE_REQUEST,sizeof(request)) || !desktop.windows[slot].created) { disconnect_protocol_error(slot); return; }
        memcpy(&request,message->data,sizeof(request));
        if(request.version!=AERO_PROTOCOL_VERSION || request.reserved || request.window_id!=desktop.windows[slot].id) { disconnect_protocol_error(slot); return; }
        struct aero_rect bounds;
        bool visible=aero_window_bounds(&desktop,slot,&bounds);
        int8_t old_focus=desktop.focused; uint8_t old_top=desktop.stacking[AERO_APP_COUNT-1];
        aero_remove_window(&desktop,slot);
        if(visible) { queue_desktop_damage(bounds.x,bounds.y,bounds.width,bounds.height); }
        sync_focus(old_focus,old_top);
        struct aero_close ack={AERO_PROTOCOL_VERSION,0,request.window_id};
        if(send_to_client(slot,AERO_MESSAGE_CLOSED,&ack,sizeof(ack))<0) { disconnect_client(slot); }
        return;
    }
    if(message->type==AERO_MESSAGE_CLOSED) {
        struct aero_close response;
        if(!client->close_pending || !validate_control(message,AERO_MESSAGE_CLOSED,sizeof(response)) ||
           !desktop.windows[slot].created) { disconnect_protocol_error(slot); return; }
        memcpy(&response,message->data,sizeof(response));
        if(response.version!=AERO_PROTOCOL_VERSION || response.reserved ||
           response.window_id!=desktop.windows[slot].id) { disconnect_protocol_error(slot); return; }
        struct aero_rect bounds;
        bool visible=aero_window_bounds(&desktop,slot,&bounds);
        int8_t old_focus=desktop.focused; uint8_t old_top=desktop.stacking[AERO_APP_COUNT-1];
        client->close_pending=false;
        aero_remove_window(&desktop,slot);
        if(visible) { queue_desktop_damage(bounds.x,bounds.y,bounds.width,bounds.height); }
        sync_focus(old_focus,old_top);
        return;
    }
    if(message->type==AERO_MESSAGE_RESIZE_ACK) {
        bool transactional=(client->capabilities&AERO_CAP_RESIZE_FRAME)!=0;
        if(!(client->capabilities&AERO_CAP_RESIZE) ||
           !(transactional ? aero_apply_resize_ack_frame(&desktop,slot,message) :
                             aero_apply_resize_ack(&desktop,slot,message))) {
            disconnect_protocol_error(slot); return;
        }
        if(!transactional) { queue_window_damage(slot); }
        return;
    }
    if(message->type==AERO_MESSAGE_RESIZE_FRAME_READY) {
        if(!(client->capabilities&AERO_CAP_RESIZE_FRAME)) { disconnect_protocol_error(slot); return; }
        enum aero_resize_frame_result result=aero_commit_resize_frame(&desktop,slot,message,client->resize_pixels);
        if(result==AERO_RESIZE_FRAME_INVALID) { disconnect_protocol_error(slot); return; }
        if(result==AERO_RESIZE_FRAME_DUPLICATE) { return; }
        if(!release_resize_pixels(client)) { fatal_error=true; }
        (void)print("AERO_RESIZE_FRAME_COMMITTED id="); print_integer(client->app_id);
        (void)print(" generation="); print_integer(desktop.windows[slot].frame_generation);
        (void)print(" width="); print_integer(desktop.windows[slot].pixel_width);
        (void)print(" height="); print_integer(desktop.windows[slot].pixel_height);
        (void)print(" messages="); print_integer((int64_t)client->resize_frame_messages);
        (void)print(" pixels="); print_integer((int64_t)client->resize_frame_pixels); (void)putchar('\n');
        client->resize_frame_pending_presentation=true;
        return;
    }
    if(message->type==AERO_MESSAGE_RESIZE_REJECT) {
        struct aero_resize reject;
        if(!(client->capabilities&AERO_CAP_RESIZE_REJECT) ||
           !validate_control(message,AERO_MESSAGE_RESIZE_REJECT,sizeof(reject))) {
            disconnect_protocol_error(slot); return;
        }
        memcpy(&reject,message->data,sizeof(reject));
        struct aero_window *window=&desktop.windows[slot];
        if(reject.version!=AERO_PROTOCOL_VERSION || reject.reserved ||
           reject.window_id!=window->id || !window->resize_pending ||
           reject.serial!=window->resize_serial || reject.width!=window->resize_width ||
           reject.height!=window->resize_height ||
           ((client->capabilities&AERO_CAP_RESIZE_FRAME) && window->resize_ack_received) ||
           !aero_cancel_resize_request(&desktop,slot,reject.serial)) {
            disconnect_protocol_error(slot); return;
        }
        if(!release_resize_pixels(client)) { fatal_error=true; }
        queue_window_damage(slot);
        return;
    }
    disconnect_protocol_error(slot);
}

static void receive_client(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT || !clients[slot].connected) { return; }
    uint64_t batch_start=perf_enabled ? perf_clock() : 0;
    int64_t received=ipc_receive_batch(clients[slot].channel,client_message_batch,IPC_DEPTH,IPC_NONBLOCK);
    if(received==-SEYRIX_ERR_AGAIN) { return; }
    if(received==-SEYRIX_ERR_PIPE) { disconnect_client(slot); return; }
    if(received<0 || received>IPC_DEPTH) { disconnect_protocol_error(slot); return; }
    unsigned int batch_messages=(unsigned int)received;
    bool pixel_batch=false;
    for(unsigned int index=0;index<batch_messages && clients[slot].connected;++index) {
        if(perf_enabled) { ++perf_client_messages; }
        if(client_message_batch[index].type==AERO_MESSAGE_PIXELS ||
           client_message_batch[index].type==AERO_MESSAGE_PIXEL_RUNS) { pixel_batch=true; }
        handle_client_message(slot,&client_message_batch[index]);
    }
    if(pixel_batch && clients[slot].frame_receive_batches<UINT64_MAX) { ++clients[slot].frame_receive_batches; }
    schedule_client_damage(slot);
    if(perf_enabled && batch_messages) {
        uint64_t end=perf_clock();
        uint64_t elapsed=batch_start && end>=batch_start ? end-batch_start : 0;
        ++perf_ipc_batches;
        if(batch_messages>perf_ipc_batch_max) { perf_ipc_batch_max=batch_messages; }
        if(elapsed>perf_ipc_batch_max_ns) { perf_ipc_batch_max_ns=elapsed; }
    }
}

static void shell_menu_action(unsigned int menu,unsigned int item)
{
    shell.launch_failed=false;
    if(menu==AERO_MENU_SYSTEM) {
        if(item==0) { shell.launcher_open=true; shell.launcher_selected=0; shell.launch_failed=false; }
        else if(item==1) {
            desktop.focused=-1;
            for(unsigned int i=0;i<AERO_APP_COUNT;++i) { (void)redraw_window(i); }
            send_focus_state();
        } else if(item==2) {
            shell.quitting=true;
            for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
                if(desktop.windows[i].created) { request_client_close(i); }
                else if(clients[i].connected) { disconnect_client(i); }
            }
        } else if(item==3) { toggle_appearance(); }
    } else if(menu==AERO_MENU_APP) {
        if(item<2) { launch_registered(item); }
        else if(item==2 && desktop.focused>=0) { request_client_close((unsigned int)desktop.focused); }
    } else if(menu==AERO_MENU_WINDOW) {
        if(item==0 && desktop.focused>=0) {
            unsigned int slot=(unsigned int)desktop.focused;
            struct aero_rect old;
            if(aero_window_bounds(&desktop,slot,&old) && aero_minimize_window(&desktop,slot)) {
                (void)redraw_rect(old.x,old.y,old.width,old.height);
                send_focus_state(); redraw_shell_chrome();
            }
        } else if(item==1) {
            int slot=aero_restore_minimized(&desktop);
            if(slot>=0) {
                for(unsigned int i=0;i<AERO_APP_COUNT;++i) { (void)redraw_window(i); }
                send_focus_state(); redraw_shell_chrome();
            }
        } else if(item==2) {
            int slot=aero_next_focus(&desktop);
            if(slot>=0) { change_focus((unsigned int)slot); }
        }
    }
}

static void shell_press(int32_t x,int32_t y)
{
    uint8_t old_menu=shell.menu_open;
    bool old_launcher=shell.launcher_open;
    struct aero_shell_request request=aero_shell_click(&shell,&desktop,x,y);
    if(request.kind==AERO_SHELL_REQUEST_LAUNCH) {
        launch_registered(request.index);
        if(old_launcher && !shell.launch_failed) { shell.launcher_open=false; }
        if(shell.launch_failed) { shell.launcher_open=true; shell.launcher_selected=(int8_t)request.index; }
    } else if(request.kind==AERO_SHELL_REQUEST_MENU) {
        shell_menu_action(request.menu,request.index);
        if(shell.launch_failed && request.menu==AERO_MENU_APP && request.index<2) {
            shell.launcher_open=true; shell.launcher_selected=(int8_t)request.index;
        }
    } else if(request.kind==AERO_SHELL_REQUEST_APPEARANCE) {
        toggle_appearance();
    }
    redraw_shell_transition(old_menu,old_launcher);
}

static void shell_hover(int32_t x,int32_t y)
{
    int8_t old_dock=shell.dock_hover,old_menu=shell.menu_hover;
    struct aero_shell_hit hit=aero_shell_hit_test(&shell,&desktop,x,y);
    (void)aero_shell_set_hover(&shell,&desktop,x,y);
    if(old_dock!=shell.dock_hover) {
        struct aero_rect bounds=aero_shell_dock_rect(&desktop);
        (void)redraw_rect(bounds.x,bounds.y,bounds.width,bounds.height);
    }
    if(old_menu!=shell.menu_hover && shell.menu_open) {
        struct aero_rect bounds=aero_shell_menu_rect(&desktop,shell.menu_open);
        (void)redraw_rect(bounds.x,bounds.y,bounds.width,bounds.height);
    }
    if(shell.launcher_open && hit.kind==AERO_SHELL_LAUNCH_ITEM && shell.launcher_selected!=(int8_t)hit.index) {
        shell.launcher_selected=(int8_t)hit.index;
        struct aero_rect bounds=aero_shell_launcher_rect(&desktop);
        (void)redraw_rect(bounds.x,bounds.y,bounds.width,bounds.height);
    }
}

static void route_key(const struct gfx_event *event)
{
    if(event->type!=GFX_KEY) { return; }
    if(!legacy_mode) {
        uint8_t old_menu=shell.menu_open;
        bool old_launcher=shell.launcher_open;
        struct aero_shell_request request=aero_shell_key(&shell,event->code,event->value!=0);
        if(request.kind==AERO_SHELL_REQUEST_LAUNCH) {
            launch_registered(request.index);
            if(!shell.launch_failed) { shell.launcher_open=false; }
        }
        if(request.consumed) { redraw_shell_transition(old_menu,old_launcher); return; }
    }
    if(!event->value) {
        if((event->code==225u || event->code==229u) && desktop.focused>=0 &&
           desktop.windows[(unsigned int)desktop.focused].created) {
            unsigned int slot=(unsigned int)desktop.focused;
            struct aero_key key={AERO_PROTOCOL_VERSION,0,desktop.windows[slot].id,event->code};
            (void)send_to_client(slot,AERO_MESSAGE_KEY,&key,sizeof(key));
        }
        return;
    }
    if(!legacy_mode) {
        if(event->code==AERO_KEY_ESCAPE && desktop.focused>=0 &&
           desktop.windows[(unsigned int)desktop.focused].fullscreen) { return; }
    }
    if(event->code==AERO_KEY_TAB) {
        int slot=aero_next_focus(&desktop); if(slot>=0) { change_focus((unsigned int)slot); }
        return;
    }
    if(event->code==AERO_KEY_F9) {
        int slot=aero_restore_minimized(&desktop);
        if(slot>=0) {
            for(unsigned int i=0;i<AERO_APP_COUNT;++i) { (void)redraw_window(i); }
            send_focus_state();
            redraw_shell_chrome();
        }
        return;
    }
    if(desktop.focused<0 || !desktop.windows[(unsigned int)desktop.focused].created) { return; }
    unsigned int slot=(unsigned int)desktop.focused;
    struct aero_key key={AERO_PROTOCOL_VERSION,1,desktop.windows[slot].id,event->code};
    (void)send_to_client(slot,AERO_MESSAGE_KEY,&key,sizeof(key));
}

static bool send_mouse_to_client(const struct gfx_event *event,int slot,bool captured)
{
    if(slot<0 || (unsigned int)slot>=AERO_APP_COUNT || !clients[(unsigned int)slot].connected) { return false; }
    const struct aero_window *window=&desktop.windows[(unsigned int)slot];
    struct aero_rect bounds;
    if(!aero_window_bounds(&desktop,(unsigned int)slot,&bounds)) { return false; }
    const struct aero_metrics *metrics=aero_metrics_for(desktop.ui_scale);
    int64_t local_x=(int64_t)event->x-bounds.x-metrics->window_frame_x;
    int64_t local_y=(int64_t)event->y-bounds.y-metrics->window_title_height;
    int64_t content_width=(int64_t)bounds.width-2u*metrics->window_frame_x;
    int64_t content_height=(int64_t)bounds.height-metrics->window_title_height-metrics->window_frame_bottom;
    if(!window->pixel_width || !window->pixel_height) { return false; }
    if(!captured && (local_x<0 || local_y<0 || local_x>=content_width || local_y>=content_height)) { return false; }
    local_x=local_x*window->pixel_width/content_width;
    local_y=local_y*window->pixel_height/content_height;
    if(local_x < -4096 || local_y < -4096 || local_x > 4096 || local_y > 4096) { return false; }
    if(!captured && (local_x>=window->pixel_width || local_y>=window->pixel_height)) { return false; }
    struct aero_mouse mouse={AERO_PROTOCOL_VERSION,(uint16_t)event->type,window->id,
        (int16_t)local_x,(int16_t)local_y,event->buttons,event->code,event->value};
    return send_to_client((unsigned int)slot,AERO_MESSAGE_MOUSE,&mouse,sizeof(mouse))==0;
}

static void cancel_client_pointer_capture(int32_t x,int32_t y,uint32_t buttons)
{
    if(client_pointer_capture<0) { return; }
    int8_t slot=client_pointer_capture;
    client_pointer_capture=-1;
    struct gfx_event release={.type=GFX_BUTTON,.x=x,.y=y,.buttons=buttons,.code=0,.value=0};
    (void)send_mouse_to_client(&release,slot,true);
}

static void route_mouse(const struct gfx_event *event)
{
    if(event->type!=GFX_MOVE && event->type!=GFX_BUTTON) { return; }
    uint64_t perf_start=perf_enabled ? perf_clock() : 0;
    uint64_t perf_present_start=perf_presentations,perf_pixels_start=perf_presented_pixels;
    unsigned int perf_windows=perf_enabled ? visible_window_count() : 0;
    uint8_t perf_appearance=desktop.appearance==AERO_APPEARANCE_DARK;
    uint8_t perf_class=perf_enabled ? perf_route_class(event) : 0;
    if(perf_enabled) { perf_in_input=true; }
    if(perf_enabled && client_damage_pending()) { ++perf_mouse_during_client_damage; }
    int32_t old_x=desktop.pointer_x,old_y=desktop.pointer_y;
    int resized_slot=-1;
    if(event->type==GFX_MOVE) {
        struct aero_rect old_bounds; int gesture_slot=desktop.pointer_slot;
        bool had_bounds=gesture_slot>=0 && aero_window_bounds(&desktop,(unsigned int)gesture_slot,&old_bounds);
        bool changed=aero_pointer_move(&desktop,event->x,event->y,event->buttons);
        if(perf_enabled && desktop.pointer_mode==AERO_POINTER_MOVE && (event->buttons&1u)) {
            perf_drag_input_ns=perf_clock();
        }
        if(mouse_diag_enabled && mouse_diag_events<32u) {
            (void)print("AERO_MOUSE_TRACE: received_delta=(");
            print_integer((int64_t)event->x-old_x); (void)putchar(',');
            print_integer((int64_t)event->y-old_y); (void)print(") event=(");
            print_integer(event->x); (void)putchar(','); print_integer(event->y);
            (void)print(") cursor=("); print_integer(desktop.pointer_x);
            (void)putchar(','); print_integer(desktop.pointer_y); (void)print(")\n");
            ++mouse_diag_events;
        }
        if(changed && had_bounds) {
            struct aero_rect next_bounds;
            if(aero_window_bounds(&desktop,(unsigned int)gesture_slot,&next_bounds)) {
                struct aero_rect damage;
                if(aero_rect_union(&old_bounds,&next_bounds,&damage)) {
                    queue_desktop_damage(damage.x,damage.y,damage.width,damage.height);
                } else {
                    queue_desktop_damage(old_bounds.x,old_bounds.y,old_bounds.width,old_bounds.height);
                    queue_desktop_damage(next_bounds.x,next_bounds.y,next_bounds.width,next_bounds.height);
                }
            } else { queue_desktop_damage(old_bounds.x,old_bounds.y,old_bounds.width,old_bounds.height); }
        }
        if(client_pointer_capture>=0 && (event->buttons&1u)) {
            (void)send_mouse_to_client(event,client_pointer_capture,true);
        } else if((desktop.pointer_mode==AERO_POINTER_IDLE || !(event->buttons&1u)) && !shell.mouse_capture &&
                  (legacy_mode || aero_shell_hit_test(&shell,&desktop,event->x,event->y).kind==AERO_SHELL_NONE)) {
            (void)send_mouse_to_client(event,aero_hit_test(&desktop,event->x,event->y),false);
        }
    } else if(event->code==0 && event->value) {
        if(!legacy_mode && aero_shell_hit_test(&shell,&desktop,event->x,event->y).kind!=AERO_SHELL_NONE) {
            (void)aero_pointer_move(&desktop,event->x,event->y,event->buttons);
            shell.mouse_capture=true;
            shell_press(event->x,event->y);
            goto pointer_finish;
        }
        int slot=aero_hit_test(&desktop,event->x,event->y);
        struct aero_rect old_bounds; bool had_bounds=slot>=0 && aero_window_bounds(&desktop,(unsigned int)slot,&old_bounds);
        int8_t previous_focus=desktop.focused; uint8_t previous_top=desktop.stacking[AERO_APP_COUNT-1];
        int action=aero_pointer_press(&desktop,event->x,event->y);
        sync_focus(previous_focus,previous_top);
        suppress_left_release=action!=AERO_ACTION_NONE || desktop.pointer_mode!=AERO_POINTER_IDLE;
        if(action==AERO_ACTION_CLOSE) {
            if(slot>=0) { request_client_close((unsigned int)slot); }
        } else if(action==AERO_ACTION_MINIMIZE) {
            if(had_bounds) { (void)redraw_rect(old_bounds.x,old_bounds.y,old_bounds.width,old_bounds.height); }
            send_focus_state();
            redraw_shell_chrome();
        } else if(action==AERO_ACTION_FULLSCREEN) {
            (void)redraw_desktop();
            send_focus_state();
        } else if(desktop.pointer_mode==AERO_POINTER_IDLE) {
            if(send_mouse_to_client(event,slot,false)) { client_pointer_capture=(int8_t)slot; }
        }
    } else if(event->code==0 && !event->value) {
        if(shell.mouse_capture) {
            shell.mouse_capture=false;
            (void)aero_pointer_move(&desktop,event->x,event->y,event->buttons);
            goto pointer_finish;
        }
        if(client_pointer_capture>=0) {
            int8_t captured=client_pointer_capture;
            client_pointer_capture=-1;
            (void)send_mouse_to_client(event,captured,true);
            (void)aero_pointer_release(&desktop,event->x,event->y,event->buttons);
            goto pointer_finish;
        }
        int mode=desktop.pointer_mode,slot=desktop.pointer_slot;
        bool suppress=suppress_left_release;
        suppress_left_release=false;
        struct aero_rect old_bounds; bool had_bounds=slot>=0 && aero_window_bounds(&desktop,(unsigned int)slot,&old_bounds);
        resized_slot=aero_pointer_release(&desktop,event->x,event->y,event->buttons);
        if(mode!=AERO_POINTER_IDLE) {
            struct aero_rect next_bounds;
            bool has_next=slot>=0 && aero_window_bounds(&desktop,(unsigned int)slot,&next_bounds);
            struct aero_rect damage;
            if(had_bounds && has_next && aero_rect_union(&old_bounds,&next_bounds,&damage)) {
                queue_desktop_damage(damage.x,damage.y,damage.width,damage.height);
            } else {
                if(had_bounds) { queue_desktop_damage(old_bounds.x,old_bounds.y,old_bounds.width,old_bounds.height); }
                if(has_next) { queue_desktop_damage(next_bounds.x,next_bounds.y,next_bounds.width,next_bounds.height); }
            }
        } else if(!suppress && (legacy_mode ||
                  aero_shell_hit_test(&shell,&desktop,event->x,event->y).kind==AERO_SHELL_NONE)) {
            (void)send_mouse_to_client(event,aero_hit_test(&desktop,event->x,event->y),false);
        }
        if(resized_slot>=0) { flush_client_actions(); }
    } else {
        aero_pointer_move(&desktop,event->x,event->y,event->buttons);
        if(!shell.mouse_capture && (legacy_mode ||
           aero_shell_hit_test(&shell,&desktop,event->x,event->y).kind==AERO_SHELL_NONE)) {
            (void)send_mouse_to_client(event,aero_hit_test(&desktop,event->x,event->y),false);
        }
    }
pointer_finish:
    if(!legacy_mode) { shell_hover(event->x,event->y); }
    redraw_cursor_damage(old_x,old_y,false);
    redraw_cursor_damage(desktop.pointer_x,desktop.pointer_y,true);
    if(perf_enabled) {
        uint64_t perf_end=perf_clock();
        uint64_t elapsed=perf_start && perf_end>=perf_start ? perf_end-perf_start : 0;
        struct aero_perf_bucket *bucket=&perf_buckets[perf_windows][perf_appearance][perf_class];
        ++bucket->events; bucket->elapsed_ns+=elapsed;
        if(elapsed>bucket->elapsed_max_ns) { bucket->elapsed_max_ns=elapsed; }
        bucket->presentations+=perf_presentations-perf_present_start;
        bucket->pixels+=perf_presented_pixels-perf_pixels_start;
        ++perf_mouse_events;
        if(event->type==GFX_MOVE) { ++perf_mouse_moves; } else { ++perf_mouse_buttons; }
        perf_in_input=false;
    }
}

static void route_scroll(const struct gfx_event *event)
{
    if(!legacy_mode && aero_shell_hit_test(&shell,&desktop,event->x,event->y).kind!=AERO_SHELL_NONE) { return; }
    (void)send_mouse_to_client(event,aero_hit_test(&desktop,event->x,event->y),false);
}

static void handle_graphics_event(const struct gfx_event *event)
{
    if(event->type==GFX_KEY) { route_key(event); return; }
    if(event->type==GFX_MOVE || event->type==GFX_BUTTON) { route_mouse(event); return; }
    if(event->type==GFX_SCROLL) { route_scroll(event); return; }
    if(event->type==GFX_RESYNC) {
        int32_t old_x=desktop.pointer_x,old_y=desktop.pointer_y;
        if(!(event->buttons&1u)) { shell.mouse_capture=false; }
        if(!(event->buttons&1u)) { cancel_client_pointer_capture(event->x,event->y,event->buttons); }
        if(desktop.left_down && !(event->buttons&1u)) {
            (void)aero_pointer_release(&desktop,event->x,event->y,event->buttons);
            flush_client_actions();
        } else { (void)aero_pointer_move(&desktop,event->x,event->y,event->buttons); }
        desktop.pointer_visible=true;
        redraw_cursor_damage(old_x,old_y,false);
        redraw_cursor_damage(desktop.pointer_x,desktop.pointer_y,true);
        return;
    }
    if(event->type==GFX_DISCONNECT && event->code==GFX_MOUSE && desktop.left_down) {
        cancel_client_pointer_capture(desktop.pointer_x,desktop.pointer_y,0);
        (void)aero_pointer_release(&desktop,desktop.pointer_x,desktop.pointer_y,0);
        flush_client_actions();
    }
    if(event->type==GFX_DISCONNECT && event->code==GFX_MOUSE) {
        cancel_client_pointer_capture(desktop.pointer_x,desktop.pointer_y,0);
    }
    if(event->type==GFX_DISCONNECT && event->code==GFX_MOUSE) { shell.mouse_capture=false; }
    if(event->type==GFX_DISCONNECT && event->code==GFX_KEYBOARD) { shell.super_down=false; }
}

static void drain_graphics(unsigned int budget)
{
    for(unsigned int handled=0;handled<budget;++handled) {
        struct gfx_event event;
        int64_t result=gfx_event(lease,&event);
        if(result<0) { fatal_error=true; return; }
        if(!result) { return; }
        bool measured_mouse=event.type==GFX_MOVE || event.type==GFX_BUTTON;
        if(perf_enabled && measured_mouse) { (void)gfx_call(GFX_EVENT_RECEIVED,lease,0); }
        handle_graphics_event(&event);
        if(perf_enabled && measured_mouse) { (void)gfx_call(GFX_CURSOR_DONE,lease,0); }
    }
}

static bool finish_resources(void)
{
    if(lease && gfx_release(lease)<0) { return false; }
    lease=0; output_surface=0; damage_surface=0; cursor_surface=0;
    uint64_t recovery=gfx_acquire();
    if(recovery<=0) { return false; }
    struct gfx_surface surface={.buffer=(uint64_t)tile,.width=AERO_TILE_WIDTH,.height=AERO_TILE_HEIGHT,
        .stride=AERO_TILE_WIDTH*4,.format=GFX_XRGB8888};
    uint64_t handles[GFX_SURFACES]={0};
    for(unsigned int i=0;i<GFX_SURFACES;++i) {
        int64_t handle=gfx_create(recovery,&surface);
        if(handle<=0) { (void)gfx_release(recovery); return false; }
        handles[i]=(uint64_t)handle;
    }
    int64_t full=gfx_create(recovery,&surface);
    if(full!=-SEYRIX_ERR_NOSPC) { (void)gfx_release(recovery); return false; }
    (void)handles;
    return gfx_release(recovery)==0;
}

static bool ipc_resources_clean(void)
{
    struct ipc_stats stats;
    if(ipc_get_stats(&stats)<0) { return false; }
    return !stats.endpoints && !stats.handles && !stats.messages && !stats.waiters;
}

static bool any_client_connected(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        if(clients[slot].connected) { return true; }
    }
    return false;
}

static bool any_client_active(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        if(clients[slot].connected || clients[slot].pid>0) { return true; }
    }
    return false;
}

int main(int argc,char **argv)
{
    legacy_mode=argc==2 && !strcmp(argv[1],"--phase9b");
    perf_enabled=argc==2 && !strcmp(argv[1],"--perf");
    mouse_diag_enabled=argc==2 && !strcmp(argv[1],"--mouse-diag");
    if(argc>1 && !legacy_mode && !perf_enabled && !mouse_diag_enabled) { puts("AERO_ARGUMENT_INVALID"); exit(1); }
    int64_t queried=gfx_query(&display);
    if(queried<0 || display.reserved || display.format!=GFX_XRGB8888 ||
       display.surface_width<AERO_TILE_WIDTH || display.surface_height<AERO_TILE_HEIGHT ||
       !aero_state_init(&desktop,display.width,display.height)) {
        puts("AERO_DISPLAY_UNSUPPORTED"); exit(2);
    }
    aero_shell_init(&shell);
    const struct aero_metrics *metrics=aero_metrics_for(desktop.ui_scale);
    uint16_t dock_reserved=(uint16_t)(metrics->dock_height+12u*metrics->scale);
    uint16_t minimum_height=(uint16_t)(metrics->menu_height+dock_reserved+
        metrics->window_title_height+metrics->window_frame_bottom+AERO_RESIZE_HEIGHT_MIN);
    if(!legacy_mode && display.height>=minimum_height) {
        (void)aero_set_work_area(&desktop,metrics->menu_height,dock_reserved);
    }
    lease=gfx_acquire();
    if(lease<=0) { puts("AERO_GRAPHICS_ACQUIRE_FAILED"); exit(3); }
    if(perf_enabled) {
        struct gfx_latency_diagnostics timing;
        if(gfx_call(GFX_LATENCY_DIAGNOSTICS,lease,(uint64_t)&timing)==0) {
            perf_clock_resolution_ns=timing.resolution_ns;
            perf_clock_tsc_hz=timing.tsc_hz;
        }
    }
    struct gfx_surface output={.buffer=(uint64_t)tile,.width=AERO_TILE_WIDTH,.height=AERO_TILE_HEIGHT,
        .stride=AERO_TILE_WIDTH*4,.format=GFX_XRGB8888};
    int64_t created=gfx_create(lease,&output);
    if(created<=0) { (void)gfx_release(lease); puts("AERO_SURFACE_CREATE_FAILED"); exit(4); }
    output_surface=(uint64_t)created;
    initial_frame_pixels=seyrix_region_allocate(
        (size_t)AERO_COMPOSE_WIDTH_MAX*AERO_COMPOSE_HEIGHT_MAX*sizeof(uint32_t));
    if(!initial_frame_pixels) {
        (void)gfx_release(lease); lease=output_surface=0;
        puts("AERO_INITIAL_FRAME_ALLOC_FAILED"); exit(4);
    }
    struct gfx_surface damage={.buffer=(uint64_t)initial_frame_pixels,
        .width=AERO_DAMAGE_BATCH_TILES*AERO_TILE_WIDTH,.height=AERO_TILE_HEIGHT,
        .stride=AERO_DAMAGE_BATCH_TILES*AERO_TILE_WIDTH*4u,.format=GFX_XRGB8888};
    int64_t damage_created=gfx_create_frame(lease,&damage);
    if(damage_created<=0) {
        (void)gfx_release(lease); lease=output_surface=0;
        (void)seyrix_region_free(initial_frame_pixels); initial_frame_pixels=0;
        puts("AERO_DAMAGE_SURFACE_CREATE_FAILED"); exit(4);
    }
    damage_surface=(uint64_t)damage_created;
    struct gfx_surface cursor={.buffer=(uint64_t)cursor_pixels,.width=12,.height=14,
        .stride=12u*4u,.format=GFX_XRGB8888};
    int64_t cursor_created=gfx_create(lease,&cursor);
    if(cursor_created<=0) {
        (void)gfx_release(lease); lease=output_surface=0;
        damage_surface=0;
        if(initial_frame_pixels) { (void)seyrix_region_free(initial_frame_pixels); initial_frame_pixels=0; }
        puts("AERO_CURSOR_SURFACE_CREATE_FAILED"); exit(4);
    }
    cursor_surface=(uint64_t)cursor_created;
    if(!redraw_desktop()) { fatal_error=true; }

    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) { clients[slot].app_id=registry[slot].id; }
    if(legacy_mode) {
        bool first=start_client(0)>0,second=start_client(1)>0;
        if(!first || !second) { puts("AERO_APP_START_FAILED"); fatal_error=true; }
    } else { puts("AERO_SHELL_READY"); }

    while(!fatal_error && (legacy_mode ? (clients[0].connected || clients[1].connected) :
          (!shell.quitting || any_client_active()))) {
        reap_clients();
        if(shell.quitting && !any_client_connected()) {
            for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
                if(clients[slot].pid>0) {
                    int64_t status=wait(clients[slot].pid);
                    if(status<0) { fatal_error=true; break; }
                    (void)print("AERO_APP_EXIT id="); print_integer(clients[slot].app_id);
                    (void)print(" status="); print_integer(status); (void)putchar('\n');
                    clients[slot].pid=0; shell.running[slot]=0;
                }
            }
            break;
        }
        struct gfx_ipc_wait_set set={0};
        unsigned int slots[AERO_APP_COUNT],count=0;
        for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
            if(clients[slot].connected) { set.handles[count]=clients[slot].channel; slots[count++]=slot; }
        }
        bool pending_damage=any_pending_damage();
        int64_t ready=0;
        if(pending_damage) {
            for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) { receive_client(slot); }
        } else if(count) {
            set.count=count;
            ready=gfx_wait_any_set(lease,&set,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET);
            if(ready>=0) {
                for(unsigned int i=0;i<count;++i) {
                    if((ready&(UINT64_C(1)<<(i+1)))!=0) { receive_client(slots[i]); }
                }
            }
        } else {
            ready=gfx_wait_any(lease,0,GFX_WAIT_GRAPHICS);
        }
        if(ready<0) { fatal_error=true; break; }
        drain_graphics(4u);
        flush_client_actions();
        bool full_frame_presented=false;
        for(unsigned int slot=0;slot<AERO_APP_COUNT && !fatal_error;++slot) {
            if(clients[slot].initial_frame_pending) {
                (void)present_initial_frame(slot);
                full_frame_presented=true;
                break;
            }
        }
        if(!full_frame_presented) {
            for(unsigned int slot=0;slot<AERO_APP_COUNT && !fatal_error;++slot) {
                if(clients[slot].resize_frame_pending_presentation) {
                    (void)present_resize_frame(slot);
                    break;
                }
            }
        }
        unsigned int present_budget=pending_damage ? 4u : 1u;
        for(unsigned int presented=0;presented<present_budget && !fatal_error;++presented) {
            if(presented) { drain_graphics(4u); flush_client_actions(); }
            if(!any_pending_damage()) { break; }
            (void)present_next_damage();
        }
        reap_clients();
    }

    emit_perf_summary();
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) { if(clients[slot].connected) { disconnect_client(slot); } }
    reap_clients();
    bool no_children=!any_client_active();
    bool graphics_clean=finish_resources();
    bool channels_clean=ipc_resources_clean();
    if(graphics_clean) { puts("AERO_GRAPHICS_CLEANUP PASS"); }
    if(channels_clean) { puts("AERO_IPC_CLEANUP PASS"); }
    bool memory_clean=true;
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        if(!release_resize_pixels(&clients[slot])) { memory_clean=false; }
    }
    memory_clean=memory_clean && (!initial_frame_pixels || seyrix_region_free(initial_frame_pixels)==0);
    initial_frame_pixels=0;
    if(memory_clean) { puts("AERO_RENDER_MEMORY_CLEANUP PASS"); }
    if(no_children && graphics_clean && channels_clean && memory_clean && !fatal_error) {
        puts("AERO_COMPOSITOR_EXIT PASS");
        return 0;
    }
    puts("AERO_COMPOSITOR_EXIT FAIL");
    exit(10);
}
