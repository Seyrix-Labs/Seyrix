#include <seyrix/libc.h>
#include <seyrix/graphics.h>
#include <seyrix/ipc.h>
#include <limits.h>
#include "../../aero/core.h"
#include "../../aero/core.c"

struct aero_client {
    uint64_t channel;
    int64_t pid;
    uint32_t app_id;
    bool connected, registered, ready;
};

static struct aero_state desktop;
static struct aero_client clients[AERO_APP_COUNT];
static struct gfx_display display;
static uint32_t tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT];
static uint64_t lease, output_surface, next_window_id=1;
static bool ready_reported, fatal_error;

static void log_number(const char *prefix,int64_t value)
{
    (void)print(prefix); print_integer(value); (void)putchar('\n');
}

static bool present_tile(int32_t x,int32_t y)
{
    aero_compose_tile(&desktop,x,y,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile);
    if(gfx_present(lease,output_surface,x,y)<0) { fatal_error=true; return false; }
    return true;
}

static bool redraw_rect(int32_t x,int32_t y,uint32_t width,uint32_t height)
{
    if(!width || !height) { return true; }
    int64_t left=x,top=y,right=(int64_t)x+width,bottom=(int64_t)y+height;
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

static bool redraw_window(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT || !desktop.windows[slot].created) { return true; }
    const struct aero_window *window=&desktop.windows[slot];
    return redraw_rect(window->x,window->y,window->width+AERO_FRAME_WIDTH,window->height+AERO_FRAME_HEIGHT);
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

static int send_to_client(unsigned int slot,uint32_t type,const void *payload,uint32_t length)
{
    if(slot>=AERO_APP_COUNT || !clients[slot].connected || length>IPC_PAYLOAD) { return -SEYRIX_ERR_BADF; }
    struct ipc_message message={.version=IPC_VERSION,.type=type,.length=length};
    if(length) { memcpy(message.data,payload,length); }
    /* A stopped or uncooperative client cannot stall the compositor. Input is
     * bounded by the IPC queue and may be dropped when that queue is full. */
    return (int)ipc_send(clients[slot].channel,&message,IPC_NONBLOCK);
}

static void send_focus_state(void)
{
    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
        if(!clients[slot].connected || !desktop.windows[slot].created) { continue; }
        struct aero_focus focus={AERO_PROTOCOL_VERSION,desktop.focused==(int8_t)slot,desktop.windows[slot].id};
        (void)send_to_client(slot,AERO_MESSAGE_FOCUS,&focus,sizeof(focus));
    }
}

static void change_focus(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT || !desktop.windows[slot].created) { return; }
    if(!aero_focus_window(&desktop,slot)) { return; }
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) { (void)redraw_window(i); }
    send_focus_state();
}

static bool start_client(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT) { return false; }
    struct ipc_pair pair;
    if(ipc_pair_create(&pair)<0) { return false; }
    const char *argv_one[]={"aero-one"};
    const char *argv_two[]={"aero-two"};
    const char *const *argv=slot ? argv_two : argv_one;
    const char *path=slot ? "/bin/aero-two" : "/bin/aero-one";
    int64_t pid=spawn_ipc(path,1,argv,pair.side[1]);
    if(pid<0) {
        (void)ipc_close(pair.side[0]); (void)ipc_close(pair.side[1]);
        return false;
    }
    clients[slot]=(struct aero_client){.channel=pair.side[0],.pid=pid,.app_id=slot+1,.connected=true};
    return true;
}

static void disconnect_client(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT) { return; }
    struct aero_client *client=&clients[slot];
    int32_t x=0,y=0; uint32_t width=0,height=0;
    if(desktop.windows[slot].created) {
        const struct aero_window *window=&desktop.windows[slot];
        x=window->x; y=window->y; width=window->width+AERO_FRAME_WIDTH; height=window->height+AERO_FRAME_HEIGHT;
        aero_remove_window(&desktop,slot);
        (void)redraw_rect(x,y,width,height);
        send_focus_state();
    }
    if(client->connected) { (void)ipc_close(client->channel); }
    client->connected=false; client->channel=0; client->registered=false; client->ready=false;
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
        if(request.version!=AERO_PROTOCOL_VERSION || request.reserved || request.app_id!=client->app_id) { disconnect_protocol_error(slot); return; }
        client->registered=true;
        struct aero_registered response={AERO_PROTOCOL_VERSION,0,client->app_id};
        if(send_to_client(slot,AERO_MESSAGE_REGISTERED,&response,sizeof(response))<0) { disconnect_protocol_error(slot); }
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
        bool focused=desktop.focused<0 || slot==AERO_APP_TWO-1;
        if(focused) {
            (void)aero_focus_window(&desktop,slot);
            for(unsigned int i=0;i<AERO_APP_COUNT;++i) { (void)redraw_window(i); }
        } else { (void)redraw_window(slot); }
        struct aero_created response={AERO_PROTOCOL_VERSION,0,id};
        if(send_to_client(slot,AERO_MESSAGE_CREATED,&response,sizeof(response))<0) { disconnect_protocol_error(slot); return; }
        if(focused) { send_focus_state(); }
        return;
    }
    if(message->type==AERO_MESSAGE_PIXELS) {
        if(!aero_apply_pixel_message(&desktop,slot,message)) { disconnect_protocol_error(slot); return; }
        (void)redraw_window(slot);
        return;
    }
    if(message->type==AERO_MESSAGE_READY) {
        struct aero_ready ready;
        if(!validate_control(message,AERO_MESSAGE_READY,sizeof(ready)) || !desktop.windows[slot].created) { disconnect_protocol_error(slot); return; }
        memcpy(&ready,message->data,sizeof(ready));
        if(ready.version!=AERO_PROTOCOL_VERSION || ready.reserved || ready.window_id!=desktop.windows[slot].id) { disconnect_protocol_error(slot); return; }
        client->ready=true; desktop.windows[slot].ready=true;
        if(!ready_reported && clients[0].ready && clients[1].ready) { puts("AERO_COMPOSITOR_READY"); ready_reported=true; }
        return;
    }
    if(message->type==AERO_MESSAGE_CLOSE_REQUEST) {
        struct aero_close request;
        if(!validate_control(message,AERO_MESSAGE_CLOSE_REQUEST,sizeof(request)) || !desktop.windows[slot].created) { disconnect_protocol_error(slot); return; }
        memcpy(&request,message->data,sizeof(request));
        if(request.version!=AERO_PROTOCOL_VERSION || request.reserved || request.window_id!=desktop.windows[slot].id) { disconnect_protocol_error(slot); return; }
        int32_t x=desktop.windows[slot].x,y=desktop.windows[slot].y;
        uint32_t width=desktop.windows[slot].width+AERO_FRAME_WIDTH,height=desktop.windows[slot].height+AERO_FRAME_HEIGHT;
        aero_remove_window(&desktop,slot);
        (void)redraw_rect(x,y,width,height); send_focus_state();
        struct aero_close ack={AERO_PROTOCOL_VERSION,0,request.window_id};
        if(send_to_client(slot,AERO_MESSAGE_CLOSED,&ack,sizeof(ack))<0) { disconnect_client(slot); }
        return;
    }
    disconnect_protocol_error(slot);
}

static void receive_client(unsigned int slot)
{
    if(slot>=AERO_APP_COUNT || !clients[slot].connected) { return; }
    struct ipc_message message;
    int64_t result=ipc_receive(clients[slot].channel,&message,IPC_NONBLOCK);
    if(result==-SEYRIX_ERR_AGAIN) { return; }
    if(result==-SEYRIX_ERR_PIPE) { disconnect_client(slot); return; }
    if(result<0) { disconnect_protocol_error(slot); return; }
    handle_client_message(slot,&message);
}

static int next_focus(void)
{
    if(desktop.focused<0) {
        for(unsigned int i=0;i<AERO_APP_COUNT;++i) { if(desktop.windows[i].created) { return (int)i; } }
        return -1;
    }
    for(unsigned int step=1;step<=AERO_APP_COUNT;++step) {
        unsigned int slot=((unsigned int)desktop.focused+step)%AERO_APP_COUNT;
        if(desktop.windows[slot].created) { return (int)slot; }
    }
    return -1;
}

static void route_key(const struct gfx_event *event)
{
    if(event->type!=GFX_KEY || !event->value) { return; }
    if(event->code==AERO_KEY_TAB) {
        int slot=next_focus(); if(slot>=0) { change_focus((unsigned int)slot); }
        return;
    }
    if(desktop.focused<0 || !desktop.windows[(unsigned int)desktop.focused].created) { return; }
    unsigned int slot=(unsigned int)desktop.focused;
    struct aero_key key={AERO_PROTOCOL_VERSION,1,desktop.windows[slot].id,event->code};
    (void)send_to_client(slot,AERO_MESSAGE_KEY,&key,sizeof(key));
}

static void route_mouse(const struct gfx_event *event)
{
    if(event->type!=GFX_MOVE && event->type!=GFX_BUTTON) { return; }
    int32_t old_x=desktop.pointer_x,old_y=desktop.pointer_y;
    desktop.pointer_x=event->x; desktop.pointer_y=event->y; desktop.pointer_visible=true;
    (void)redraw_rect(old_x-1,old_y-1,12,14);
    (void)redraw_rect(desktop.pointer_x-1,desktop.pointer_y-1,12,14);
    if(event->type==GFX_BUTTON && event->code==0 && event->value) {
        int slot=aero_hit_test(&desktop,event->x,event->y);
        if(slot>=0) { change_focus((unsigned int)slot); }
    }
    int slot=aero_hit_test(&desktop,event->x,event->y);
    if(slot<0 || !clients[(unsigned int)slot].connected) { return; }
    const struct aero_window *window=&desktop.windows[(unsigned int)slot];
    int32_t local_x=event->x-window->x-(int32_t)AERO_FRAME_X;
    int32_t local_y=event->y-window->y-(int32_t)AERO_FRAME_TOP;
    if(local_x<0 || local_y<0 || local_x>=window->width || local_y>=window->height) { return; }
    struct aero_mouse mouse={AERO_PROTOCOL_VERSION,(uint16_t)event->type,window->id,(int16_t)local_x,(int16_t)local_y,event->buttons,event->code,event->value};
    (void)send_to_client((unsigned int)slot,AERO_MESSAGE_MOUSE,&mouse,sizeof(mouse));
}

static void handle_graphics_event(const struct gfx_event *event)
{
    if(event->type==GFX_KEY) { route_key(event); return; }
    if(event->type==GFX_MOVE || event->type==GFX_BUTTON) { route_mouse(event); return; }
    if(event->type==GFX_RESYNC) {
        int32_t old_x=desktop.pointer_x,old_y=desktop.pointer_y;
        desktop.pointer_x=event->x; desktop.pointer_y=event->y; desktop.pointer_visible=true;
        (void)redraw_rect(old_x-1,old_y-1,12,14);
        (void)redraw_rect(desktop.pointer_x-1,desktop.pointer_y-1,12,14);
    }
}

static void drain_graphics(void)
{
    for(;;) {
        struct gfx_event event;
        int64_t result=gfx_event(lease,&event);
        if(result<0) { fatal_error=true; return; }
        if(!result) { return; }
        handle_graphics_event(&event);
    }
}

static bool finish_resources(void)
{
    if(lease && gfx_release(lease)<0) { return false; }
    lease=0; output_surface=0;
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

int main(void)
{
    int64_t queried=gfx_query(&display);
    if(queried<0 || display.reserved || display.format!=GFX_XRGB8888 ||
       display.surface_width<AERO_TILE_WIDTH || display.surface_height<AERO_TILE_HEIGHT ||
       !aero_state_init(&desktop,display.width,display.height)) {
        puts("AERO_DISPLAY_UNSUPPORTED"); exit(2);
    }
    lease=gfx_acquire();
    if(lease<=0) { puts("AERO_GRAPHICS_ACQUIRE_FAILED"); exit(3); }
    struct gfx_surface output={.buffer=(uint64_t)tile,.width=AERO_TILE_WIDTH,.height=AERO_TILE_HEIGHT,
        .stride=AERO_TILE_WIDTH*4,.format=GFX_XRGB8888};
    int64_t created=gfx_create(lease,&output);
    if(created<=0) { (void)gfx_release(lease); puts("AERO_SURFACE_CREATE_FAILED"); exit(4); }
    output_surface=(uint64_t)created;
    if(!redraw_desktop()) { fatal_error=true; }

    clients[0].app_id=AERO_APP_ONE; clients[1].app_id=AERO_APP_TWO;
    bool first=start_client(0),second=start_client(1);
    if(!first || !second) { puts("AERO_APP_START_FAILED"); fatal_error=true; }

    while((clients[0].connected || clients[1].connected) && !fatal_error) {
        reap_clients();
        struct gfx_ipc_wait_set set={0};
        unsigned int slots[AERO_APP_COUNT],count=0;
        for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) {
            if(clients[slot].connected) { set.handles[count]=clients[slot].channel; slots[count++]=slot; }
        }
        int64_t ready;
        if(count) {
            set.count=count;
            ready=gfx_wait_any_set(lease,&set,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET);
        } else {
            ready=gfx_wait_any(lease,0,GFX_WAIT_GRAPHICS);
        }
        if(ready<0) { fatal_error=true; break; }
        if((ready&GFX_WAIT_GRAPHICS)!=0) { drain_graphics(); }
        for(unsigned int i=0;i<count;++i) {
            if((ready&(UINT64_C(1)<<(i+1)))!=0) { receive_client(slots[i]); }
        }
        reap_clients();
    }

    for(unsigned int slot=0;slot<AERO_APP_COUNT;++slot) { if(clients[slot].connected) { disconnect_client(slot); } }
    reap_clients();
    bool no_children=!clients[0].pid && !clients[1].pid;
    bool graphics_clean=finish_resources();
    bool channels_clean=ipc_resources_clean();
    if(graphics_clean) { puts("AERO_GRAPHICS_CLEANUP PASS"); }
    if(channels_clean) { puts("AERO_IPC_CLEANUP PASS"); }
    if(no_children && graphics_clean && channels_clean && !fatal_error) {
        puts("AERO_COMPOSITOR_EXIT PASS");
        return 0;
    }
    puts("AERO_COMPOSITOR_EXIT FAIL");
    exit(10);
}
