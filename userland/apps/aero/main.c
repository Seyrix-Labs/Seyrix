#include <seyrix/libc.h>
#include <seyrix/graphics.h>
#include <seyrix/ipc.h>
#include "../../aero/protocol.h"

#ifndef AERO_APP_ID
#error AERO_APP_ID must identify this demo application
#endif

#define APP_WIDTH_INITIAL 320u
#define APP_HEIGHT_INITIAL 180u

static uint32_t pixels[AERO_CLIENT_WIDTH_MAX*AERO_CLIENT_HEIGHT_MAX];
static uint16_t client_width=APP_WIDTH_INITIAL,client_height=APP_HEIGHT_INITIAL;
static uint64_t channel;
static uint32_t window_id,frame_generation;
static bool focused, resized_once;
static bool accent;

static int send_message(uint32_t type,const void *payload,uint32_t length)
{
    if(length>IPC_PAYLOAD) { return -1; }
    struct ipc_message message={.version=IPC_VERSION,.type=type,.length=length};
    if(length) { memcpy(message.data,payload,length); }
    return (int)ipc_send(channel,&message,0);
}

static int receive_message(struct ipc_message *message)
{
    int64_t result=ipc_receive(channel,message,0);
    if(result<0) { return (int)result; }
    return message->version==IPC_VERSION && !message->reserved && message->length<=IPC_PAYLOAD ? 0 : -1;
}

static int receive_expected(uint32_t type,void *payload,uint32_t length)
{
    struct ipc_message message;
    if(receive_message(&message) || message.type!=type || message.length!=length) { return -1; }
    if(length) { memcpy(payload,message.data,length); }
    return 0;
}

static void draw_pixels(void)
{
    uint32_t base=AERO_APP_ID==AERO_APP_ONE ? 0x0073c7e7u : 0x00d49a37u;
    uint32_t dark=AERO_APP_ID==AERO_APP_ONE ? 0x00256b8du : 0x00734d24u;
    for(uint32_t y=0;y<client_height;++y) {
        for(uint32_t x=0;x<client_width;++x) {
            uint32_t color=base;
            if(x<4 || y<3 || x>=client_width-4 || y>=client_height-3) { color=dark; }
            else if((AERO_APP_ID==AERO_APP_ONE && x>=48 && x<104 && y>=36 && y<84) ||
                    (AERO_APP_ID==AERO_APP_TWO && x>=172 && x<228 && y>=88 && y<136)) {
                bool stripe=((x+y)&3u)==0;
                color=stripe ? 0x00f0f4f7u : dark;
            }
            if(x>=36 && x<52 && y>=18 && y<34) {
                color=accent ? (AERO_APP_ID==AERO_APP_ONE ? 0x00a2ef75u : 0x00ef63d0u) : base;
            }
            if(resized_once && x>=client_width-24 && x<client_width-12 &&
               y>=client_height-24 && y<client_height-12) { color=0x00f0e050u; }
            pixels[y*client_width+x]=color;
        }
    }
}

static int send_pixel_span(uint32_t offset,uint16_t count)
{
    struct ipc_message message={.version=IPC_VERSION,.type=AERO_MESSAGE_PIXELS};
    struct aero_pixel_update header={AERO_PROTOCOL_VERSION,(uint16_t)frame_generation,window_id,offset,count,
                                     (uint16_t)(frame_generation>>16)};
    uint32_t total=(uint32_t)client_width*client_height;
    if(!count || count>AERO_PIXEL_CHUNK_MAX || offset>=total || count>total-offset) { return -1; }
    message.length=AERO_PIXEL_HEADER_SIZE+(uint32_t)count*sizeof(uint32_t);
    memcpy(message.data,&header,sizeof(header));
    memcpy(message.data+sizeof(header),pixels+offset,(size_t)count*sizeof(uint32_t));
    return (int)ipc_send(channel,&message,0);
}

static int send_initial_pixels(void)
{
    uint32_t total=(uint32_t)client_width*client_height;
    for(uint32_t offset=0;offset<total;) {
        uint32_t count=total-offset;
        if(count>AERO_PIXEL_CHUNK_MAX) { count=AERO_PIXEL_CHUNK_MAX; }
        if(send_pixel_span(offset,(uint16_t)count)<0) { return -1; }
        offset+=count;
    }
    return 0;
}

static int send_accent(void)
{
    for(uint32_t y=18;y<34 && y<client_height;++y) {
        if(send_pixel_span(y*client_width+36,16)<0) { return -1; }
    }
    return 0;
}

static int request_close(void)
{
    struct aero_close close={AERO_PROTOCOL_VERSION,0,window_id};
    if(send_message(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close))<0) { return -1; }
    struct aero_close ack;
    if(receive_expected(AERO_MESSAGE_CLOSED,&ack,sizeof(ack)) || ack.version!=AERO_PROTOCOL_VERSION ||
       ack.reserved || ack.window_id!=window_id) { return -1; }
    return 0;
}

static int handle_server_message(const struct ipc_message *message)
{
    if(message->type==AERO_MESSAGE_CLOSE_REQUEST) {
        struct aero_close close;
        if(message->length!=sizeof(close)) { return -1; }
        memcpy(&close,message->data,sizeof(close));
        if(close.version!=AERO_PROTOCOL_VERSION || close.reserved || close.window_id!=window_id) { return -1; }
        return send_message(AERO_MESSAGE_CLOSED,&close,sizeof(close))<0 ? -1 : 1;
    }
    if(message->type==AERO_MESSAGE_CLOSED) {
        struct aero_close close;
        if(message->length!=sizeof(close)) { return -1; }
        memcpy(&close,message->data,sizeof(close));
        return close.version==AERO_PROTOCOL_VERSION && !close.reserved && close.window_id==window_id ? 1 : -1;
    }
    if(message->type==AERO_MESSAGE_FOCUS) {
        struct aero_focus focus;
        if(message->length!=sizeof(focus)) { return -1; }
        memcpy(&focus,message->data,sizeof(focus));
        if(focus.version!=AERO_PROTOCOL_VERSION || focus.window_id!=window_id || focus.focused>1) { return -1; }
        focused=focus.focused!=0;
        return 0;
    }
    if(message->type==AERO_MESSAGE_KEY) {
        struct aero_key key;
        if(message->length!=sizeof(key)) { return -1; }
        memcpy(&key,message->data,sizeof(key));
        if(key.version!=AERO_PROTOCOL_VERSION || key.window_id!=window_id || key.pressed>1) { return -1; }
        if(!key.pressed || !focused) { return 0; }
        if(key.usage==AERO_KEY_ESCAPE) { return request_close() ? -1 : 1; }
        if(AERO_APP_ID==AERO_APP_TWO && key.usage==AERO_KEY_F12) {
            __asm__ volatile("ud2");
            for(;;) { }
        }
        accent=!accent;
        draw_pixels();
        return send_accent()<0 ? -1 : 0;
    }
    if(message->type==AERO_MESSAGE_MOUSE) {
        struct aero_mouse mouse;
        if(message->length!=sizeof(mouse)) { return -1; }
        memcpy(&mouse,message->data,sizeof(mouse));
        if(mouse.version!=AERO_PROTOCOL_VERSION || mouse.window_id!=window_id ||
           mouse.x<0 || mouse.y<0 || mouse.x>=(int16_t)client_width || mouse.y>=(int16_t)client_height) { return -1; }
        pixels[(uint32_t)mouse.y*client_width+(uint32_t)mouse.x]=0x00ffffffu;
        return send_pixel_span((uint32_t)mouse.y*client_width+(uint32_t)mouse.x,1)<0 ? -1 : 0;
    }
    if(message->type==AERO_MESSAGE_RESIZE) {
        struct aero_resize resize;
        if(message->length!=sizeof(resize)) { return -1; }
        memcpy(&resize,message->data,sizeof(resize));
        if(resize.version!=AERO_PROTOCOL_VERSION || resize.reserved || resize.window_id!=window_id || !resize.serial ||
           resize.width<AERO_RESIZE_WIDTH_MIN || resize.width>AERO_CLIENT_WIDTH_MAX ||
           resize.height<AERO_RESIZE_HEIGHT_MIN || resize.height>AERO_CLIENT_HEIGHT_MAX) { return -1; }
        client_width=resize.width; client_height=resize.height;
        resized_once=true;
        if(send_message(AERO_MESSAGE_RESIZE_ACK,&resize,sizeof(resize))<0) { return -1; }
        frame_generation=resize.serial;
        draw_pixels();
        if(send_initial_pixels()<0) { return -1; }
        return send_message(AERO_MESSAGE_RESIZE_FRAME_READY,&resize,sizeof(resize))<0 ? -1 : 0;
    }
    return -1;
}

int main(void)
{
    int64_t inherited=ipc_inherited();
    if(inherited<0) { exit(96); }
    channel=(uint64_t)inherited;
    if(gfx_acquire()!=-SEYRIX_ERR_ACCESS) { exit(97); }
    struct aero_register registration={AERO_PROTOCOL_VERSION,AERO_APP_ID,AERO_CAP_RESIZE|AERO_CAP_RESIZE_FRAME};
    if(send_message(AERO_MESSAGE_REGISTER,&registration,sizeof(registration))<0) { exit(2); }
    struct aero_registered registered;
    if(receive_expected(AERO_MESSAGE_REGISTERED,&registered,sizeof(registered)) ||
       registered.version!=AERO_PROTOCOL_VERSION || registered.reserved || registered.app_id!=AERO_APP_ID) { exit(3); }

    struct aero_create create={AERO_PROTOCOL_VERSION,APP_WIDTH_INITIAL,APP_HEIGHT_INITIAL,0};
    if(send_message(AERO_MESSAGE_CREATE,&create,sizeof(create))<0) { exit(4); }
    struct aero_created created;
    if(receive_expected(AERO_MESSAGE_CREATED,&created,sizeof(created)) ||
       created.version!=AERO_PROTOCOL_VERSION || created.reserved || !created.window_id) { exit(5); }
    window_id=created.window_id;

    draw_pixels();
    if(send_initial_pixels()<0) { exit(6); }
    struct aero_ready ready={AERO_PROTOCOL_VERSION,0,window_id};
    if(send_message(AERO_MESSAGE_READY,&ready,sizeof(ready))<0) { exit(7); }

    for(;;) {
        struct ipc_message message;
        int received=receive_message(&message);
        if(received==-SEYRIX_ERR_PIPE) { exit(0); }
        if(received) { exit(8); }
        int handled=handle_server_message(&message);
        if(handled<0) { exit(9); }
        if(handled>0) { exit(0); }
    }
}
