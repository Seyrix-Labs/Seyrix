#include "../userland/aero/appearance.c"
#include "../userland/aero/render.c"
#include "../userland/aero/core.c"
#include <stddef.h>

void *memcpy(void *out,const void *in,size_t size)
{
    uint8_t *destination=out; const uint8_t *source=in;
    for(size_t i=0;i<size;++i) { destination[i]=source[i]; }
    return out;
}

void *memset(void *out,int value,size_t size)
{
    uint8_t *destination=out;
    for(size_t i=0;i<size;++i) { destination[i]=(uint8_t)value; }
    return out;
}

#define CHECK(condition) do { if(!(condition)) { return __LINE__; } } while(0)

static void bytes_copy(void *out,const void *in,unsigned int size)
{
    uint8_t *destination=out; const uint8_t *source=in;
    for(unsigned int i=0;i<size;++i) { destination[i]=source[i]; }
}

static void pixel_message_generation(struct ipc_message *message,uint32_t id,uint32_t offset,uint16_t count,
                                     const uint32_t *colors,uint32_t generation)
{
    *message=(struct ipc_message){.version=IPC_VERSION,.type=AERO_MESSAGE_PIXELS};
    struct aero_pixel_update header={AERO_PROTOCOL_VERSION,(uint16_t)generation,id,offset,count,
                                     (uint16_t)(generation>>16)};
    message->length=AERO_PIXEL_HEADER_SIZE+(uint32_t)count*sizeof(uint32_t);
    bytes_copy(message->data,&header,sizeof(header));
    if(colors) { bytes_copy(message->data+sizeof(header),colors,(unsigned int)count*sizeof(uint32_t)); }
}

static void pixel_message(struct ipc_message *message,uint32_t id,uint32_t offset,uint16_t count,const uint32_t *colors)
{ pixel_message_generation(message,id,offset,count,colors,0); }

static struct aero_state state;
static uint32_t tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT];

static int setup_windows(void)
{
    if(!aero_state_init(&state,1024,768)) { return __LINE__; }
    if(!aero_create_window(&state,0,1,320,180)) { return __LINE__; }
    state.windows[0].ready=true;
    if(!aero_focus_window(&state,0)) { return __LINE__; }
    if(!aero_create_window(&state,1,2,320,180)) { return __LINE__; }
    state.windows[1].ready=true;
    if(!aero_focus_window(&state,1)) { return __LINE__; }
    if(state.stacking[AERO_APP_COUNT-1]!=1 || state.focused!=1 || aero_hit_test(&state,230,140)!=1) { return __LINE__; }
    if(!aero_focus_window(&state,0) || aero_hit_test(&state,230,140)!=0) { return __LINE__; }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_bounds_run(void)
{
    if(aero_state_init(&state,63,48) || aero_state_init(&state,5000,768) || aero_state_init(&state,1024,2161)) { return __LINE__; }
    if(!aero_state_init(&state,1024,768)) { return __LINE__; }
    if(aero_create_window(&state,0,0,48,24) || aero_create_window(&state,0,1,0,24) ||
       aero_create_window(&state,0,1,AERO_CLIENT_WIDTH_MAX+1,24) || aero_create_window(&state,0,1,48,AERO_CLIENT_HEIGHT_MAX+1)) { return __LINE__; }
    CHECK(aero_state_init(&state,600,500));
    CHECK(!aero_create_window(&state,0,1,640,360));
    CHECK(aero_hit_test(&state,INT32_MIN,INT32_MIN)==-1);
    CHECK(aero_hit_test(&state,INT32_MAX,INT32_MAX)==-1);
    CHECK(aero_hit_test(&state,-1,100)==-1);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_damage_run(void)
{
    struct aero_rect result={0};
    struct aero_rect a={10,20,30,40},b={25,5,50,30};
    CHECK(aero_rect_union(&a,&b,&result));
    CHECK(result.x==10 && result.y==5 && result.width==65 && result.height==55);
    struct aero_rect disjoint={100,100,2,3};
    CHECK(aero_rect_union(&a,&disjoint,&result));
    CHECK(result.x==10 && result.y==20 && result.width==92 && result.height==83);
    struct aero_rect negative={-5,-7,10,12},small={-2,-4,2,3};
    CHECK(aero_rect_union(&negative,&small,&result));
    CHECK(result.x==-5 && result.y==-7 && result.width==10 && result.height==12);
    struct aero_rect invalid={0,0,0,1};
    CHECK(!aero_rect_union(&a,&invalid,&result));
    CHECK(!aero_rect_union(0,&b,&result) && !aero_rect_union(&a,&b,0));
    struct aero_rect huge_left={INT32_MIN,0,UINT32_MAX,1};
    struct aero_rect huge_right={INT32_MAX,0,UINT32_MAX,1};
    result=(struct aero_rect){1,2,3,4};
    CHECK(!aero_rect_union(&huge_left,&huge_right,&result));
    CHECK(result.x==1 && result.y==2 && result.width==3 && result.height==4);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_three_window_stack_run(void)
{
    CHECK(aero_state_init(&state,1024,768));
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        CHECK(aero_create_window(&state,slot,slot+1u,160,100));
        state.windows[slot].x=80; state.windows[slot].y=80;
    }
    CHECK(aero_focus_window(&state,0));
    CHECK(aero_focus_window(&state,2));
    CHECK(aero_focus_window(&state,1));
    CHECK(state.stacking[2]==1 && aero_hit_test(&state,100,90)==1);
    bool present[AERO_APP_COUNT]={false};
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
        CHECK(state.stacking[i]<AERO_APP_COUNT && !present[state.stacking[i]]);
        present[state.stacking[i]]=true;
    }
    CHECK(aero_focus_window(&state,0));
    CHECK(state.stacking[2]==0 && aero_hit_test(&state,100,90)==0);
    aero_remove_window(&state,0);
    CHECK(state.focused==1 && aero_hit_test(&state,100,90)==1);
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
        CHECK(state.stacking[i]<AERO_APP_COUNT);
        present[i]=false;
    }
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
        CHECK(!present[state.stacking[i]]);
        present[state.stacking[i]]=true;
    }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_damage_composition_run(void)
{
    CHECK(setup_windows()==0);
    struct aero_window *window=&state.windows[0];
    uint32_t total=(uint32_t)window->pixel_width*window->pixel_height;
    for(uint32_t i=0;i<total;++i) { window->pixels[i]=0x00123456u; }
    state.pointer_visible=true; state.pointer_x=50; state.pointer_y=68;
    static uint32_t full[AERO_COMPOSE_WIDTH_MAX*AERO_COMPOSE_HEIGHT_MAX];
    uint32_t exact[12u*14u];
    uint32_t x=49,y=64;
    aero_compose_base_tile(&state,0,64,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,full);
    aero_compose_base_tile(&state,(int32_t)x,(int32_t)y,12,14,exact);
    for(uint32_t row=0;row<14;++row) {
        for(uint32_t column=0;column<12;++column) {
            CHECK(exact[row*12u+column]==full[row*AERO_TILE_WIDTH+(x+column)]);
        }
    }
    aero_compose_tile(&state,0,64,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,full);
    aero_compose_cursor_tile(&state,(int32_t)x,(int32_t)y,12,14,exact);
    for(uint32_t row=0;row<14;++row) {
        for(uint32_t column=0;column<12;++column) {
            CHECK(exact[row*12u+column]==full[row*AERO_TILE_WIDTH+(x+column)]);
        }
    }
    aero_compose_base_tile(&state,0,0,AERO_COMPOSE_WIDTH_MAX,AERO_COMPOSE_HEIGHT_MAX,full);
    aero_compose_base_tile(&state,(int32_t)x,(int32_t)y,12,14,exact);
    for(uint32_t row=0;row<14;++row) {
        for(uint32_t column=0;column<12;++column) {
            CHECK(exact[row*12u+column]==full[(y+row)*AERO_COMPOSE_WIDTH_MAX+x+column]);
        }
    }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_update_run(void)
{
    int setup=setup_windows(); if(setup) { return setup; }
    uint32_t primary=0x0073c7e7u;
    struct ipc_message valid; pixel_message(&valid,1,10*320+20,1,&primary);
    CHECK(aero_apply_pixel_message(&state,0,&valid));
    CHECK(state.windows[0].pixels[10*320+20]==primary);
    struct ipc_message bad=valid; bad.length++;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    bad=valid; bad.data[0]=2;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    bad=valid; bad.data[2]=1;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    bad=valid; bad.version=2;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    bad=valid; bad.reserved=1;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    pixel_message(&bad,2,0,1,&primary);
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    pixel_message(&bad,1,UINT32_MAX,1,&primary);
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    bad=valid;
    struct aero_pixel_update oversized={AERO_PROTOCOL_VERSION,0,1,0,AERO_PIXEL_CHUNK_MAX+1,0};
    bytes_copy(bad.data,&oversized,sizeof(oversized));
    bad.length=IPC_PAYLOAD;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    uint32_t trailing[2]={primary,primary};
    pixel_message(&bad,1,320*180-1,2,trailing);
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_initial_visibility_and_rle_run(void)
{
    CHECK(aero_state_init(&state,1024,768));
    CHECK(aero_create_window(&state,0,1,320,180));
    struct aero_window *window=&state.windows[0];
    CHECK(!aero_initial_frame_complete(&state,0));
    uint32_t offset=4u*320u+5u;
    struct aero_pixel_run_update header={AERO_PROTOCOL_VERSION,0,window->id,offset,2,0};
    struct aero_pixel_run runs[2]={{2,0,0x00112233u},{3,0,0x00445566u}};
    struct ipc_message message={.version=IPC_VERSION,.type=AERO_MESSAGE_PIXEL_RUNS,
        .length=AERO_PIXEL_HEADER_SIZE+2u*sizeof(runs[0])};
    bytes_copy(message.data,&header,sizeof(header));
    bytes_copy(message.data+AERO_PIXEL_HEADER_SIZE,runs,sizeof(runs));
    CHECK(aero_apply_pixel_message(&state,0,&message));
    CHECK(window->pixels[offset]==0x00112233u && window->pixels[offset+1u]==0x00112233u);
    CHECK(window->pixels[offset+2u]==0x00445566u && window->pixels[offset+4u]==0x00445566u);
    CHECK(window->frame_covered_pixels==5u && !aero_initial_frame_complete(&state,0));
    struct ipc_message incomplete=message;
    incomplete.data[AERO_PIXEL_HEADER_SIZE+sizeof(runs[0])+2u]=1;
    CHECK(!aero_apply_pixel_message(&state,0,&incomplete));
    CHECK(window->frame_covered_pixels==5u);

    struct aero_metrics metrics=*aero_metrics_for(state.ui_scale);
    int32_t sample_x=window->x+(int32_t)metrics.window_frame_x+20;
    int32_t sample_y=window->y+(int32_t)metrics.window_title_height+20;
    int32_t tile_x=(sample_x/(int32_t)AERO_TILE_WIDTH)*(int32_t)AERO_TILE_WIDTH;
    int32_t tile_y=(sample_y/(int32_t)AERO_TILE_HEIGHT)*(int32_t)AERO_TILE_HEIGHT;
    aero_compose_base_tile(&state,tile_x,tile_y,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[(uint32_t)(sample_y-tile_y)*AERO_TILE_WIDTH+(uint32_t)(sample_x-tile_x)]==
          (aero_palette_for(state.appearance)->desktop&0x00ffffffu));
    uint32_t sample_offset=20u*window->pixel_width+20u;
    window->pixels[sample_offset]=0x0000aa55u;
    window->ready=true;
    aero_compose_base_tile(&state,tile_x,tile_y,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[(uint32_t)(sample_y-tile_y)*AERO_TILE_WIDTH+(uint32_t)(sample_x-tile_x)]==0x0000aa55u);

    struct ipc_message bad=message;
    bad.data[AERO_PIXEL_HEADER_SIZE+2u]=1;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    bad=message; bad.length++;
    CHECK(!aero_apply_pixel_message(&state,0,&bad));
    header.offset=320u-1u; header.count=1;
    runs[0]=(struct aero_pixel_run){2,0,0x00ffffffu};
    message.length=AERO_PIXEL_HEADER_SIZE+sizeof(runs[0]);
    bytes_copy(message.data,&header,sizeof(header));
    bytes_copy(message.data+AERO_PIXEL_HEADER_SIZE,runs,sizeof(runs[0]));
    CHECK(!aero_apply_pixel_message(&state,0,&message));
    header.offset=UINT32_MAX; bytes_copy(message.data,&header,sizeof(header));
    CHECK(!aero_apply_pixel_message(&state,0,&message));
    header.offset=0; header.count=AERO_PIXEL_RUNS_MAX+1u; bytes_copy(message.data,&header,sizeof(header));
    CHECK(!aero_apply_pixel_message(&state,0,&message));
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_initial_frame_coverage_run(void)
{
    CHECK(aero_state_init(&state,512,384));
    CHECK(aero_create_window(&state,0,1,8,2));
    uint32_t colors[8]={1,2,3,4,5,6,7,8};
    struct ipc_message raw;
    pixel_message(&raw,1,0,8,colors);
    CHECK(aero_apply_pixel_message(&state,0,&raw));
    CHECK(state.windows[0].frame_covered_pixels==8u && !aero_initial_frame_complete(&state,0));
    CHECK(aero_apply_pixel_message(&state,0,&raw));
    CHECK(state.windows[0].frame_covered_pixels==8u && !aero_initial_frame_complete(&state,0));
    pixel_message(&raw,1,8,8,colors);
    CHECK(aero_apply_pixel_message(&state,0,&raw));
    CHECK(aero_initial_frame_complete(&state,0));

    CHECK(aero_create_window(&state,1,2,8,2));
    struct aero_pixel_run_update header={AERO_PROTOCOL_VERSION,0,2,0,2,0};
    struct aero_pixel_run runs[2]={{4,0,0x00112233u},{4,0,0x00445566u}};
    struct ipc_message encoded={.version=IPC_VERSION,.type=AERO_MESSAGE_PIXEL_RUNS,
        .length=AERO_PIXEL_HEADER_SIZE+2u*sizeof(runs[0])};
    bytes_copy(encoded.data,&header,sizeof(header));
    bytes_copy(encoded.data+AERO_PIXEL_HEADER_SIZE,runs,sizeof(runs));
    CHECK(aero_apply_pixel_message(&state,1,&encoded));
    CHECK(state.windows[1].frame_covered_pixels==8u && !aero_initial_frame_complete(&state,1));
    CHECK(aero_apply_pixel_message(&state,1,&encoded));
    CHECK(state.windows[1].frame_covered_pixels==8u && !aero_initial_frame_complete(&state,1));
    header.offset=8; header.count=1;
    runs[0]=(struct aero_pixel_run){8,0,0x00778899u};
    encoded.length=AERO_PIXEL_HEADER_SIZE+sizeof(runs[0]);
    bytes_copy(encoded.data,&header,sizeof(header));
    bytes_copy(encoded.data+AERO_PIXEL_HEADER_SIZE,runs,sizeof(runs[0]));
    CHECK(aero_apply_pixel_message(&state,1,&encoded));
    CHECK(aero_initial_frame_complete(&state,1));
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_composition_run(void)
{
    int setup=setup_windows(); if(setup) { return setup; }
    uint32_t blue=0x0073c7e7u,amber=0x00d49a37u;
    struct ipc_message update; pixel_message(&update,1,84*320+186,1,&blue);
    CHECK(aero_apply_pixel_message(&state,0,&update));
    pixel_message(&update,2,4*320+6,1,&amber);
    CHECK(aero_apply_pixel_message(&state,1,&update));
    CHECK(aero_focus_window(&state,1));
    aero_compose_tile(&state,128,128,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[12*AERO_TILE_WIDTH+102]==amber);
    CHECK(aero_focus_window(&state,0));
    aero_compose_tile(&state,128,128,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[12*AERO_TILE_WIDTH+102]==blue);
    CHECK(tile[0]==(aero_palette_for(state.appearance)->secondary&0x00ffffffu));

    uint32_t far=0x0000ff55u;
    pixel_message(&update,1,170*320+310,1,&far);
    CHECK(aero_apply_pixel_message(&state,0,&update));
    aero_compose_tile(&state,256,192,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[34*AERO_TILE_WIDTH+98]==far);
    aero_compose_tile(&state,-64,-32,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(aero_hit_test(&state,-1,-1)==-1);

    /* Graphics events and the compositor share framebuffer-pixel coordinates;
     * confirm the cursor is drawn at that exact position without scaling. */
    CHECK(!aero_pointer_move(&state,850,650,0));
    CHECK(state.pointer_x==850 && state.pointer_y==650 && state.pointer_visible);
    aero_compose_tile(&state,832,640,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[10*AERO_TILE_WIDTH+18]==0x000b1018u);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_drag_run(void)
{
    CHECK(aero_state_init(&state,1024,768));
    CHECK(aero_create_window(&state,0,1,320,180));
    CHECK(aero_pointer_press(&state,100,50)==AERO_ACTION_NONE);
    CHECK(state.pointer_mode==AERO_POINTER_MOVE);
    CHECK(aero_pointer_move(&state,140,90,1));
    CHECK(state.windows[0].x==80 && state.windows[0].y==80);
    CHECK(aero_pointer_release(&state,140,90,0)==-1);
    CHECK(state.windows[0].x==80 && state.windows[0].y==80);

    CHECK(aero_pointer_press(&state,140,90)==AERO_ACTION_NONE);
    CHECK(aero_pointer_move(&state,INT32_MIN,INT32_MIN,1));
    CHECK(state.windows[0].x==(int32_t)AERO_TITLE_VISIBLE_MIN-(int32_t)(320+AERO_FRAME_WIDTH));
    CHECK(state.windows[0].y==0);
    CHECK(aero_pointer_move(&state,INT32_MAX,INT32_MAX,1));
    CHECK(state.windows[0].x==1024-(int32_t)AERO_TITLE_VISIBLE_MIN);
    CHECK(state.windows[0].y==768-(int32_t)AERO_FRAME_TOP);
    CHECK(aero_pointer_release(&state,INT32_MAX,INT32_MAX,0)==-1);
    return 0;
}

static unsigned int resize_case_index;
static int resize_case(int32_t press_x,int32_t press_y,int32_t dx,int32_t dy,
                       uint16_t expected_width,uint16_t expected_height,int32_t expected_x,int32_t expected_y)
{
    if(!aero_state_init(&state,1024,768) || !aero_create_window(&state,0,1,320,180)) { return __LINE__; }
    if(aero_pointer_press(&state,press_x,press_y)!=AERO_ACTION_NONE || state.pointer_mode!=AERO_POINTER_RESIZE) { return __LINE__; }
    if(!aero_pointer_move(&state,press_x+dx,press_y+dy,1)) { return __LINE__; }
    if(aero_pointer_release(&state,press_x+dx,press_y+dy,0)!=0) { return __LINE__; }
    if(state.windows[0].width!=expected_width) { return (int)(1000+resize_case_index*10+1); }
    if(state.windows[0].height!=expected_height) { return (int)(1000+resize_case_index*10+2); }
    if(state.windows[0].x!=expected_x) { return (int)(1000+resize_case_index*10+3); }
    if(state.windows[0].y!=expected_y) { return (int)(1000+resize_case_index*10+4); }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_resize_run(void)
{
    int result;
    resize_case_index=1; result=resize_case(44,44,-20,-10,340,190,20,30); if(result) { return result; }
    resize_case_index=2; result=resize_case(200,41,0,-15,320,195,40,25); if(result) { return result; }
    resize_case_index=3; result=resize_case(364,44,20,-10,340,190,40,30); if(result) { return result; }
    resize_case_index=4; result=resize_case(367,100,15,0,335,180,40,40); if(result) { return result; }
    resize_case_index=5; result=resize_case(364,234,20,15,340,195,40,40); if(result) { return result; }
    resize_case_index=6; result=resize_case(200,237,0,20,320,200,40,40); if(result) { return result; }
    resize_case_index=7; result=resize_case(44,234,-12,15,332,195,28,40); if(result) { return result; }
    resize_case_index=8; result=resize_case(41,100,-16,0,336,180,24,40); if(result) { return result; }

    CHECK(aero_state_init(&state,1024,768));
    CHECK(aero_create_window(&state,0,1,320,180));
    CHECK(aero_pointer_press(&state,367,100)==AERO_ACTION_NONE);
    CHECK(aero_pointer_move(&state,INT32_MAX,100,1));
    CHECK(state.windows[0].width==AERO_CLIENT_WIDTH_MAX);
    CHECK(aero_pointer_release(&state,INT32_MAX,100,0)==0);
    CHECK(aero_pointer_press(&state,40+640+AERO_FRAME_WIDTH-1,100)==AERO_ACTION_NONE);
    CHECK(aero_pointer_move(&state,INT32_MIN,100,1));
    CHECK(state.windows[0].width==AERO_RESIZE_WIDTH_MIN);
    CHECK(aero_pointer_release(&state,INT32_MIN,100,0)==0);
    CHECK(state.windows[0].x==40 && state.windows[0].y==40);
    CHECK(aero_hit_test(&state,100,40+180+AERO_FRAME_HEIGHT-1)==0);
    CHECK(aero_pointer_press(&state,100,40+180+AERO_FRAME_HEIGHT-1)==AERO_ACTION_NONE);
    CHECK(state.pointer_mode==AERO_POINTER_RESIZE && state.resize_edges==AERO_RESIZE_BOTTOM);
    (void)aero_pointer_move(&state,100,INT32_MIN,1);
    CHECK(state.windows[0].height==AERO_RESIZE_HEIGHT_MIN);
    CHECK(aero_pointer_release(&state,100,INT32_MIN,0)==0);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_controls_run(void)
{
    int setup=setup_windows(); if(setup) { return setup; }
    CHECK(aero_focus_window(&state,1));
    CHECK(aero_minimize_window(&state,1));
    CHECK(state.windows[1].minimized && state.focused==0);
    CHECK(aero_hit_test(&state,230,140)==0);
    CHECK(aero_next_focus(&state)==0);
    CHECK(aero_restore_minimized(&state)==1);
    CHECK(!state.windows[1].minimized && state.focused==1 && state.stacking[AERO_APP_COUNT-1]==1);

    int32_t old_x=state.windows[1].x,old_y=state.windows[1].y;
    uint16_t old_width=state.windows[1].width,old_height=state.windows[1].height;
    CHECK(aero_toggle_fullscreen(&state,1));
    struct aero_rect bounds;
    CHECK(aero_window_bounds(&state,1,&bounds));
    CHECK(bounds.x==0 && bounds.y==0 && bounds.width==1024 && bounds.height==768);
    CHECK(aero_hit_test(&state,1000,760)==1);
    CHECK(aero_toggle_fullscreen(&state,1));
    CHECK(state.windows[1].x==old_x && state.windows[1].y==old_y &&
       state.windows[1].width==old_width && state.windows[1].height==old_height && state.focused==1);

    CHECK(aero_minimize_window(&state,1));
    CHECK(aero_minimize_window(&state,0));
    CHECK(state.focused==-1 && aero_next_focus(&state)==-1);
    CHECK(aero_restore_minimized(&state)==0);
    CHECK(aero_restore_minimized(&state)==1);
    CHECK(state.focused==1 && !state.windows[0].minimized && !state.windows[1].minimized);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_resize_protocol_run(void)
{
    CHECK(aero_state_init(&state,1024,768));
    CHECK(aero_create_window(&state,0,1,320,180));
    state.windows[0].width=400; state.windows[0].height=200;
    struct aero_resize request;
    CHECK(!aero_begin_resize_request(&state,0,0,&request));
    CHECK(aero_begin_resize_request(&state,0,1,&request));
    struct ipc_message message={.version=IPC_VERSION,.type=AERO_MESSAGE_RESIZE_ACK,.length=sizeof(request)};
    struct aero_resize ack=request;
    ack.width--; bytes_copy(message.data,&ack,sizeof(ack));
    CHECK(!aero_apply_resize_ack(&state,0,&message));
    ack=request; bytes_copy(message.data,&ack,sizeof(ack));
    message.type=AERO_MESSAGE_RESIZE; CHECK(!aero_apply_resize_ack(&state,0,&message));
    message.type=AERO_MESSAGE_RESIZE_ACK; message.length--; CHECK(!aero_apply_resize_ack(&state,0,&message));
    message.length=sizeof(request); ack.version=2; bytes_copy(message.data,&ack,sizeof(ack)); CHECK(!aero_apply_resize_ack(&state,0,&message));
    ack=request; ack.reserved=1; bytes_copy(message.data,&ack,sizeof(ack)); CHECK(!aero_apply_resize_ack(&state,0,&message));
    ack=request; ack.window_id=2; bytes_copy(message.data,&ack,sizeof(ack)); CHECK(!aero_apply_resize_ack(&state,0,&message));
    ack=request; ack.serial++; bytes_copy(message.data,&ack,sizeof(ack)); CHECK(!aero_apply_resize_ack(&state,0,&message));
    ack=request; ack.width++; bytes_copy(message.data,&ack,sizeof(ack)); CHECK(!aero_apply_resize_ack(&state,0,&message));
    ack=request; ack.height=UINT16_MAX; bytes_copy(message.data,&ack,sizeof(ack)); CHECK(!aero_apply_resize_ack(&state,0,&message));
    ack=request; bytes_copy(message.data,&ack,sizeof(ack));
    message.reserved=1; CHECK(!aero_apply_resize_ack(&state,0,&message));
    message.reserved=0; CHECK(aero_apply_resize_ack(&state,0,&message));
    CHECK(state.windows[0].pixel_width==400 && state.windows[0].pixel_height==200 && !state.windows[0].resize_pending);
    CHECK(!aero_begin_resize_request(&state,0,2,&request));
    CHECK(aero_state_init(&state,1024,768));
    CHECK(aero_create_window(&state,0,1,320,180));
    int32_t saved_x=state.windows[0].x,saved_y=state.windows[0].y;
    state.windows[0].width=400; state.windows[0].height=200;
    CHECK(aero_begin_resize_request(&state,0,3,&request));
    CHECK(aero_cancel_resize_request(&state,0,3));
    CHECK(state.windows[0].width==320 && state.windows[0].height==180 &&
          state.windows[0].x==saved_x && state.windows[0].y==saved_y);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_resize_frame_transaction_run(void)
{
    CHECK(aero_state_init(&state,1024,768));
    CHECK(aero_create_window(&state,0,1,96,64));
    struct aero_window *window=&state.windows[0];
    window->ready=true;
    for(uint32_t i=0;i<96u*64u;++i) { window->pixels[i]=0x00112233u; }
    window->width=128; window->height=80;
    struct aero_resize request;
    CHECK(aero_begin_resize_request(&state,0,1,&request));
    struct ipc_message ack={.version=IPC_VERSION,.type=AERO_MESSAGE_RESIZE_ACK,.length=sizeof(request)};
    bytes_copy(ack.data,&request,sizeof(request));
    CHECK(aero_apply_resize_ack_frame(&state,0,&ack));
    CHECK(window->resize_pending && window->resize_ack_received && window->pixel_width==96 &&
          window->pixel_height==64 && window->pixels[0]==0x00112233u);

    /* The Windows host DLL disables stack probes; keep this 40 KiB fixture off the stack. */
    static uint32_t staged[128u*80u];
    for(uint32_t i=0;i<128u*80u;++i) { staged[i]=0x00010000u|(i&0xffffu); }
    struct ipc_message update;
    uint32_t end=128u*80u;
    while(end>1u) {
        uint32_t count=end-1u;
        if(count>AERO_PIXEL_CHUNK_MAX) { count=AERO_PIXEL_CHUNK_MAX; }
        uint32_t offset=end-count;
        pixel_message_generation(&update,window->id,offset,(uint16_t)count,staged+offset,1);
        CHECK(aero_apply_resize_frame_pixels(&state,0,&update,staged));
        end=offset;
    }
    uint32_t covered=window->frame_covered_pixels;
    pixel_message_generation(&update,window->id,1,1,staged+1,1);
    CHECK(aero_apply_resize_frame_pixels(&state,0,&update,staged));
    CHECK(window->frame_covered_pixels==covered && window->pixels[1]==0x00112233u);
    struct aero_metrics metrics=*aero_metrics_for(state.ui_scale);
    int32_t sample_x=window->x+(int32_t)metrics.window_frame_x+12;
    int32_t sample_y=window->y+(int32_t)metrics.window_title_height+12;
    int32_t tile_x=(sample_x/(int32_t)AERO_TILE_WIDTH)*(int32_t)AERO_TILE_WIDTH;
    int32_t tile_y=(sample_y/(int32_t)AERO_TILE_HEIGHT)*(int32_t)AERO_TILE_HEIGHT;
    aero_compose_base_tile(&state,tile_x,tile_y,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[(uint32_t)(sample_y-tile_y)*AERO_TILE_WIDTH+(uint32_t)(sample_x-tile_x)]==0x00112233u);

    struct aero_resize ready=request;
    struct ipc_message complete={.version=IPC_VERSION,.type=AERO_MESSAGE_RESIZE_FRAME_READY,.length=sizeof(ready)};
    bytes_copy(complete.data,&ready,sizeof(ready));
    CHECK(aero_commit_resize_frame(&state,0,&complete,staged)==AERO_RESIZE_FRAME_INVALID);
    CHECK(window->pixel_width==96 && window->pixel_height==64 && window->pixels[0]==0x00112233u &&
          window->resize_pending);

    struct aero_pixel_run_update run_header={AERO_PROTOCOL_VERSION,1,window->id,0,1,0};
    struct aero_pixel_run run={1,0,staged[0]};
    update=(struct ipc_message){.version=IPC_VERSION,.type=AERO_MESSAGE_PIXEL_RUNS,
        .length=AERO_PIXEL_HEADER_SIZE+sizeof(run)};
    bytes_copy(update.data,&run_header,sizeof(run_header));
    bytes_copy(update.data+AERO_PIXEL_HEADER_SIZE,&run,sizeof(run));
    CHECK(aero_apply_resize_frame_pixels(&state,0,&update,staged));
    CHECK(window->frame_covered_pixels==128u*80u);
    CHECK(aero_commit_resize_frame(&state,0,&complete,staged)==AERO_RESIZE_FRAME_COMMITTED);
    CHECK(window->pixel_width==128 && window->pixel_height==80 && window->frame_generation==1 &&
          !window->resize_pending && !window->resize_ack_received && window->pixels[0]==staged[0] &&
          window->pixels[128u*80u-1u]==staged[128u*80u-1u] && !window->frame_covered_pixels);
    aero_compose_base_tile(&state,tile_x,tile_y,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[(uint32_t)(sample_y-tile_y)*AERO_TILE_WIDTH+(uint32_t)(sample_x-tile_x)]==staged[12u*128u+12u]);
    CHECK(aero_commit_resize_frame(&state,0,&complete,0)==AERO_RESIZE_FRAME_DUPLICATE);

    pixel_message_generation(&update,window->id,0,1,staged,0);
    CHECK(!aero_apply_pixel_message(&state,0,&update));
    window->width=144; window->height=84;
    CHECK(aero_begin_resize_request(&state,0,2,&request));
    /* A compositor staging allocation failure cancels before ACK; preserve
     * the last committed image and restore the old geometry. */
    CHECK(aero_cancel_resize_request(&state,0,2));
    CHECK(window->width==128 && window->height==80 && window->pixel_width==128 &&
          window->pixel_height==80 && window->pixels[0]==staged[0] && !window->resize_pending);

    window->width=160; window->height=90;
    CHECK(aero_begin_resize_request(&state,0,3,&request));
    ack.type=AERO_MESSAGE_RESIZE_ACK; bytes_copy(ack.data,&request,sizeof(request));
    CHECK(aero_apply_resize_ack_frame(&state,0,&ack));
    CHECK(aero_commit_resize_frame(&state,0,&complete,0)==AERO_RESIZE_FRAME_DUPLICATE);
    CHECK(window->resize_pending && window->frame_generation==1 && window->pixel_width==128);
    CHECK(aero_cancel_resize_request(&state,0,3));
    CHECK(window->width==128 && window->height==80 && window->frame_generation==1 &&
          window->pixels[0]==staged[0] && !window->resize_pending);

    window->width=120; window->height=72;
    CHECK(aero_begin_resize_request(&state,0,4,&request));
    ack.type=AERO_MESSAGE_RESIZE_ACK; bytes_copy(ack.data,&request,sizeof(request));
    CHECK(aero_apply_resize_ack_frame(&state,0,&ack));
    aero_remove_window(&state,0);
    CHECK(!window->created && !window->resize_pending);
    CHECK(aero_create_window(&state,0,2,96,64));
    CHECK(window->created && window->id==2 && window->frame_generation==0 &&
          window->pixel_width==96 && window->pixel_height==64 && !window->resize_pending);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_lifecycle_run(void)
{
    CHECK(setup_windows()==0);
    CHECK(aero_pointer_press(&state,100,50)==AERO_ACTION_NONE);
    CHECK(state.pointer_mode==AERO_POINTER_MOVE);
    aero_remove_window(&state,0);
    CHECK(state.pointer_mode==AERO_POINTER_IDLE && state.pointer_slot==-1 && state.focused==1);
    CHECK(!aero_pointer_move(&state,140,90,1));

    CHECK(aero_pointer_press(&state,544,314)==AERO_ACTION_NONE);
    CHECK(state.pointer_mode==AERO_POINTER_RESIZE);
    CHECK(aero_pointer_move(&state,567,337,1));
    CHECK(aero_pointer_release(&state,567,337,0)==1);
    struct aero_resize request;
    CHECK(aero_begin_resize_request(&state,1,1,&request));
    aero_remove_window(&state,1);
    CHECK(!state.windows[1].created && !state.windows[1].resize_pending && state.pointer_mode==AERO_POINTER_IDLE);
    CHECK(aero_create_window(&state,1,3,320,180));
    CHECK(state.windows[1].pixel_width==320 && state.windows[1].pixel_height==180);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_repeat_run(void)
{
    CHECK(aero_state_init(&state,1024,768));
    for(uint32_t iteration=1;iteration<=500;++iteration) {
        CHECK(aero_create_window(&state,0,iteration,64,40));
        CHECK(aero_focus_window(&state,0));
        CHECK(aero_pointer_press(&state,60,50)==AERO_ACTION_NONE);
        CHECK(state.pointer_mode==AERO_POINTER_MOVE);
        CHECK(aero_pointer_move(&state,70,60,1));
        CHECK(aero_pointer_release(&state,70,60,0)==-1);
        CHECK(state.windows[0].x==50 && state.windows[0].y==50);
        CHECK(aero_pointer_press(&state,121,60)==AERO_ACTION_NONE);
        CHECK(state.pointer_mode==AERO_POINTER_RESIZE);
        CHECK(aero_pointer_move(&state,120,60,1));
        CHECK(state.windows[0].width==AERO_RESIZE_WIDTH_MIN);
        CHECK(aero_pointer_release(&state,120,60,0)==0);
        CHECK(aero_toggle_fullscreen(&state,0));
        CHECK(aero_toggle_fullscreen(&state,0));
        CHECK(aero_minimize_window(&state,0));
        CHECK(aero_restore_minimized(&state)==0);
        aero_remove_window(&state,0);
        CHECK(state.focused==-1 && aero_hit_test(&state,40,40)==-1);
    }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_remove_run(void)
{
    int setup=setup_windows(); if(setup) { return setup; }
    aero_remove_window(&state,1);
    CHECK(state.focused==0 && aero_hit_test(&state,230,140)==0);
    aero_remove_window(&state,0);
    CHECK(state.focused==-1 && aero_hit_test(&state,30,50)==-1);
    return 0;
}
