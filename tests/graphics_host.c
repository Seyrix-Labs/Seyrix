#include <seyrix/graphics.h>
#include <seyrix/usb.h>
#include <seyrix/process.h>
#include <seyrix/syscall.h>
#include <seyrix/sync.h>
#include <seyrix/usercopy.h>
#include <seyrix/framebuffer.h>
#include <seyrix/fb_layout.h>
#include <seyrix/ipc.h>
int64_t seyrix_syscall6(uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);
#include "../userland/libc/include/seyrix/graphics.h"
static uint64_t now;
void *memset(void *pointer,int value,size_t length)
{ uint8_t *p=pointer; for(size_t i=0;i<length;++i) {p[i]=(uint8_t)value;} return pointer; }
void *memcpy(void *out,const void *in,size_t length)
{ uint8_t *d=out;const uint8_t *s=in;for(size_t i=0;i<length;++i) {d[i]=s[i];}return out; }
uint64_t kernel_time_ns(void) { return now; }
uint64_t latency_time_ns(void) { return now; }
uint64_t latency_clock_tsc_hz(void) { return 0; }
uint64_t latency_clock_resolution_ns(void) { return 10000000; }
uint64_t timer_period_ns(void) { return 10000000; }
uint64_t thread_current_id(void) { return 1; }
bool thread_wake_event(uint64_t id) { (void)id; return true; }
bool thread_wake(uint64_t id) { (void)id; return true; }
static void host_block_action(void);
void arch_syscall_block(void) { host_block_action(); }
static uint8_t ram[2u*1024u*1024u];
static bool mode,available=true,fail_copy;
static unsigned int presentations,restores;
static unsigned int presented_width,presented_height;
static uint32_t first;
static int32_t dest_x,dest_y;
void log_hex(const char *label,uint64_t value) { (void)label; (void)value; }
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state f) { (void)f; }
bool usercopy_from(void *dst,uint64_t src,size_t n)
{
    if(fail_copy || src<0x400000 || src-0x400000>sizeof(ram) || n>sizeof(ram)-(src-0x400000)) { return false; }
    uint8_t *d=dst; for(size_t i=0;i<n;++i) { d[i]=ram[src-0x400000+i]; } return true;
}
bool usercopy_to(uint64_t dst,const void *src,size_t n)
{
    if(fail_copy || dst<0x400000 || dst-0x400000>sizeof(ram) || n>sizeof(ram)-(dst-0x400000)) { return false; }
    const uint8_t *s=src; for(size_t i=0;i<n;++i) { ram[dst-0x400000+i]=s[i]; } return true;
}
bool framebuffer_graphics_info(struct gfx_display *d)
{ *d=(struct gfx_display){1024,768,GFX_XRGB8888,GFX_WIDTH_MAX,GFX_HEIGHT_MAX,0}; return available; }
void framebuffer_graphics_mode(bool enabled) { mode=enabled; restores+=!enabled; }
uint64_t framebuffer_graphics_present(const uint32_t *p,unsigned int w,unsigned int h,int32_t x,int32_t y)
{
    ++presentations;presented_width=w;presented_height=h;first=p[0];dest_x=x;dest_y=y;
    int64_t left=x,right=(int64_t)x+w,top=y,bottom=(int64_t)y+h;
    if(left<0) { left=0; } if(top<0) { top=0; }
    if(right>1024) { right=1024; } if(bottom>768) { bottom=768; }
    return left<right && top<bottom ? (uint64_t)(right-left)*(uint64_t)(bottom-top)*4u : 0;
}
static struct process p={.pid=11,.stdio=true,.capabilities=PROCESS_CAP_GRAPHICS},other={.pid=12,.stdio=true,.capabilities=PROCESS_CAP_GRAPHICS},third={.pid=13,.stdio=true},fourth={.pid=14,.stdio=true};
static int64_t call(struct process *process,uint64_t op,uint64_t token,uint64_t argument)
{ struct syscall_frame f={.rdi=op,.rsi=token,.rdx=argument};return graphics_syscall(&f,process); }
static int64_t ipc_call(struct process *process,uint64_t op,uint64_t handle,uint64_t argument,uint64_t flags)
{ struct syscall_frame f={.rdi=op,.rsi=handle,.rdx=argument,.r10=flags};return ipc_syscall(&f,process); }
static int64_t wait_any_call(struct process *process,uint64_t graphics_token,uint64_t ipc_handle,uint64_t sources)
{ struct syscall_frame f={.rdi=GFX_WAIT_ANY,.rsi=graphics_token,.rdx=ipc_handle,.r10=sources};return graphics_syscall(&f,process); }
static int64_t wait_any_set_call(struct process *process,uint64_t graphics_token,uint64_t set_address,uint64_t sources)
{ struct syscall_frame f={.rdi=GFX_WAIT_ANY,.rsi=graphics_token,.rdx=set_address,.r10=sources};return graphics_syscall(&f,process); }
enum { BLOCK_DEFAULT, BLOCK_GRAPHICS, BLOCK_IPC, BLOCK_BOTH, BLOCK_CLOSE_PEER, BLOCK_REVOKE_GRAPHICS,
       BLOCK_DISCONNECT, BLOCK_TERMINATE, BLOCK_FAULT, BLOCK_CLOSE_SELF, BLOCK_IPC_SET_FIRST,
       BLOCK_IPC_SET_SECOND, BLOCK_IPC_SET_THIRD, BLOCK_IPC_SET_BOTH, BLOCK_IPC_SET_ALL,
       BLOCK_CLOSE_SET_SECOND };
static unsigned int block_action,block_calls;
static uint64_t wait_owner_handle,wait_peer_handle;
static uint64_t wait_set_owner_handles[3],wait_set_peer_handles[3];
static struct ipc_message wait_message={.version=IPC_VERSION,.type=77,.length=1,.data={0x5a}};
static void send_wait_message(uint64_t handle)
{
    (void)usercopy_to(0x400100,&wait_message,sizeof(wait_message));
    struct process *sender=ipc_owned(&other,handle) ? &other : ipc_owned(&third,handle) ? &third : &fourth;
    (void)ipc_call(sender,IPC_SEND,handle,0x400100,0);
}
static void host_block_action(void)
{
    ++block_calls;
    unsigned int action=block_action; block_action=BLOCK_DEFAULT;
    if(action==BLOCK_DEFAULT) { graphics_key(42,true,0); }
    if(action==BLOCK_GRAPHICS || action==BLOCK_BOTH) { graphics_key(43,true,0); }
    if(action==BLOCK_IPC || action==BLOCK_BOTH) {
        send_wait_message(wait_peer_handle);
    }
    if(action==BLOCK_IPC_SET_FIRST) { send_wait_message(wait_set_peer_handles[0]); }
    if(action==BLOCK_IPC_SET_SECOND) { send_wait_message(wait_set_peer_handles[1]); }
    if(action==BLOCK_IPC_SET_THIRD) { send_wait_message(wait_set_peer_handles[2]); }
    if(action==BLOCK_IPC_SET_BOTH || action==BLOCK_IPC_SET_ALL) {
        send_wait_message(wait_set_peer_handles[0]); send_wait_message(wait_set_peer_handles[1]);
    }
    if(action==BLOCK_IPC_SET_ALL) { send_wait_message(wait_set_peer_handles[2]); }
    if(action==BLOCK_CLOSE_PEER) { (void)ipc_call(&other,IPC_CLOSE,wait_peer_handle,0,0); }
    if(action==BLOCK_CLOSE_SET_SECOND) { (void)ipc_call(&third,IPC_CLOSE,wait_set_peer_handles[1],0,0); }
    if(action==BLOCK_REVOKE_GRAPHICS || action==BLOCK_TERMINATE || action==BLOCK_FAULT) {
        if(action==BLOCK_TERMINATE) { p.termination_pending=true; }
        if(action==BLOCK_FAULT) { p.terminated=true; }
        graphics_cleanup(p.pid);
        if(action==BLOCK_TERMINATE || action==BLOCK_FAULT) { ipc_cleanup(&p); }
    }
    if(action==BLOCK_DISCONNECT) { graphics_disconnect(GFX_MOUSE); }
    if(action==BLOCK_CLOSE_SELF) { (void)ipc_call(&p,IPC_CLOSE,wait_owner_handle,0,0); }
}
/* Same deterministic producer/consumer workload for retained original and
 * current production queue implementations. Return observed dequeues. */
static uint64_t burst_drops;
static int32_t burst_first,burst_final;
__declspec(dllexport) int graphics_burst_first(void) {return burst_first;}
__declspec(dllexport) int graphics_burst_final(void) {return burst_final;}
__declspec(dllexport) int graphics_burst_drops(void) {return (int)burst_drops;}
__declspec(dllexport) int graphics_burst_measure(void)
{
    int64_t lease=call(&p,GFX_ACQUIRE,0,0);
    if(lease<0) {return -1;}
    (void)call(&p,GFX_EVENT,(uint64_t)lease,0x400100);
    for(unsigned int i=0;i<500;++i) {now+=10000000; graphics_mouse(1,0,0);}
    int count=0;
    struct gfx_event e;
    while(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1) {
        if(!usercopy_from(&e,0x400100,sizeof(e))) {return -2;}
        if(!count) {burst_first=e.x;} burst_final=e.x; burst_drops=e.dropped; ++count;
    }
    (void)call(&p,GFX_RELEASE,(uint64_t)lease,0);
    return count;
}
#define CHECK(x) do { if(!(x)) { return __LINE__; } } while(0)
#define PUT(address,value) CHECK(usercopy_to(address,&value,sizeof(value)))
__declspec(dllexport) int graphics_host_test(void)
{
    CHECK(call(&p,GFX_QUERY,0,1)==-SEYRIX_ERR_FAULT);
    available=false; CHECK(call(&p,GFX_ACQUIRE,0,0)==-SEYRIX_ERR_NOENT); available=true;
    other.capabilities=0;CHECK(call(&other,GFX_ACQUIRE,0,0)==-SEYRIX_ERR_ACCESS);
    other.stdio=false;other.capabilities=PROCESS_CAP_GRAPHICS;
    int64_t lease=call(&p,GFX_ACQUIRE,0,0); CHECK(lease>0 && mode && graphics_active());
    CHECK(call(&other,GFX_ACQUIRE,0,0)==-SEYRIX_ERR_BUSY);
    CHECK(call(&other,GFX_RELEASE,(uint64_t)lease,0)==-SEYRIX_ERR_ACCESS);
    CHECK(call(&p,GFX_RELEASE,(uint64_t)lease+1,0)==-SEYRIX_ERR_ACCESS);
    CHECK(call(&p,GFX_CREATE,(uint64_t)lease,1)==-SEYRIX_ERR_FAULT);
    struct gfx_surface s={0x401000,128,64,512,GFX_XRGB8888};
    struct gfx_surface bad=s;
    for(unsigned int i=0;i<7;++i) {
        bad=s;
        switch(i) {case 0:bad.width=UINT32_MAX;break;case 1:bad.height=UINT32_MAX;break;case 2:bad.stride=UINT32_MAX;break;
        case 3:bad.width=0;break;case 4:bad.buffer=UINT64_MAX-4;break;case 5:bad.buffer=0x7ffffffc;break;case 6:bad.format=2;break;}
        PUT(0x400000,bad);CHECK(call(&p,GFX_CREATE,(uint64_t)lease,0x400000)==-SEYRIX_ERR_INVAL);
    }
    PUT(0x400000,s);uint64_t handles[4];
    for(unsigned int i=0;i<4;++i) { int64_t id=call(&p,GFX_CREATE,(uint64_t)lease,0x400000);CHECK(id>0);handles[i]=(uint64_t)id; }
    CHECK(call(&p,GFX_CREATE,(uint64_t)lease,0x400000)==-SEYRIX_ERR_NOSPC);
    CHECK(call(&p,GFX_DESTROY,(uint64_t)lease,999)==-SEYRIX_ERR_BADF);
    struct gfx_present present={handles[0],INT32_MIN,INT32_MAX};PUT(0x400040,present);
    ((uint32_t *)(void *)(ram+4096))[0]=0x123456;
    CHECK(call(&p,GFX_PRESENT,(uint64_t)lease,0x400040)==0 && presentations==1 && first==0x123456 && dest_x==INT32_MIN && dest_y==INT32_MAX);
    CHECK(call(&p,GFX_PRESENT_BYTES,(uint64_t)lease,0)==0);
    present.x=10;present.y=20;PUT(0x400040,present);
    CHECK(call(&p,GFX_PRESENT,(uint64_t)lease,0x400040)==0 && presentations==2);
    CHECK(call(&p,GFX_PRESENT_BYTES,(uint64_t)lease,0)==32768);
    fail_copy=true;CHECK(call(&p,GFX_PRESENT,(uint64_t)lease,0x400040)==-SEYRIX_ERR_FAULT && presentations==2);fail_copy=false;
    CHECK(call(&p,GFX_DESTROY,(uint64_t)lease,handles[0])==0);
    CHECK(call(&p,GFX_PRESENT,(uint64_t)lease,0x400040)==-SEYRIX_ERR_BADF);
    PUT(0x400000,s);int64_t replacement=call(&p,GFX_CREATE,(uint64_t)lease,0x400000);CHECK(replacement>0 && (uint64_t)replacement!=handles[0]);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
    struct gfx_event e;CHECK(usercopy_from(&e,0x400100,sizeof(e)) && e.type==GFX_RESYNC);
    uint64_t last=e.sequence;
    graphics_mouse(127,-128,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,1)==-SEYRIX_ERR_FAULT);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);CHECK(usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_MOVE && e.x==639 && e.y==256 && e.sequence>last);last=e.sequence;
    for(unsigned int i=0;i<3;++i) {
        CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);CHECK(usercopy_from(&e,0x400100,sizeof(e)));
        CHECK(e.type==GFX_BUTTON && e.code==i && e.value==1 && e.buttons==7 && e.sequence>last);last=e.sequence;
    }
    graphics_mouse(0,1,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1 && usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_MOVE && e.x==639 && e.y==257);
    graphics_mouse(0,-1,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1 && usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_MOVE && e.x==639 && e.y==256);
    graphics_mouse(1,0,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1 && usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_MOVE && e.x==640 && e.y==256);
    graphics_mouse(-1,0,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1 && usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_MOVE && e.x==639 && e.y==256);
    graphics_mouse(23,-19,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1 && usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_MOVE && e.x==662 && e.y==237);
    graphics_mouse(-23,19,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1 && usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_MOVE && e.x==639 && e.y==256);
    graphics_mouse_wheel(0,0,7,-2);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1 && usercopy_from(&e,0x400100,sizeof(e)));
    CHECK(e.type==GFX_SCROLL && e.value==(uint32_t)-2);
    for(unsigned int i=0;i<20;++i) { graphics_mouse(-128,127,7); }
    while(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1) { CHECK(usercopy_from(&e,0x400100,sizeof(e))); CHECK(e.sequence>last);last=e.sequence; }
    CHECK(e.x==0 && e.y==767);
    for(unsigned int i=0;i<GFX_QUEUE+5;++i) { graphics_key(20,(i&1)!=0,0); }
    for(unsigned int i=0;i<GFX_QUEUE;++i) {
        CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);CHECK(usercopy_from(&e,0x400100,sizeof(e)));CHECK(e.type==GFX_KEY && e.sequence>last);last=e.sequence;
    }
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);CHECK(usercopy_from(&e,0x400100,sizeof(e)));CHECK(e.type==GFX_RESYNC && e.dropped==5 && e.sequence>last);
    /* Hundreds of absolute moves collapse, without crossing transitions. */
    for(unsigned int i=0;i<500;++i) { now+=10000000; graphics_mouse(1,0,7); }
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
    CHECK(usercopy_from(&e,0x400100,sizeof(e)) && e.type==GFX_MOVE && e.x==500);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==0);
    graphics_mouse(1,0,7); graphics_mouse(1,0,6); graphics_mouse(1,0,6);
    graphics_key(4,true,0); graphics_mouse(1,0,6);
    uint32_t types[]={GFX_MOVE,GFX_BUTTON,GFX_MOVE,GFX_KEY,GFX_MOVE};
    for(unsigned int i=0;i<5;++i) {
        CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
        CHECK(usercopy_from(&e,0x400100,sizeof(e)) && e.type==types[i]);
        if(i==1) { CHECK(e.code==0 && e.value==0 && e.buttons==6); }
    }
    CHECK(call(&p,GFX_WAIT,(uint64_t)lease,0)==0);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
    graphics_mouse(0,0,7);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
    graphics_disconnect(GFX_MOUSE);
    for(unsigned int i=0;i<3;++i) {
        CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);CHECK(usercopy_from(&e,0x400100,sizeof(e)));CHECK(e.type==GFX_BUTTON && !e.value && !e.buttons);
    }
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);CHECK(usercopy_from(&e,0x400100,sizeof(e)));CHECK(e.type==GFX_DISCONNECT && e.code==GFX_MOUSE);
    graphics_cleanup(other.pid);CHECK(mode);graphics_cleanup(p.pid);CHECK(!mode && !graphics_active() && restores==1);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==-SEYRIX_ERR_ACCESS);
    int64_t newlease=call(&p,GFX_ACQUIRE,0,0);CHECK(newlease>0 && newlease!=lease);
    CHECK(call(&p,GFX_DESTROY,(uint64_t)newlease,(uint64_t)replacement)==-SEYRIX_ERR_BADF);
    CHECK(call(&p,GFX_RELEASE,(uint64_t)newlease,0)==0 && restores==2);
    p.termination_pending=true;CHECK(call(&p,GFX_ACQUIRE,0,0)==-SEYRIX_ERR_ACCESS);p.termination_pending=false;
    return 0;
}
static unsigned int key_count,press_count,release_count;
static void key_emit(uint8_t key,bool pressed,void *context)
{ (void)key;(void)context;++key_count;if(pressed) {++press_count;}else{++release_count;} }
static void emit(char c,void *context) { (void)c;(void)context; }
char keyboard_translate(char c,bool shift,bool caps) { (void)shift;(void)caps;return c; }
char keyboard_navigation(unsigned int usage,bool shift) { (void)usage;(void)shift;return 0; }
__declspec(dllexport) int graphics_hid_test(void)
{
    int8_t x=0,y=0,wheel=0;uint8_t buttons=0;uint8_t report[8]={7,128,127,0xfe};
    CHECK(hid_mouse_report(report,3,&x,&y,&buttons) && x==-128 && y==127 && buttons==7);
    CHECK(hid_mouse_report_ex(report,4,&x,&y,&buttons,&wheel) && x==-128 && y==127 && buttons==7 && wheel==-2);
    CHECK(hid_mouse_report_ex(report,3,&x,&y,&buttons,&wheel) && wheel==0);
    report[0]=0;report[1]=1;report[2]=255;
    CHECK(hid_mouse_report_ex(report,3,&x,&y,&buttons,&wheel) && x==1 && y==-1);
    report[1]=255;report[2]=1;
    CHECK(hid_mouse_report_ex(report,3,&x,&y,&buttons,&wheel) && x==-1 && y==1);
    report[1]=1;report[2]=1;
    CHECK(hid_mouse_report_ex(report,3,&x,&y,&buttons,&wheel) && x==1 && y==1);
    report[1]=127;report[2]=127;
    CHECK(hid_mouse_report_ex(report,3,&x,&y,&buttons,&wheel) && x==127 && y==127);
    report[1]=128;report[2]=128;
    CHECK(hid_mouse_report_ex(report,3,&x,&y,&buttons,&wheel) && x==-128 && y==-128);
    for(unsigned int size=0;size<9;++size) { CHECK(hid_mouse_report(report,size,&x,&y,&buttons)==(size>=3)); }
    report[0]=8;int8_t old_x=x,old_y=y;uint8_t old_buttons=buttons;
    CHECK(!hid_mouse_report(report,3,&x,&y,&buttons) && x==old_x && y==old_y && buttons==old_buttons);
    CHECK(!hid_mouse_report(0,3,&x,&y,&buttons));
    struct hid_keyboard k={{0}};uint8_t r[8]={2,0,20,20};
    CHECK(hid_keyboard_events(&k,r,8,emit,key_emit,0) && key_count==2 && press_count==2);
    CHECK(hid_keyboard_events(&k,r,8,emit,key_emit,0) && key_count==2);
    r[2]=1;CHECK(!hid_keyboard_events(&k,r,8,emit,key_emit,0) && key_count==2);
    r[2]=0;r[3]=0;r[0]=0;CHECK(hid_keyboard_events(&k,r,8,emit,key_emit,0) && release_count==2);
    r[1]=1;CHECK(!hid_keyboard_events(&k,r,8,emit,key_emit,0));
    return 0;
}
__declspec(dllexport) int graphics_latency_test(void)
{
    int64_t lease=call(&p,GFX_ACQUIRE,0,0); CHECK(lease>0);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
    CHECK(call(&other,GFX_DIAGNOSTICS,(uint64_t)lease,0x400200)==-SEYRIX_ERR_ACCESS);
    CHECK(call(&p,GFX_DIAGNOSTICS,(uint64_t)lease,1)==-SEYRIX_ERR_FAULT);
    for(unsigned int i=0;i<GFX_QUEUE-1;++i) {graphics_key(4,(i&1)!=0,0);}
    graphics_mouse(1,0,0); graphics_mouse(1,0,0); /* Full tail still coalesces. */
    graphics_mouse(1,0,1); /* Move coalesces, button cannot fit. */
    graphics_mouse(1,0,1); /* Never replace across dropped button barrier. */
    struct gfx_diagnostics d;
    CHECK(call(&p,GFX_DIAGNOSTICS,(uint64_t)lease,0x400200)==0);
    CHECK(usercopy_from(&d,0x400200,sizeof(d)) && d.queue_peak==GFX_QUEUE && d.coalesced==2 && d.dropped==2);
    struct gfx_event e;
    for(unsigned int i=0;i<GFX_QUEUE-1;++i) {
        CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
        CHECK(usercopy_from(&e,0x400100,sizeof(e)) && e.type==GFX_KEY && e.value==(i&1));
    }
    now+=30000000;
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
    CHECK(usercopy_from(&e,0x400100,sizeof(e)) && e.type==GFX_MOVE && e.x==515 && !e.buttons);
    CHECK(call(&p,GFX_EVENT,(uint64_t)lease,0x400100)==1);
    CHECK(usercopy_from(&e,0x400100,sizeof(e)) && e.type==GFX_RESYNC && e.x==516 && e.buttons==1 && e.dropped==2);
    CHECK(call(&p,GFX_DIAGNOSTICS,(uint64_t)lease,0x400200)==0);
    CHECK(usercopy_from(&d,0x400200,sizeof(d)) && d.event_age_max_ns>=30000000);
    graphics_mouse(1,0,1); graphics_key(4,false,0);
    graphics_cleanup(p.pid);
    int64_t next=call(&p,GFX_ACQUIRE,0,0); CHECK(next>lease);
    CHECK(call(&p,GFX_DIAGNOSTICS,(uint64_t)next,0x400200)==0);
    CHECK(usercopy_from(&d,0x400200,sizeof(d)) && !d.coalesced && !d.dropped && !d.event_age_max_ns && !d.presentations);
    CHECK(call(&p,GFX_PRESENT_BYTES,(uint64_t)next,0)==0);
    CHECK(call(&p,GFX_EVENT,(uint64_t)next,0x400100)==1);
    CHECK(usercopy_from(&e,0x400100,sizeof(e)) && e.type==GFX_RESYNC && !e.buttons && e.x==512);
    CHECK(call(&p,GFX_EVENT,(uint64_t)next,0x400100)==0);
    CHECK(call(&p,GFX_RELEASE,(uint64_t)next,0)==0);
    next=call(&p,GFX_ACQUIRE,0,0);CHECK(next>0);
    CHECK(call(&p,GFX_EVENT,(uint64_t)next,0x400100)==1);
    CHECK(call(&other,GFX_LATENCY_DIAGNOSTICS,(uint64_t)next,0x400300)==-SEYRIX_ERR_ACCESS);
    CHECK(call(&p,GFX_LATENCY_DIAGNOSTICS,(uint64_t)next,1)==-SEYRIX_ERR_FAULT);
    graphics_mouse(1,0,0);now+=12000000;
    CHECK(call(&p,GFX_EVENT,(uint64_t)next,1)==-SEYRIX_ERR_FAULT);
    CHECK(call(&p,GFX_EVENT,(uint64_t)next,0x400100)==1);
    now+=1000;CHECK(call(&p,GFX_EVENT_RECEIVED,(uint64_t)next,0)==0);
    now+=2000000;CHECK(call(&p,GFX_CURSOR_DONE,(uint64_t)next,0)==0);
    struct gfx_latency_diagnostics latency;
    CHECK(call(&p,GFX_LATENCY_DIAGNOSTICS,(uint64_t)next,0x400300)==0);
    CHECK(usercopy_from(&latency,0x400300,sizeof(latency)));
    CHECK(!latency.tsc_hz && latency.resolution_ns==10000000);
    CHECK(latency.stages[GFX_STAGE_AGE].count==1 && latency.stages[GFX_STAGE_AGE].max_ns==12000000);
    CHECK(latency.stages[GFX_STAGE_AGE].p95_upper_ns==UINT64_MAX);
    CHECK(latency.stages[GFX_STAGE_RECEIVE].count==1 && latency.stages[GFX_STAGE_RECEIVE].max_ns==1000);
    CHECK(latency.stages[GFX_STAGE_CURSOR].count==1 && latency.stages[GFX_STAGE_CURSOR].max_ns==14001000);
    CHECK(call(&p,GFX_CURSOR_DONE,(uint64_t)next,0)==0);
    CHECK(call(&p,GFX_LATENCY_DIAGNOSTICS,(uint64_t)next,0x400300)==0);
    CHECK(usercopy_from(&latency,0x400300,sizeof(latency)) && latency.stages[GFX_STAGE_CURSOR].count==1);
    CHECK(call(&p,GFX_RELEASE,(uint64_t)next,0)==0);
    next=call(&p,GFX_ACQUIRE,0,0);CHECK(next>0);
    struct gfx_surface frame={0x400100,300,129,1200,GFX_XRGB8888};
    PUT(0x400000,frame);
    CHECK(call(&p,GFX_CREATE,(uint64_t)next,0x400000)==-SEYRIX_ERR_INVAL);
    for(unsigned int i=0;i<frame.width*frame.height;++i) {
        uint32_t value=i==0 ? 0x654321u : 0x123456u;
        for(unsigned int byte=0;byte<4;++byte) { ram[0x100u+i*4u+byte]=(uint8_t)(value>>(byte*8u)); }
    }
    int64_t frame_handle=call(&p,GFX_CREATE_FRAME,(uint64_t)next,0x400000);
    CHECK(frame_handle>0);
    struct gfx_present frame_present={(uint64_t)frame_handle,7,9};PUT(0x400040,frame_present);
    unsigned int before_frame_presentations=presentations;
    CHECK(call(&p,GFX_PRESENT,(uint64_t)next,0x400040)==0 && presentations==before_frame_presentations+1);
    CHECK(presented_width==300 && presented_height==129 && first==0x654321u && dest_x==7 && dest_y==9);
    CHECK(call(&p,GFX_DESTROY,(uint64_t)next,(uint64_t)frame_handle)==0);
    frame.width=GFX_FRAME_WIDTH_MAX+1u;frame.height=1;frame.stride=frame.width*4u;PUT(0x400000,frame);
    CHECK(call(&p,GFX_CREATE_FRAME,(uint64_t)next,0x400000)==-SEYRIX_ERR_INVAL);
    frame.width=1;frame.height=GFX_FRAME_HEIGHT_MAX+1u;frame.stride=4;PUT(0x400000,frame);
    CHECK(call(&p,GFX_CREATE_FRAME,(uint64_t)next,0x400000)==-SEYRIX_ERR_INVAL);
    CHECK(call(&p,GFX_RELEASE,(uint64_t)next,0)==0);
    return 0;
}
__declspec(dllexport) int graphics_pixels_test(void)
{
    uint32_t guard[18];for(unsigned int i=0;i<18;++i) {guard[i]=0xdeadbeef;}
    gfx_rect(guard+1,4,4,-2,-2,4,4,0xff);
    CHECK(guard[0]==0xdeadbeef && guard[17]==0xdeadbeef && guard[1]==0xff && guard[6]==0xff && guard[7]==0xdeadbeef);
    gfx_rect(guard+1,4,4,INT32_MIN,INT32_MIN,UINT32_MAX,UINT32_MAX,0x44);
    for(unsigned int i=1;i<=16;++i) {CHECK(guard[i]==0x44);}
    gfx_pixel(guard+1,4,4,4,4,0);gfx_pixel(guard+1,4,4,-1,-1,0);
    gfx_rect(guard+1,UINT32_MAX,UINT32_MAX,0,0,1,1,0);
    CHECK(guard[0]==0xdeadbeef && guard[1]==0x44 && guard[17]==0xdeadbeef);
    struct limine_framebuffer f={.red_mask_size=5,.red_mask_shift=11,.green_mask_size=6,.green_mask_shift=5,.blue_mask_size=5,.blue_mask_shift=0};
    CHECK(fb_pack(&f,255,0,0)==0xf800 && fb_pack(&f,0,255,0)==0x7e0 && fb_pack(&f,0,0,255)==31 && fb_pack(&f,255,255,255)==65535);
    f.red_mask_size=f.green_mask_size=f.blue_mask_size=8;f.red_mask_shift=0;f.green_mask_shift=8;f.blue_mask_shift=16;
    CHECK(fb_pack(&f,0x12,0x34,0x56)==0x563412);
    return 0;
}

static int setup_wait_ipc(void)
{
    ipc_cleanup(&p); ipc_cleanup(&other);
    p.terminated=p.termination_pending=other.terminated=other.termination_pending=false;
    CHECK(ipc_call(&p,IPC_PAIR,0,0x400400,0)==0);
    struct ipc_pair pair;
    CHECK(usercopy_from(&pair,0x400400,sizeof(pair)));
    CHECK(ipc_move(&p,&other,pair.side[1]));
    wait_owner_handle=pair.side[0]; wait_peer_handle=pair.side[1];
    CHECK(usercopy_to(0x400100,&wait_message,sizeof(wait_message)));
    return 0;
}
static int setup_wait_set(void)
{
    ipc_cleanup(&p); ipc_cleanup(&other); ipc_cleanup(&third); ipc_cleanup(&fourth);
    p.terminated=p.termination_pending=other.terminated=other.termination_pending=false;
    third.terminated=third.termination_pending=fourth.terminated=fourth.termination_pending=false;
    struct gfx_ipc_wait_set set={.count=3};
    for(unsigned int i=0;i<3;++i) {
        CHECK(ipc_call(&p,IPC_PAIR,0,0x400400,0)==0);
        struct ipc_pair pair;
        CHECK(usercopy_from(&pair,0x400400,sizeof(pair)));
        struct process *peer=i==0 ? &other : i==1 ? &third : &fourth;
        CHECK(ipc_move(&p,peer,pair.side[1]));
        wait_set_owner_handles[i]=pair.side[0]; wait_set_peer_handles[i]=pair.side[1];
        set.handles[i]=pair.side[0];
    }
    CHECK(usercopy_to(0x400700,&set,sizeof(set)));
    return 0;
}
static int receive_wait_set_message(unsigned int index)
{
    CHECK(index<3);
    CHECK(ipc_call(&p,IPC_RECEIVE,wait_set_owner_handles[index],0x400500,IPC_NONBLOCK)==0);
    struct ipc_message message;
    CHECK(usercopy_from(&message,0x400500,sizeof(message)));
    CHECK(message.version==IPC_VERSION && message.type==wait_message.type && message.length==1 && message.data[0]==0x5a);
    return 0;
}
static int receive_wait_message(void)
{
    CHECK(ipc_call(&p,IPC_RECEIVE,wait_owner_handle,0x400500,IPC_NONBLOCK)==0);
    struct ipc_message message;
    CHECK(usercopy_from(&message,0x400500,sizeof(message)));
    CHECK(message.version==IPC_VERSION && message.type==wait_message.type && message.length==1 && message.data[0]==0x5a);
    return 0;
}
__declspec(dllexport) int graphics_wait_any_test(void)
{
    int64_t acquired=call(&p,GFX_ACQUIRE,0,0); CHECK(acquired>0);
    uint64_t lease=(uint64_t)acquired;
    struct gfx_event event;
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==0);
    CHECK(wait_any_call(&p,lease,0,0)==-SEYRIX_ERR_INVAL);
    CHECK(wait_any_call(&p,lease,0,UINT64_C(1)<<32)==-SEYRIX_ERR_INVAL);
    CHECK(wait_any_call(&p,lease,0,GFX_WAIT_IPC)==-SEYRIX_ERR_INVAL);
    CHECK(wait_any_call(&p,lease+1,0,GFX_WAIT_GRAPHICS)==-SEYRIX_ERR_ACCESS);

    /* Readiness before entry is reported without consuming the graphics event. */
    graphics_key(50,true,0);
    CHECK(wait_any_call(&p,lease,0,GFX_WAIT_GRAPHICS)==GFX_WAIT_GRAPHICS);
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(usercopy_from(&event,0x400100,sizeof(event)) && event.type==GFX_KEY && event.code==50);

    CHECK(setup_wait_ipc()==0);
    CHECK(ipc_call(&other,IPC_SEND,wait_peer_handle,0x400100,0)==0);
    CHECK(wait_any_call(&p,0,wait_owner_handle,GFX_WAIT_IPC)==GFX_WAIT_IPC);
    CHECK(receive_wait_message()==0);

    /* Both queues may be ready together; the syscall only reports their bits. */
    graphics_key(51,true,0);
    CHECK(ipc_call(&other,IPC_SEND,wait_peer_handle,0x400100,0)==0);
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==GFX_WAIT_SOURCES);
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(usercopy_from(&event,0x400100,sizeof(event)) && event.code==51);
    CHECK(receive_wait_message()==0);

    unsigned int blocks=block_calls;
    block_action=BLOCK_GRAPHICS;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==GFX_WAIT_GRAPHICS);
    CHECK(block_calls==blocks+1);
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(usercopy_from(&event,0x400100,sizeof(event)) && event.code==43);

    blocks=block_calls; block_action=BLOCK_IPC;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==GFX_WAIT_IPC);
    CHECK(block_calls==blocks+1);
    CHECK(receive_wait_message()==0);

    /* A deterministic handoff hook injects both producers after registration
     * and at the block boundary; neither source is consumed by the wait. */
    blocks=block_calls; block_action=BLOCK_BOTH;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==GFX_WAIT_SOURCES);
    CHECK(block_calls==blocks+1);
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(usercopy_from(&event,0x400100,sizeof(event)) && event.code==43);
    CHECK(receive_wait_message()==0);

    /* Peer closure wakes an IPC registration and resolves to PIPE. */
    CHECK(setup_wait_ipc()==0);
    block_action=BLOCK_CLOSE_PEER;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==-SEYRIX_ERR_PIPE);
    struct ipc_stats stats; ipc_snapshot(&stats); CHECK(stats.waiters==0);

    /* Graphics revocation wakes the same combined registration and removes
     * its IPC-side waiter before returning. */
    CHECK(setup_wait_ipc()==0);
    block_action=BLOCK_REVOKE_GRAPHICS;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==-SEYRIX_ERR_ACCESS);
    ipc_snapshot(&stats); CHECK(stats.waiters==0 && !graphics_active());

    acquired=call(&p,GFX_ACQUIRE,0,0); CHECK(acquired>0); lease=(uint64_t)acquired;
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(setup_wait_ipc()==0);
    block_action=BLOCK_DISCONNECT;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==GFX_WAIT_GRAPHICS);
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(usercopy_from(&event,0x400100,sizeof(event)) && event.type==GFX_DISCONNECT);

    /* Closing the waiting side invalidates its handle; a stale handle never
     * leaves a registration behind. */
    CHECK(setup_wait_ipc()==0);
    block_action=BLOCK_CLOSE_SELF;
    CHECK(wait_any_call(&p,0,wait_owner_handle,GFX_WAIT_IPC)==-SEYRIX_ERR_BADF);
    ipc_snapshot(&stats); CHECK(stats.waiters==0);

    /* Pending termination and a completed fault both wake and clean waits. */
    CHECK(setup_wait_ipc()==0);
    block_action=BLOCK_TERMINATE;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==-SEYRIX_ERR_ACCESS);
    ipc_snapshot(&stats); CHECK(stats.waiters==0 && !graphics_active());
    p.termination_pending=false; p.terminated=false; other.termination_pending=other.terminated=false;
    acquired=call(&p,GFX_ACQUIRE,0,0); CHECK(acquired>0); lease=(uint64_t)acquired;
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(setup_wait_ipc()==0);
    block_action=BLOCK_FAULT;
    CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==-SEYRIX_ERR_ACCESS);
    ipc_snapshot(&stats); CHECK(stats.waiters==0 && !graphics_active());
    p.termination_pending=p.terminated=false; other.termination_pending=other.terminated=false;

    acquired=call(&p,GFX_ACQUIRE,0,0); CHECK(acquired>0); lease=(uint64_t)acquired;
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    CHECK(setup_wait_ipc()==0);
    blocks=block_calls;
    for(unsigned int i=0;i<32;++i) {
        block_action=BLOCK_IPC;
        CHECK(wait_any_call(&p,lease,wait_owner_handle,GFX_WAIT_SOURCES)==GFX_WAIT_IPC);
        CHECK(receive_wait_message()==0);
        ipc_snapshot(&stats); CHECK(stats.waiters==0);
    }
    CHECK(block_calls==blocks+32);
    ipc_cleanup(&p); ipc_cleanup(&other);
    CHECK(call(&p,GFX_RELEASE,lease,0)==0);
    return 0;
}

__declspec(dllexport) int graphics_wait_any_set_test(void)
{
    int64_t acquired=call(&p,GFX_ACQUIRE,0,0);CHECK(acquired>0);
    uint64_t lease=(uint64_t)acquired;
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1);
    int setup=setup_wait_set();if(setup) {return setup;}
    struct { uint32_t count,reserved; uint64_t handles[2]; } legacy_set={
        .count=2,.handles={wait_set_owner_handles[0],wait_set_owner_handles[1]}};
    CHECK(usercopy_to(0x400700,&legacy_set,sizeof(legacy_set)));
    CHECK(wait_any_set_call(&p,lease,1,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==-SEYRIX_ERR_FAULT);
    struct gfx_ipc_wait_set set={.count=0};PUT(0x400700,set);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==-SEYRIX_ERR_INVAL);
    set=(struct gfx_ipc_wait_set){.count=4};PUT(0x400700,set);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==-SEYRIX_ERR_INVAL);
    set=(struct gfx_ipc_wait_set){.count=1,.handles={wait_set_owner_handles[0]}};PUT(0x400700,set);
    set.reserved=1;PUT(0x400700,set);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==-SEYRIX_ERR_INVAL);
    set.reserved=0;set.handles[0]=0;PUT(0x400700,set);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==-SEYRIX_ERR_INVAL);
    set=(struct gfx_ipc_wait_set){.count=2,.handles={wait_set_owner_handles[0],wait_set_owner_handles[0]}};PUT(0x400700,set);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==-SEYRIX_ERR_INVAL);
    set=(struct gfx_ipc_wait_set){.count=2,.handles={wait_set_owner_handles[0],UINT64_MAX}};PUT(0x400700,set);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==-SEYRIX_ERR_BADF);
    legacy_set.count=2;
    legacy_set.reserved=0;
    legacy_set.handles[0]=wait_set_owner_handles[0];
    legacy_set.handles[1]=wait_set_owner_handles[1];
    CHECK(usercopy_to(0x400700,&legacy_set,sizeof(legacy_set)));
    send_wait_message(wait_set_peer_handles[1]);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==4);
    CHECK(receive_wait_set_message(1)==0);
    set=(struct gfx_ipc_wait_set){.count=3,.handles={wait_set_owner_handles[0],wait_set_owner_handles[1],wait_set_owner_handles[2]}};PUT(0x400700,set);
    struct gfx_ipc_wait_set verified;
    CHECK(usercopy_from(&verified,0x400700,sizeof(verified)) && verified.count==3 && !verified.reserved &&
          verified.handles[0]==wait_set_owner_handles[0] && verified.handles[1]==wait_set_owner_handles[1] &&
          verified.handles[2]==wait_set_owner_handles[2]);
    CHECK(ipc_owned(&p,verified.handles[0]) && ipc_owned(&p,verified.handles[1]) && ipc_owned(&p,verified.handles[2]));
    CHECK(ipc_wait_probe(&p,verified.handles[0])==0 && ipc_wait_probe(&p,verified.handles[1])==0 &&
          ipc_wait_probe(&p,verified.handles[2])==0);

    send_wait_message(wait_set_peer_handles[1]);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==4);
    CHECK(receive_wait_set_message(1)==0);
    unsigned int blocks=block_calls;block_action=BLOCK_IPC_SET_FIRST;
    int64_t first_ready=wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET);
    CHECK(first_ready==2);
    CHECK(block_calls==blocks+1 && receive_wait_set_message(0)==0);
    blocks=block_calls;block_action=BLOCK_IPC_SET_SECOND;
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==4);
    CHECK(block_calls==blocks+1 && receive_wait_set_message(1)==0);
    blocks=block_calls;block_action=BLOCK_IPC_SET_THIRD;
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==8);
    CHECK(block_calls==blocks+1 && receive_wait_set_message(2)==0);
    blocks=block_calls;block_action=BLOCK_IPC_SET_BOTH;
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==6);
    CHECK(block_calls==blocks+1);
    CHECK(receive_wait_set_message(0)==0 && receive_wait_set_message(1)==0);
    graphics_key(54,true,0);send_wait_message(wait_set_peer_handles[0]);send_wait_message(wait_set_peer_handles[1]);
    send_wait_message(wait_set_peer_handles[2]);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==15);
    struct gfx_event event;
    CHECK(call(&p,GFX_EVENT,lease,0x400100)==1 && usercopy_from(&event,0x400100,sizeof(event)) && event.code==54);
    CHECK(receive_wait_set_message(0)==0 && receive_wait_set_message(1)==0 && receive_wait_set_message(2)==0);

    struct ipc_stats stats;
    CHECK(ipc_call(&third,IPC_CLOSE,wait_set_peer_handles[1],0,0)==0);
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==4);
    CHECK(ipc_call(&p,IPC_RECEIVE,wait_set_owner_handles[1],0x400500,IPC_NONBLOCK)==-SEYRIX_ERR_PIPE);
    CHECK(setup_wait_set()==0);
    set=(struct gfx_ipc_wait_set){.count=2,.handles={wait_set_owner_handles[0],wait_set_owner_handles[1]}};PUT(0x400700,set);
    blocks=block_calls;block_action=BLOCK_CLOSE_SET_SECOND;
    CHECK(wait_any_set_call(&p,lease,0x400700,GFX_WAIT_GRAPHICS|GFX_WAIT_IPC_SET)==4);
    CHECK(block_calls==blocks+1);
    ipc_snapshot(&stats);CHECK(stats.waiters==0);
    ipc_cleanup(&p);ipc_cleanup(&other);ipc_cleanup(&third);ipc_cleanup(&fourth);
    CHECK(call(&p,GFX_RELEASE,lease,0)==0);
    return 0;
}
