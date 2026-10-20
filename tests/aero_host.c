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

static void pixel_message(struct ipc_message *message,uint32_t id,uint32_t offset,uint16_t count,const uint32_t *colors)
{
    *message=(struct ipc_message){.version=IPC_VERSION,.type=AERO_MESSAGE_PIXELS};
    struct aero_pixel_update header={AERO_PROTOCOL_VERSION,0,id,offset,count,0};
    message->length=AERO_PIXEL_HEADER_SIZE+(uint32_t)count*sizeof(uint32_t);
    bytes_copy(message->data,&header,sizeof(header));
    if(colors) { bytes_copy(message->data+sizeof(header),colors,(unsigned int)count*sizeof(uint32_t)); }
}

static struct aero_state state;
static uint32_t tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT];

static int setup_windows(void)
{
    if(!aero_state_init(&state,1024,768)) { return __LINE__; }
    if(!aero_create_window(&state,0,1,48,24)) { return __LINE__; }
    if(!aero_focus_window(&state,0)) { return __LINE__; }
    if(!aero_create_window(&state,1,2,48,24)) { return __LINE__; }
    if(!aero_focus_window(&state,1)) { return __LINE__; }
    if(state.stacking[1]!=1 || state.focused!=1 || aero_hit_test(&state,75,60)!=1) { return __LINE__; }
    if(!aero_focus_window(&state,0) || aero_hit_test(&state,75,60)!=0) { return __LINE__; }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_bounds_run(void)
{
    if(aero_state_init(&state,63,48) || aero_state_init(&state,5000,768)) { return __LINE__; }
    if(!aero_state_init(&state,1024,768)) { return __LINE__; }
    if(aero_create_window(&state,0,0,48,24) || aero_create_window(&state,0,1,0,24) ||
       aero_create_window(&state,0,1,AERO_CLIENT_WIDTH_MAX+1,24)) { return __LINE__; }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_update_run(void)
{
    int setup=setup_windows(); if(setup) { return setup; }
    uint32_t primary=0x0073c7e7u;
    struct ipc_message valid; pixel_message(&valid,1,2*48+2,1,&primary);
    CHECK(aero_apply_pixel_message(&state,0,&valid));
    CHECK(state.windows[0].pixels[98]==primary);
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
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_composition_run(void)
{
    int setup=setup_windows(); if(setup) { return setup; }
    uint32_t primary=0x0073c7e7u;
    struct ipc_message valid; pixel_message(&valid,1,2*48+2,1,&primary);
    CHECK(aero_apply_pixel_message(&state,0,&valid));
    aero_compose_tile(&state,0,0,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[36*AERO_TILE_WIDTH+30]==0x00ffffffu && tile[36*AERO_TILE_WIDTH+33]==0x00ffffffu);
    CHECK(tile[48*AERO_TILE_WIDTH+30]==primary);
    CHECK(tile[60*AERO_TILE_WIDTH+75]==0x00212933u);
    CHECK(aero_focus_window(&state,1));
    aero_compose_tile(&state,0,0,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[60*AERO_TILE_WIDTH+75]==0x002e78b9u);
    aero_compose_tile(&state,128,0,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(tile[0]==0x00151d29u);
    aero_compose_tile(&state,-64,-32,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    CHECK(aero_hit_test(&state,-1,-1)==-1);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_host_remove_run(void)
{
    int setup=setup_windows(); if(setup) { return setup; }
    aero_remove_window(&state,1);
    CHECK(state.focused==0 && aero_hit_test(&state,75,60)==0);
    aero_remove_window(&state,0);
    CHECK(state.focused==-1 && aero_hit_test(&state,30,50)==-1);
    return 0;
}
