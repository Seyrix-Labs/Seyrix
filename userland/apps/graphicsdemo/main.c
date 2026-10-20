#include <seyrix/libc.h>
#include <seyrix/graphics.h>
#include <seyrix/ipc.h>
static uint32_t tile[GFX_WIDTH_MAX*GFX_HEIGHT_MAX];
static struct gfx_display display;
static uint64_t lease, surface, cursor_surface;
static bool large_cursor;
static int32_t cursor_x,cursor_y;
static uint32_t buttons;
static void debug(const char *text)
{ (void)seyrix_syscall6(SEYRIX_SYS_WRITE_DEBUG,(uint64_t)text,strlen(text),0,0,0,0); }
static uint64_t number(const char *s)
{ uint64_t n=0; for (;*s>='0' && *s<='9';++s) { n=n*10+(unsigned int)(*s-'0'); } return n; }
static void decimal(char *out,uint64_t n)
{
    char reverse[24];unsigned int used=0;
    do { reverse[used++]=(char)('0'+n%10); n/=10; } while(n);
    unsigned int i=0;while(used) {out[i++]=reverse[--used];}out[i]=0;
}
static int safety(void)
{
    struct gfx_surface s={(uint64_t)tile,128,64,512,GFX_XRGB8888};
    if (gfx_query((void *)UINT64_MAX)!=-SEYRIX_ERR_FAULT ||
        gfx_release(lease+1)!=-SEYRIX_ERR_ACCESS || gfx_destroy(lease,UINT64_MAX)!=-SEYRIX_ERR_BADF ||
        gfx_call(GFX_PRESENT,lease,UINT64_MAX)!=-SEYRIX_ERR_FAULT ||
        gfx_event(lease,(void *)UINT64_MAX)!=-SEYRIX_ERR_FAULT) { return 1; }
    uint64_t handles[3];
    for (unsigned int i=0;i<3;++i) {int64_t h=gfx_create(lease,&s);if(h<0) {return 2;}handles[i]=(uint64_t)h;}
    if(gfx_create(lease,&s)!=-SEYRIX_ERR_NOSPC) {return 3;}
    for(unsigned int i=0;i<3;++i) {if(gfx_destroy(lease,handles[i])<0) {return 4;}}
    s.buffer=SEYRIX_USER_END-32768;int64_t h=gfx_create(lease,&s);
    if(h<0 || gfx_present(lease,(uint64_t)h,0,0)!=-SEYRIX_ERR_FAULT || gfx_destroy(lease,(uint64_t)h)<0) {return 5;}
    char lease_text[24],surface_text[24];decimal(lease_text,lease);decimal(surface_text,surface);
    const char *args[]={"graphicsdemo","foreign",lease_text,surface_text};
    int64_t child=spawn_args("/bin/graphicsdemo",4,args);
    if(child<0 || wait(child)!=0) {return 6;}
    return 0;
}
static uint32_t background(int32_t x,int32_t y)
{
    if (x>=32 && x<192 && y>=32 && y<112) { return 0xff4040; }
    if (x>=224 && x<384 && y>=48 && y<144) { return 0x40ff40; }
    if (x>=64 && x<320 && y>=176 && y<240) { return 0x4080ff; }
    return 0x183048;
}
static int draw_cursor(int32_t x,int32_t y,bool cursor)
{
    uint64_t start=(uint64_t)gfx_call(GFX_CLOCK,lease,0);
    for(unsigned int row=0;row<14;++row) {
        for(unsigned int column=0;column<10;++column) {
            tile[row*10+column]=cursor ? (buttons ? 0xffff00 : 0xffffff) : background(x+(int32_t)column,y+(int32_t)row);
        }
    }
    if(cursor) { tile[0]=0; }
    uint64_t end=(uint64_t)gfx_call(GFX_CLOCK,lease,0);
    (void)gfx_call(GFX_RENDER_TIME,lease,end-start);
    return (int)gfx_present(lease,cursor_surface,x,y);
}
static int draw(int32_t x,int32_t y,bool cursor)
{
    uint64_t start=(uint64_t)gfx_call(GFX_CLOCK,lease,0);
    for (unsigned int row=0;row<GFX_HEIGHT_MAX;++row) {
        for (unsigned int column=0;column<GFX_WIDTH_MAX;++column) {
            tile[row*GFX_WIDTH_MAX+column]=background(x+(int32_t)column,y+(int32_t)row);
        }
    }
    if (cursor) {
        gfx_rect(tile,GFX_WIDTH_MAX,GFX_HEIGHT_MAX,cursor_x-x,cursor_y-y,10,14,buttons ? 0xffff00 : 0xffffff);
        gfx_pixel(tile,GFX_WIDTH_MAX,GFX_HEIGHT_MAX,cursor_x-x,cursor_y-y,0x000000);
    }
    uint64_t end=(uint64_t)gfx_call(GFX_CLOCK,lease,0);
    (void)gfx_call(GFX_RENDER_TIME,lease,end-start);
    return (int)gfx_present(lease,surface,x,y);
}
static void metric(const char *label,uint64_t value)
{ char text[24]; decimal(text,value); print(label); puts(text); }
static int combined_wait_test(uint64_t *last,bool *saw_move)
{
    struct ipc_pair pair;
    if(ipc_pair_create(&pair)<0) { return 19; }
    const char *args[]={"ipcclient","waitany"};
    int64_t child=spawn_ipc("/bin/ipcclient",2,args,pair.side[1]);
    if(child<0) { (void)ipc_close(pair.side[0]);(void)ipc_close(pair.side[1]);return 20; }

    /* The Phase8F QEMU fixture waits for the child's registration marker,
     * then injects a mouse event while this call is genuinely blocked. */
    struct gfx_event event;
    int64_t ready;
    for(;;) {
        ready=gfx_wait_any(lease,pair.side[0],GFX_WAIT_SOURCES);
        if(ready<0 || !(ready&GFX_WAIT_GRAPHICS)) { return 21; }
        bool moved=false;
        while(gfx_event(lease,&event)==1) {
            if(event.sequence<=*last) { return 22; }
            *last=event.sequence;
            if(event.type!=GFX_MOVE) { continue; }
            (void)gfx_call(GFX_EVENT_RECEIVED,lease,0);
            if(draw_cursor(cursor_x,cursor_y,false)<0) { return 23; }
            cursor_x=event.x;cursor_y=event.y;buttons=event.buttons;
            if(draw_cursor(cursor_x,cursor_y,true)<0) { return 24; }
            *saw_move=true;moved=true;break;
        }
        if(moved) { break; }
    }
    debug("Phase8F demo consumed first mouse movement");
    debug("Phase8F combined graphics wake PASS");

    struct ipc_message message={.version=IPC_VERSION,.type=0x81};
    if(ipc_send(pair.side[0],&message,0)<0) { return 25; }
    ready=gfx_wait_any(lease,pair.side[0],GFX_WAIT_SOURCES);
    if(ready!=GFX_WAIT_IPC) { return 26; }
    if(gfx_event(lease,&event)!=0) { return 27; }
    if(ipc_receive(pair.side[0],&message,0)<0 || message.version!=IPC_VERSION || message.type!=0x82) { return 28; }
    if(wait((uint64_t)child)!=0 || ipc_close(pair.side[0])<0) { return 29; }
    debug("Phase8F combined IPC wake PASS");
    return 0;
}
int main(int argc,char **argv)
{
    if (argc==4 && strcmp(argv[1],"foreign")==0) {
        uint64_t foreign=number(argv[2]),handle=number(argv[3]);
        if(gfx_acquire()!=-SEYRIX_ERR_BUSY || gfx_release(foreign)!=-SEYRIX_ERR_ACCESS ||
            gfx_present(foreign,handle,0,0)!=-SEYRIX_ERR_ACCESS || gfx_event(foreign,(void *)UINT64_MAX)!=-SEYRIX_ERR_ACCESS) {return 20;}
        return 0;
    }
    if (gfx_query(&display)<0) { return 1; }
    int64_t acquired=gfx_acquire(); if (acquired<0) { return 2; } lease=(uint64_t)acquired;
    struct gfx_surface s={(uint64_t)tile,GFX_WIDTH_MAX,GFX_HEIGHT_MAX,GFX_WIDTH_MAX*4,GFX_XRGB8888};
    int64_t handle=gfx_create(lease,&s);
    if (handle<0) { (void)gfx_release(lease); return 3; } surface=(uint64_t)handle;
    if (safety()) { return 13; }
    large_cursor=argc>1 && strcmp(argv[1],"latencybaseline")==0;
    struct gfx_surface cs={(uint64_t)tile,10,14,40,GFX_XRGB8888};
    int64_t ch=gfx_create(lease,&cs); if(ch<0) {return 15;} cursor_surface=(uint64_t)ch;
    for (uint32_t y=0;y<display.height;y+=GFX_HEIGHT_MAX) {
        for (uint32_t x=0;x<display.width;x+=GFX_WIDTH_MAX) {
            if (draw((int32_t)x,(int32_t)y,false)<0) { return 4; }
        }
    }
    struct gfx_event e;
    if (gfx_event(lease,&e)!=1 || e.type!=GFX_RESYNC) { return 5; }
    cursor_x=e.x; cursor_y=e.y; buttons=e.buttons;
    if ((large_cursor ? draw(cursor_x,cursor_y,true) : draw_cursor(cursor_x,cursor_y,true))<0) { return 6; }
    const char ready[]="Phase8F graphics ready";
    (void)seyrix_syscall6(SEYRIX_SYS_WRITE_DEBUG,(uint64_t)ready,sizeof(ready)-1,0,0,0,0);
    if (argc>1 && strcmp(argv[1],"fault")==0) { __asm__ volatile("ud2"); }
    bool latency_load=false;
    for(int i=1;i<argc;++i) { if(strcmp(argv[i],"latencyload")==0) { latency_load=true; } }
    if (latency_load && gfx_call(16,lease,0)<0) { return 18; }
    if (argc>1 && strcmp(argv[1],"force")==0) {
        if (gfx_call(7,lease,0)<0) { return 12; }
        for (;;) { (void)gfx_event(lease,&e); }
    }
    uint64_t last=e.sequence;
    bool saw_move=false,saw_button=false,saw_disconnect=false;
    if(argc>1 && strcmp(argv[1],"waitany")==0 && combined_wait_test(&last,&saw_move)) { return 19; }
    for (;;) {
        int64_t result=gfx_event(lease,&e); if (result<0) { return 7; } if (!result) { if(gfx_call(GFX_WAIT,lease,0)<0) {return 7;} continue; }
        (void)gfx_call(GFX_EVENT_RECEIVED,lease,0);
        if (e.sequence<=last) { return 8; } last=e.sequence;
        if (e.type==GFX_MOVE && !saw_move) { saw_move=true; debug("Phase8F demo consumed first mouse movement"); }
        if (e.type==GFX_BUTTON && !saw_button) { saw_button=true; debug("Phase8F demo consumed first mouse button transition"); }
        if (e.type==GFX_DISCONNECT && !saw_disconnect) { saw_disconnect=true; debug("Phase8F demo consumed device removal; continuing"); }
        if (e.type==GFX_KEY && e.code==20 && e.value) { debug("Phase8F demo exit reason: HID Q press"); break; } /* USB HID Q */
        if (e.type==GFX_KEY && e.code==6 && e.value) { /* USB HID C: clipping evidence */
            gfx_rect(tile,GFX_WIDTH_MAX,GFX_HEIGHT_MAX,0,0,GFX_WIDTH_MAX,GFX_HEIGHT_MAX,0xff00ff);
            if(gfx_present(lease,surface,INT32_MIN,INT32_MAX)<0 || gfx_present(lease,surface,-120,-60)<0) {return 14;}
            continue;
        }
        if (e.type==GFX_KEY && e.code==14 && e.value) { /* USB HID K: deliberate fault cleanup */
            __asm__ volatile("ud2");
        }
        if(e.type==GFX_KEY) { continue; }
        if(e.x==cursor_x && e.y==cursor_y && e.buttons==buttons) { continue; }
        uint64_t frame_start=(uint64_t)gfx_call(GFX_CLOCK,lease,0);
        if ((large_cursor ? draw(cursor_x,cursor_y,false) : draw_cursor(cursor_x,cursor_y,false))<0) { return 9; }
        cursor_x=e.x; cursor_y=e.y; buttons=e.buttons;
        if ((large_cursor ? draw(cursor_x,cursor_y,true) : draw_cursor(cursor_x,cursor_y,true))<0) { return 10; }
        (void)gfx_call(GFX_FRAME_TIME,lease,(uint64_t)gfx_call(GFX_CLOCK,lease,0)-frame_start);
        (void)gfx_call(GFX_CURSOR_DONE,lease,0);
    }
    struct gfx_diagnostics diagnostics;
    if(gfx_call(GFX_DIAGNOSTICS,lease,(uint64_t)&diagnostics)<0) {return 16;}
    struct gfx_latency_diagnostics latency;
    if(gfx_call(GFX_LATENCY_DIAGNOSTICS,lease,(uint64_t)&latency)<0) {return 17;}
    if (gfx_destroy(lease,cursor_surface)<0 || gfx_destroy(lease,surface)<0 || gfx_release(lease)<0) { return 11; }
    if(argc>1 && (large_cursor || strcmp(argv[1],"latency")==0)) {
        puts(latency.tsc_hz ? "Phase8F latency: calibrated invariant TSC; software stages only, no scanout measurement." :
             "Phase8F latency: delivered PIT fallback; masked time lost; sub-tick durations unresolved.");
        metric("TSC Hz (0 = PIT): ",latency.tsc_hz);
        metric("clock period ns: ",diagnostics.clock_period_ns);
        metric("queue peak: ",diagnostics.queue_peak); metric("event age max ns: ",diagnostics.event_age_max_ns);
        metric("coalesced moves: ",diagnostics.coalesced); metric("queue drops: ",diagnostics.dropped);
        metric("report intervals: ",diagnostics.report_intervals);
        metric("report interval min ns: ",diagnostics.report_interval_min_ns);
        metric("report interval max ns: ",diagnostics.report_interval_max_ns);
        metric("presentations: ",diagnostics.presentations); metric("submitted pixels: ",diagnostics.submitted_pixels);
        metric("presentation max ns: ",diagnostics.present_max_ns); metric("render max ns: ",diagnostics.render_max_ns);
        metric("frame max ns: ",diagnostics.frame_max_ns);
        /* Serial cleanup prints every stage; keep physical screen readable. */
        if(latency.tsc_hz) {
        metric("mouse queue p50 upper ns: ",latency.stages[GFX_STAGE_AGE].p50_upper_ns);
        metric("mouse queue p95 upper ns: ",latency.stages[GFX_STAGE_AGE].p95_upper_ns);
        metric("wake p95 upper ns: ",latency.stages[GFX_STAGE_WAKE].p95_upper_ns);
        metric("cursor software p95 upper ns: ",latency.stages[GFX_STAGE_CURSOR].p95_upper_ns);
        } else { puts("p50/p95 unresolved: PIT fallback loses masked time."); }
    }
    puts("Phase8F graphics released"); return 0;
}
