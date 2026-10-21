#ifndef SEYRIX_USER_GRAPHICS_H
#define SEYRIX_USER_GRAPHICS_H
#include <stdbool.h>
#include <seyrix/graphics_abi.h>
#include <seyrix/syscall.h>
static inline int64_t gfx_call(unsigned int operation,uint64_t token,uint64_t argument)
{ return seyrix_syscall6(SEYRIX_SYS_GRAPHICS,operation,token,argument,0,0,0); }
static inline int64_t gfx_query(struct gfx_display *display)
{ return gfx_call(GFX_QUERY,0,(uint64_t)display); }
static inline int64_t gfx_acquire(void) { return gfx_call(GFX_ACQUIRE,0,0); }
static inline int64_t gfx_release(uint64_t token) { return gfx_call(GFX_RELEASE,token,0); }
static inline int64_t gfx_create(uint64_t token,const struct gfx_surface *surface)
{ return gfx_call(GFX_CREATE,token,(uint64_t)surface); }
static inline int64_t gfx_create_frame(uint64_t token,const struct gfx_surface *surface)
{ return gfx_call(GFX_CREATE_FRAME,token,(uint64_t)surface); }
static inline int64_t gfx_destroy(uint64_t token,uint64_t handle)
{ return gfx_call(GFX_DESTROY,token,handle); }
static inline int64_t gfx_present(uint64_t token,uint64_t handle,int32_t x,int32_t y)
{ struct gfx_present p={handle,x,y}; return gfx_call(GFX_PRESENT,token,(uint64_t)&p); }
static inline int64_t gfx_present_bytes(uint64_t token)
{ return gfx_call(GFX_PRESENT_BYTES,token,0); }
static inline int64_t gfx_event(uint64_t token,struct gfx_event *event)
{ return gfx_call(GFX_EVENT,token,(uint64_t)event); }
/* Return GFX_WAIT_GRAPHICS, GFX_WAIT_IPC, or both; negative Seyrix error on
 * revocation, endpoint closure, or invalid arguments. The call consumes
 * neither source. Pass zero for an unused lease or IPC handle. */
static inline int64_t gfx_wait_any(uint64_t graphics_token,uint64_t ipc_handle,unsigned int sources)
{ return seyrix_syscall6(SEYRIX_SYS_GRAPHICS,GFX_WAIT_ANY,graphics_token,ipc_handle,sources,0,0); }
/* Same atomic graphics wait with up to GFX_WAIT_IPC_SET_MAX owned IPC
 * receive handles. IPC result bits 1..count identify the ready set entry. */
static inline int64_t gfx_wait_any_set(uint64_t graphics_token,const struct gfx_ipc_wait_set *set,unsigned int sources)
{ return seyrix_syscall6(SEYRIX_SYS_GRAPHICS,GFX_WAIT_ANY,graphics_token,(uint64_t)set,sources,0,0); }
/* Rendering helpers use bounded tightly packed surfaces, in private RAM. */
static inline void gfx_pixel(uint32_t *buffer,unsigned int width,unsigned int height,int32_t x,int32_t y,uint32_t color)
{
    if (width>GFX_WIDTH_MAX || height>GFX_HEIGHT_MAX || x<0 || y<0 || (uint32_t)x>=width || (uint32_t)y>=height) { return; }
    buffer[(uint32_t)y*width+(uint32_t)x]=color;
}
static inline void gfx_rect(uint32_t *buffer,unsigned int width,unsigned int height,int32_t x,int32_t y,uint32_t w,uint32_t h,uint32_t color)
{
    if (width>GFX_WIDTH_MAX || height>GFX_HEIGHT_MAX) { return; }
    int64_t right=(int64_t)x+w,bottom=(int64_t)y+h;
    int64_t left=x<0 ? 0 : x,top=y<0 ? 0 : y;
    if (right>width) { right=width; } if (bottom>height) { bottom=height; }
    for (int64_t row=top;row<bottom;++row) {
        for (int64_t column=left;column<right;++column) { buffer[row*width+column]=color; }
    }
}
#endif
