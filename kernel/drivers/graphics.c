#include <seyrix/graphics.h>
#include <seyrix/abi.h>
#include <seyrix/process.h>
#include <seyrix/syscall.h>
#include <seyrix/usercopy.h>
#include <seyrix/framebuffer.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#include <seyrix/time.h>
#include <seyrix/latency.h>
#include <seyrix/scheduler.h>
#include <seyrix/ipc.h>
#ifdef SEYRIX_GRAPHICS_TEST
#include <seyrix/scheduler.h>
static void force_owner(void *argument)
{
    struct process *p=argument;
    (void)arch_irq_save();
    --p->io_references; p->exit_status=125;
    process_terminate(p); thread_exit();
}
static void graphics_cpu_load(void *argument)
{
    (void)argument;
    volatile uint64_t progress=0;
    while(graphics_active()) { ++progress; __asm__ volatile("":::"memory"); }
    log_hex("Phase8F latency CPU load progress: ",progress);
}
#endif
static uint64_t owner, token, generation;
static struct { uint64_t handle; struct gfx_surface surface; } surfaces[GFX_SURFACES];
static uint32_t staging[GFX_FRAME_WIDTH_MAX*GFX_FRAME_HEIGHT_MAX];
static struct gfx_event queue[GFX_QUEUE];
static unsigned int head, used;
static uint64_t queued_at[GFX_QUEUE], waiter;
static uint64_t coalesced, depth_max, age_max, present_count, present_pixels;
static uint64_t present_bytes;
static uint64_t present_max, render_max, report_last, interval_max, interval_min, intervals;
static uint64_t frame_max;
static struct latency_histogram stages[GFX_LATENCY_STAGES];
static uint64_t wake_at, dequeue_at, consumed_at;
static bool wake_timed, consumed_mouse;
void graphics_latency_sample(unsigned int stage,uint64_t ns)
{
    if(owner && stage<GFX_LATENCY_STAGES) { latency_sample(&stages[stage],ns); }
}
static struct gfx_latency_stage stage_snapshot(unsigned int index)
{
    struct gfx_latency_stage s=latency_snapshot(&stages[index]);
    /* Delivered-PIT samples cannot bound elapsed time while IF is clear. */
    if(s.count && !latency_clock_tsc_hz()) { s.p50_upper_ns=s.p95_upper_ns=UINT64_MAX; }
    return s;
}
static void maximum(uint64_t *v,uint64_t n) { if(n>*v) { *v=n; } }
static uint64_t sequence, dropped;
static bool overflow;
static int32_t pointer_x, pointer_y;
static uint32_t pointer_buttons;
static uint32_t mouse_reports, mouse_events, mouse_consumed;
static void count_mouse(uint32_t *value) { if (*value!=UINT32_MAX) { ++*value; } }
#if SEYRIX_LOG_LEVEL >= SEYRIX_LOG_TRACE_VALUE
static uint32_t mouse_trace_events;
static void mouse_trace_append(char *text,size_t *at,const char *value)
{ while(*value) { text[(*at)++]=*value++; } }
static void mouse_trace_signed(char *text,size_t *at,int32_t value)
{
    uint32_t magnitude;
    if(value<0) { text[(*at)++]='-'; magnitude=(uint32_t)(-(int64_t)value); }
    else { text[(*at)++]='+'; magnitude=(uint32_t)value; }
    char digits[10]; unsigned int count=0;
    do { digits[count++]=(char)('0'+magnitude%10u); magnitude/=10u; } while(magnitude);
    while(count) { text[(*at)++]=digits[--count]; }
}
static void mouse_trace_unsigned(char *text,size_t *at,uint32_t value)
{
    char digits[10]; unsigned int count=0;
    do { digits[count++]=(char)('0'+value%10u); value/=10u; } while(value);
    while(count) { text[(*at)++]=digits[--count]; }
}
static void trace_kernel_mouse(int8_t dx,int8_t dy,int32_t x,int32_t y)
{
    char text[112]; size_t at=0;
    mouse_trace_append(text,&at,"GFX TRACE: kernel event dx="); mouse_trace_signed(text,&at,dx);
    mouse_trace_append(text,&at," dy="); mouse_trace_signed(text,&at,dy);
    mouse_trace_append(text,&at," cursor=("); mouse_trace_unsigned(text,&at,(uint32_t)x);
    text[at++]=','; mouse_trace_unsigned(text,&at,(uint32_t)y); text[at++]=')';
    text[at++]='\n'; text[at]=0; log_trace(text);
}
#endif
static void wake_waiter(uint64_t now)
{
    if(waiter && thread_wake_event(waiter)) { wake_at=now; wake_timed=true; }
}
static int64_t wait_any(struct syscall_frame *f,struct process *p)
{
    uint64_t sources=f->r10, graphics_token=f->rsi;
    bool wait_graphics=(sources&GFX_WAIT_GRAPHICS)!=0;
    bool wait_ipc=(sources&GFX_WAIT_IPC)!=0;
    bool wait_ipc_set=(sources&GFX_WAIT_IPC_SET)!=0;
    if(!sources || (sources&~(uint64_t)(GFX_WAIT_SOURCES|GFX_WAIT_IPC_SET)) ||
       (wait_ipc && wait_ipc_set) || wait_graphics!=(graphics_token!=0)) {
        return -SEYRIX_ERR_INVAL;
    }
    uint64_t ipc_handles[GFX_WAIT_IPC_SET_MAX]={0};
    unsigned int ipc_count=0;
    if(wait_ipc) {
        if(!f->rdx) { return -SEYRIX_ERR_INVAL; }
        ipc_handles[0]=f->rdx; ipc_count=1;
    } else if(wait_ipc_set) {
        struct { uint32_t count, reserved; } set;
        uint64_t prefix_handles[2]={0};
        if(!f->rdx || !usercopy_from(&set,f->rdx,sizeof(set))) { return -SEYRIX_ERR_FAULT; }
        if(set.reserved || !set.count || set.count>GFX_WAIT_IPC_SET_MAX) { return -SEYRIX_ERR_INVAL; }
        ipc_count=set.count;
        uint64_t prefix_address=f->rdx+sizeof(set);
        if(prefix_address<f->rdx || !usercopy_from(prefix_handles,prefix_address,sizeof(prefix_handles))) {
            return -SEYRIX_ERR_FAULT;
        }
        if(set.count==1 && prefix_handles[1]) { return -SEYRIX_ERR_INVAL; }
        ipc_handles[0]=prefix_handles[0]; ipc_handles[1]=prefix_handles[1];
        if(set.count==3) {
            uint64_t third_address=prefix_address+sizeof(prefix_handles);
            if(third_address<prefix_address || !usercopy_from(&ipc_handles[2],third_address,sizeof(ipc_handles[2]))) {
                return -SEYRIX_ERR_FAULT;
            }
        }
        for(unsigned int i=0;i<ipc_count;++i) {
            if(!ipc_handles[i]) { return -SEYRIX_ERR_INVAL; }
            for(unsigned int j=0;j<i;++j) { if(ipc_handles[j]==ipc_handles[i]) { return -SEYRIX_ERR_INVAL; } }
        }
    } else if(f->rdx) { return -SEYRIX_ERR_INVAL; }
    if(!wait_graphics && !ipc_count) { return -SEYRIX_ERR_INVAL; }

    /* One IF-clear critical section covers both readiness predicates, waiter
     * registration, and the scheduler's BLOCKED transition. IRQ producers
     * cannot pass the check/register boundary on this uniprocessor kernel. */
    irq_state flags=arch_irq_save();
    uint64_t id=thread_current_id();
    int64_t result=-SEYRIX_ERR_BUSY;
    if(!id) { arch_irq_restore(flags); return result; }
    for(;;) {
        if(p->terminated || p->termination_pending) { result=-SEYRIX_ERR_ACCESS; break; }
        if(wait_graphics && (owner!=p->pid || token!=graphics_token)) { result=-SEYRIX_ERR_ACCESS; break; }

        uint64_t ready=wait_graphics && (used || overflow) ? GFX_WAIT_GRAPHICS : 0;
        int64_t ipc_error=0;
        for(unsigned int i=0;i<ipc_count;++i) {
            int64_t state=ipc_wait_probe(p,ipc_handles[i]);
            if(state==-SEYRIX_ERR_BADF) { ipc_error=state; break; }
            if(state>0 || (wait_ipc_set && state==-SEYRIX_ERR_PIPE)) { ready|=UINT64_C(1)<<(i+1); }
            else if(state<0) { ipc_error=state; }
        }
        if(ipc_error==-SEYRIX_ERR_BADF) { result=ipc_error; break; }
        /* The set form reports a drained peer disconnect as readiness so one
         * dead channel can be retired while the other remains active. */
        if(ready) { result=(int64_t)ready; break; }
        if(ipc_error) { result=ipc_error; break; }

        bool graphics_registered=false, ipc_registered=false;
        if(wait_graphics) {
            if(waiter && waiter!=id) { result=-SEYRIX_ERR_BUSY; break; }
            waiter=id; graphics_registered=true;
        }
        for(unsigned int i=0;i<ipc_count;++i) {
            int64_t registered=ipc_wait_register(p,ipc_handles[i],id);
            if(registered<0) {
                if(wait_ipc_set && registered==-SEYRIX_ERR_PIPE) { ready|=UINT64_C(1)<<(i+1); }
                else { ipc_error=registered; }
                break;
            }
            if(registered>0) { ready|=UINT64_C(1)<<(i+1); break; }
            ipc_registered=true;
        }
        if(ready || ipc_error) {
            if(ipc_registered) { ipc_wait_unregister(id); }
            if(graphics_registered && waiter==id) { waiter=0; }
            result=ready ? (int64_t)ready : ipc_error;
            break;
        }

        arch_syscall_block();
        if(graphics_registered && waiter==id) { waiter=0; }
        if(ipc_registered) { ipc_wait_unregister(id); }
        if(wake_timed) {
            graphics_latency_sample(GFX_STAGE_WAKE,latency_time_ns()-wake_at);
            wake_timed=false;
        }
        /* Recheck after every wake. This handles simultaneous producers,
         * spurious cancellation wakes, and another receiver draining IPC. */
    }
    arch_irq_restore(flags);
    return result;
}
bool graphics_active(void) { return owner!=0; }
static uint64_t next_id(void)
{ return generation<INT64_MAX ? ++generation : 0; }
static void push(uint32_t type, uint32_t code, uint32_t value)
{
    if (!owner) { return; }
    /* Sequence saturation fails closed rather than reversing event ordering. */
    if (sequence==UINT64_MAX) { return; }
    struct gfx_event event={++sequence,dropped,type,code,pointer_x,pointer_y,pointer_buttons,value};
    uint64_t now=latency_time_ns();
    /* Absolute coordinates already include every delta and clamp. Never cross
     * a button/key/disconnect barrier, nor conceal an overflow gap. */
    if (type==GFX_MOVE && used && !overflow) {
        unsigned int tail=(head+used-1)%GFX_QUEUE;
        if (queue[tail].type==GFX_MOVE && queue[tail].buttons==event.buttons) {
            queue[tail]=event; queued_at[tail]=now; ++coalesced; return;
        }
    }
    if (used==GFX_QUEUE) {
        if (dropped<UINT64_MAX) { ++dropped; } overflow=true; wake_waiter(now); return;
    }
    queued_at[(head+used)%GFX_QUEUE]=now;
    queue[(head+used)%GFX_QUEUE]=event; ++used;
    maximum(&depth_max,used);
    wake_waiter(now);
    if (type==GFX_MOVE || type==GFX_BUTTON) { count_mouse(&mouse_events); }
}
void graphics_key(uint8_t key, bool pressed, void *context)
{ (void)context; irq_state f=arch_irq_save(); push(GFX_KEY,key,pressed); arch_irq_restore(f); }
void graphics_mouse(int8_t dx, int8_t dy, uint8_t buttons)
{ graphics_mouse_wheel(dx,dy,buttons,0); }
void graphics_mouse_wheel(int8_t dx, int8_t dy, uint8_t buttons, int8_t wheel)
{
    irq_state f=arch_irq_save();
    struct gfx_display display;
    if (owner && framebuffer_graphics_info(&display)) {
        count_mouse(&mouse_reports);
        uint64_t now=latency_time_ns();
        if(mouse_reports>1) {
            uint64_t delta=now-report_last; ++intervals;
            maximum(&interval_max,delta); if(delta<interval_min) { interval_min=delta; }
        }
        report_last=now;
        int32_t x=pointer_x+dx, y=pointer_y+dy;
        pointer_x=x<0 ? 0 : (uint32_t)x>=display.width ? (int32_t)display.width-1 : x;
        pointer_y=y<0 ? 0 : (uint32_t)y>=display.height ? (int32_t)display.height-1 : y;
#if SEYRIX_LOG_LEVEL >= SEYRIX_LOG_TRACE_VALUE
        if((dx || dy) && mouse_trace_events<32u) {
            trace_kernel_mouse(dx,dy,pointer_x,pointer_y); ++mouse_trace_events;
        }
#endif
        if (dx || dy) { push(GFX_MOVE,0,0); }
        uint32_t changed=pointer_buttons^buttons; pointer_buttons=buttons;
        for (unsigned int i=0;i<3;++i) { if (changed&(1u<<i)) { push(GFX_BUTTON,i,(buttons>>i)&1u); } }
        if(wheel) { push(GFX_SCROLL,0,(uint32_t)(int32_t)wheel); }
    }
    arch_irq_restore(f);
}
void graphics_disconnect(unsigned int kind)
{
    irq_state f=arch_irq_save();
    if (kind==GFX_MOUSE) { graphics_mouse(0,0,0); }
    push(GFX_DISCONNECT,kind,0); arch_irq_restore(f);
}
void graphics_cleanup(uint64_t pid)
{
    irq_state f=arch_irq_save();
    if (owner && owner==pid) {
        /* One summary per lease; cleanup runs outside the device ISR. */
        log_hex("Phase8F graphics mouse reports: ",mouse_reports);
        log_hex("Phase8F graphics mouse events queued: ",mouse_events);
        log_hex("Phase8F graphics mouse events consumed: ",mouse_consumed);
        log_hex("Phase8F graphics queue drops: ",dropped);
        log_hex("Phase8F latency coalesced: ",coalesced);
        log_hex("Phase8F latency queue peak: ",depth_max);
        log_hex("Phase8F latency event age max ns: ",age_max);
        log_hex("Phase8F latency report intervals: ",intervals);
        log_hex("Phase8F latency report interval min ns: ",intervals ? interval_min : 0);
        log_hex("Phase8F latency report interval max ns: ",interval_max);
        log_hex("Phase8F latency presentations: ",present_count);
        log_hex("Phase8F latency submitted pixels: ",present_pixels);
        log_hex("Phase8F latency presentation max ns: ",present_max);
        log_hex("Phase8F latency render max ns: ",render_max);
        log_hex("Phase8F latency frame max ns: ",frame_max);
        log_hex("Phase8F latency clock period ns: ",latency_clock_resolution_ns());
        log_hex("Phase8F latency TSC Hz: ",latency_clock_tsc_hz());
        for(unsigned int i=0;i<GFX_LATENCY_STAGES;++i) {
            struct gfx_latency_stage sample=stage_snapshot(i);
            log_hex("Phase8F latency stage: ",i);
            log_hex("Phase8F latency stage count: ",sample.count);
            log_hex("Phase8F latency stage p50 upper ns: ",sample.p50_upper_ns);
            log_hex("Phase8F latency stage p95 upper ns: ",sample.p95_upper_ns);
            log_hex("Phase8F latency stage max ns: ",sample.max_ns);
        }
        if(waiter) { (void)thread_wake(waiter); } waiter=0;
        owner=token=0; head=used=0; overflow=false;
        for (unsigned int i=0;i<GFX_SURFACES;++i) { surfaces[i].handle=0; }
        framebuffer_graphics_mode(false);
    }
    arch_irq_restore(f);
}
int64_t graphics_syscall(struct syscall_frame *f, struct process *p)
{
    struct gfx_display display;
    if (p->terminated || p->termination_pending) { return -SEYRIX_ERR_ACCESS; }
    if (f->rdi==GFX_QUERY) {
        if (!framebuffer_graphics_info(&display)) { return -SEYRIX_ERR_NOENT; }
        return usercopy_to(f->rdx,&display,sizeof(display)) ? 0 : -SEYRIX_ERR_FAULT;
    }
    if (f->rdi==GFX_ACQUIRE) {
        if (!process_has_capability(p, PROCESS_CAP_GRAPHICS)) { return -SEYRIX_ERR_ACCESS; }
        if (owner) { return -SEYRIX_ERR_BUSY; }
        if (!framebuffer_graphics_info(&display)) { return -SEYRIX_ERR_NOENT; }
        uint64_t id=next_id(); if (!id) { return -SEYRIX_ERR_OVERFLOW; }
        owner=p->pid; token=id; head=used=0; dropped=0; overflow=false;
        mouse_reports=mouse_events=mouse_consumed=0;
        coalesced=depth_max=age_max=present_count=present_pixels=0;
        present_max=render_max=report_last=interval_max=intervals=waiter=0; interval_min=UINT64_MAX;
        present_bytes=0;
        frame_max=0; wake_at=dequeue_at=consumed_at=0; wake_timed=consumed_mouse=false;
        for(unsigned int i=0;i<GFX_LATENCY_STAGES;++i) { stages[i]=(struct latency_histogram){0}; }
        pointer_x=(int32_t)display.width/2; pointer_y=(int32_t)display.height/2; pointer_buttons=0;
        framebuffer_graphics_mode(true); push(GFX_RESYNC,0,0); return (int64_t)token;
    }
    if (f->rdi==GFX_WAIT_ANY) { return wait_any(f,p); }
    if (owner!=p->pid || !token || token!=f->rsi) { return -SEYRIX_ERR_ACCESS; }
#ifdef SEYRIX_GRAPHICS_TEST
    if (f->rdi==16) { return thread_create(graphics_cpu_load,0) ? 0 : -SEYRIX_ERR_NOMEM; }
    if (f->rdi==7) {
        if (p->io_references) { return -SEYRIX_ERR_BUSY; }
        ++p->io_references;
        if (!thread_create(force_owner,p)) { --p->io_references; return -SEYRIX_ERR_NOMEM; }
        return 0;
    }
#endif
    if (f->rdi==GFX_RELEASE) { graphics_cleanup(p->pid); return 0; }
    if (f->rdi==GFX_CREATE || f->rdi==GFX_CREATE_FRAME) {
        struct gfx_surface s;
        if (!usercopy_from(&s,f->rdx,sizeof(s))) { return -SEYRIX_ERR_FAULT; }
        bool initial_frame=f->rdi==GFX_CREATE_FRAME;
        uint32_t max_width=initial_frame ? GFX_FRAME_WIDTH_MAX : GFX_WIDTH_MAX;
        uint32_t max_height=initial_frame ? GFX_FRAME_HEIGHT_MAX : GFX_HEIGHT_MAX;
        if (!s.width || s.width>max_width || !s.height || s.height>max_height ||
            s.stride!=s.width*4 || s.format!=GFX_XRGB8888 || (s.buffer&3) ||
            s.buffer<SEYRIX_USER_MIN || s.buffer>=SEYRIX_USER_END ||
            (uint64_t)s.stride*s.height>SEYRIX_USER_END-s.buffer) { return -SEYRIX_ERR_INVAL; }
        for (unsigned int i=0;i<GFX_SURFACES;++i) {
            if (!surfaces[i].handle) {
                uint64_t id=next_id(); if (!id) { return -SEYRIX_ERR_OVERFLOW; }
                surfaces[i].surface=s; surfaces[i].handle=id; return (int64_t)id;
            }
        }
        return -SEYRIX_ERR_NOSPC;
    }
    if (f->rdi==GFX_CLOCK) { return (int64_t)latency_time_ns(); }
    if (f->rdi==GFX_PRESENT_BYTES) { return (int64_t)present_bytes; }
    if (f->rdi==GFX_RENDER_TIME) { maximum(&render_max,f->rdx); graphics_latency_sample(GFX_STAGE_RENDER,f->rdx); return 0; }
    if (f->rdi==GFX_FRAME_TIME) { maximum(&frame_max,f->rdx); return 0; }
    if (f->rdi==GFX_DIAGNOSTICS) {
        struct gfx_diagnostics d={depth_max,age_max,coalesced,dropped,
            intervals ? interval_min : 0,interval_max,intervals,
            present_count,present_pixels,present_max,render_max,frame_max,latency_clock_resolution_ns()};
        return usercopy_to(f->rdx,&d,sizeof(d)) ? 0 : -SEYRIX_ERR_FAULT;
    }
    if (f->rdi==GFX_LATENCY_DIAGNOSTICS) {
        struct gfx_latency_diagnostics d={.resolution_ns=latency_clock_resolution_ns(),.tsc_hz=latency_clock_tsc_hz()};
        for(unsigned int i=0;i<GFX_LATENCY_STAGES;++i) { d.stages[i]=stage_snapshot(i); }
        return usercopy_to(f->rdx,&d,sizeof(d)) ? 0 : -SEYRIX_ERR_FAULT;
    }
    if (f->rdi==GFX_EVENT_RECEIVED) {
        if(consumed_mouse) { graphics_latency_sample(GFX_STAGE_RECEIVE,latency_time_ns()-dequeue_at); }
        return 0;
    }
    if (f->rdi==GFX_CURSOR_DONE) {
        if(consumed_mouse) { graphics_latency_sample(GFX_STAGE_CURSOR,latency_time_ns()-consumed_at); consumed_mouse=false; }
        return 0;
    }
    if (f->rdi==GFX_WAIT) {
        if(waiter && waiter!=thread_current_id()) { return -SEYRIX_ERR_BUSY; }
        /* Syscalls enter with IF clear: registering and blocking is atomic
         * against report delivery. Cancellation revokes/wakes the lease. */
        while(!used && !overflow && owner==p->pid && token==f->rsi && !p->terminated && !p->termination_pending) {
            waiter=thread_current_id(); arch_syscall_block(); waiter=0;
            if(wake_timed) { graphics_latency_sample(GFX_STAGE_WAKE,latency_time_ns()-wake_at); wake_timed=false; }
        }
        return owner==p->pid && token==f->rsi && !p->terminated && !p->termination_pending ? 0 : -SEYRIX_ERR_ACCESS;
    }
    if (f->rdi==GFX_EVENT) {
        struct gfx_event event;
        if (used) { event=queue[head]; }
        else if (overflow && sequence<UINT64_MAX) {
            event=(struct gfx_event){sequence+1,dropped,GFX_RESYNC,0,pointer_x,pointer_y,pointer_buttons,0};
        } else { return 0; }
        if (!usercopy_to(f->rdx,&event,sizeof(event))) { return -SEYRIX_ERR_FAULT; }
        if (event.type==GFX_MOVE || event.type==GFX_BUTTON) { count_mouse(&mouse_consumed); }
        consumed_mouse=used && (event.type==GFX_MOVE || event.type==GFX_BUTTON);
        dequeue_at=latency_time_ns();
        if (used) {
            consumed_at=queued_at[head];
            maximum(&age_max,dequeue_at-consumed_at);
            if(consumed_mouse) { graphics_latency_sample(GFX_STAGE_AGE,dequeue_at-consumed_at); }
            head=(head+1)%GFX_QUEUE; --used;
        }
        else { ++sequence; overflow=false; }
        return 1;
    }
    struct gfx_present present={f->rdx,0,0};
    if (f->rdi==GFX_PRESENT && !usercopy_from(&present,f->rdx,sizeof(present))) { return -SEYRIX_ERR_FAULT; }
    for (unsigned int i=0;i<GFX_SURFACES;++i) {
        if (surfaces[i].handle && surfaces[i].handle==present.handle) {
            if (f->rdi==GFX_DESTROY) { surfaces[i].handle=0; return 0; }
            if (f->rdi==GFX_PRESENT) {
                struct gfx_surface *s=&surfaces[i].surface;
                uint64_t start=latency_time_ns();
                if (!usercopy_from(staging,s->buffer,(size_t)s->stride*s->height)) { return -SEYRIX_ERR_FAULT; }
                uint64_t copied=latency_time_ns();
                graphics_latency_sample(GFX_STAGE_COPY,copied-start);
                uint64_t written=framebuffer_graphics_present(staging,s->width,s->height,present.x,present.y);
                if(written>(uint64_t)INT64_MAX-present_bytes) { present_bytes=INT64_MAX; }
                else { present_bytes+=written; }
                graphics_latency_sample(GFX_STAGE_PRESENT,latency_time_ns()-copied);
                ++present_count; present_pixels+=(uint64_t)s->width*s->height;
                maximum(&present_max,latency_time_ns()-start); return 0;
            }
        }
    }
    return f->rdi==GFX_DESTROY || f->rdi==GFX_PRESENT ? -SEYRIX_ERR_BADF : -SEYRIX_ERR_INVAL;
}
