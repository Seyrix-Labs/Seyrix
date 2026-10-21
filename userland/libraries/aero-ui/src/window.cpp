#include "aero/window.hpp"
#include "aero/application.hpp"
#include <seyrix/libc.h>
#include <seyrix/ipc.h>
#include <seyrix/memory.h>
#include <seyrix/trace.h>

namespace Aero {

Window::Window(Application &application,const char *title,uint16_t width,uint16_t height)
    : application_(&application),title_{},window_id_(0),frame_generation_(0),width_(width),height_(height),pixels_(nullptr),
      shown_(false),created_(false),dirty_(false),first_pixel_reported_(false),dirty_rect_{}
{
    uint64_t count=(uint64_t)width*height;
    if(width>=AERO_RESIZE_WIDTH_MIN && width<=AERO_CLIENT_WIDTH_MAX &&
       height>=AERO_RESIZE_HEIGHT_MIN && height<=AERO_CLIENT_HEIGHT_MAX &&
       count<=SIZE_MAX/sizeof(uint32_t)) {
        pixels_=static_cast<uint32_t *>(seyrix_memory_allocate((size_t)(count*sizeof(uint32_t)),alignof(uint32_t)));
        if(pixels_) { memset(pixels_,0,(size_t)(count*sizeof(uint32_t))); seyrix_trace_value("initial_pixel_buffer_bytes",count*sizeof(uint32_t)); }
    }
    (void)setBounds(0,0,width,height);
    (void)setTitle(title);
}

Window::~Window()
{ if(pixels_) { seyrix_memory_free(pixels_); pixels_=nullptr; } }

bool Window::show()
{
    if(created_) { return true; }
    if(!pixels_ || width_<AERO_RESIZE_WIDTH_MIN || width_>AERO_CLIENT_WIDTH_MAX ||
       height_<AERO_RESIZE_HEIGHT_MIN || height_>AERO_CLIENT_HEIGHT_MAX) { return false; }
    shown_=true;
    requestRedraw();
    return true;
}

bool Window::setTitle(const char *title)
{
    if(!title) { return false; }
    uint32_t length=0;
    while(length<AERO_TITLE_MAX && title[length]) {
        uint8_t character=(uint8_t)title[length];
        title_[length]=(character>=0x20u && character<=0x7eu) ? (char)character : '?';
        ++length;
    }
    title_[length]=0;
    bool complete=title[length]==0;
    if(created_ && !sendTitle()) { return false; }
    return complete;
}

void Window::requestRedraw()
{ invalidate({0,0,width_,height_}); }

void Window::invalidate(Rect rectangle)
{
    if(!width_ || !height_ || !rectangle.width || !rectangle.height) { return; }
    int64_t left=rectangle.x<0 ? 0 : rectangle.x;
    int64_t top=rectangle.y<0 ? 0 : rectangle.y;
    int64_t right=(int64_t)rectangle.x+rectangle.width;
    int64_t bottom=(int64_t)rectangle.y+rectangle.height;
    if(right>width_) { right=width_; } if(bottom>height_) { bottom=height_; }
    if(left>=right || top>=bottom) { return; }
    if(!dirty_) {
        dirty_rect_={(int32_t)left,(int32_t)top,(uint32_t)(right-left),(uint32_t)(bottom-top)};
        dirty_=true; return;
    }
    int64_t oldRight=(int64_t)dirty_rect_.x+dirty_rect_.width;
    int64_t oldBottom=(int64_t)dirty_rect_.y+dirty_rect_.height;
    if(left>dirty_rect_.x) { left=dirty_rect_.x; }
    if(top>dirty_rect_.y) { top=dirty_rect_.y; }
    if(right<oldRight) { right=oldRight; }
    if(bottom<oldBottom) { bottom=oldBottom; }
    dirty_rect_={(int32_t)left,(int32_t)top,(uint32_t)(right-left),(uint32_t)(bottom-top)};
}

bool Window::sendTitle()
{
    struct aero_title request={};
    request.version=AERO_PROTOCOL_VERSION;
    request.window_id=window_id_;
    while(request.length<AERO_TITLE_MAX && title_[request.length]) { ++request.length; }
    for(uint16_t index=0;index<request.length;++index) { request.text[index]=title_[index]; }
    request.text[request.length]=0;
    if(!application_->send(AERO_MESSAGE_TITLE,&request,sizeof(request))) { return false; }
    return true;
}

bool Window::createOnServer()
{
    if(!shown_ || created_) { return created_; }
    struct aero_create request={AERO_PROTOCOL_VERSION,width_,height_,0};
    if(!application_->send(AERO_MESSAGE_CREATE,&request,sizeof(request))) { return false; }
    struct ipc_message response;
    if(!application_->receive(response) || response.type!=AERO_MESSAGE_CREATED ||
       response.length!=sizeof(struct aero_created)) {
        application_->error_=Error::WindowCreationFailed; return false;
    }
    struct aero_created created={};
    memcpy(&created,response.data,sizeof(created));
    if(created.version!=AERO_PROTOCOL_VERSION || created.reserved || !created.window_id) {
        application_->error_=Error::ProtocolError; return false;
    }
    window_id_=created.window_id;
    application_->window_id_=window_id_;
    created_=true;
    seyrix_trace("window_registered");
    if(!sendTitle()) { return false; }
    requestRedraw();
    return true;
}

bool Window::flushRedraw()
{
    if(!created_ || !dirty_) { return true; }
    bool initialFlush=!first_pixel_reported_;
    uint64_t pixelMessageCount=0,pixelBatchCount=0;
    static struct ipc_message pixel_messages[IPC_DEPTH];
    static unsigned int pixel_message_count;
    auto flushPixelBatch=[&]() -> bool {
        if(!pixel_message_count) { return true; }
        int64_t sent=ipc_send_batch(application_->channel_,pixel_messages,pixel_message_count,0);
        if(sent!=(int64_t)pixel_message_count) {
            pixel_message_count=0; application_->error_=Error::IpcError; return false;
        }
        pixel_message_count=0;
        ++pixelBatchCount;
        if(!first_pixel_reported_) {
            first_pixel_reported_=true; seyrix_trace("first_pixel_submission");
        }
        return true;
    };
    auto queuePixelMessage=[&](const struct ipc_message &message) -> bool {
        ++pixelMessageCount;
        pixel_messages[pixel_message_count++]=message;
        return pixel_message_count<IPC_DEPTH || flushPixelBatch();
    };
    int64_t right=(int64_t)dirty_rect_.x+dirty_rect_.width;
    int64_t bottom=(int64_t)dirty_rect_.y+dirty_rect_.height;
    if(dirty_rect_.x<0 || dirty_rect_.y<0 || right>(int64_t)width_ || bottom>(int64_t)height_ ||
       !dirty_rect_.width || !dirty_rect_.height) {
        dirty_=false; return true;
    }
    Canvas canvas(pixels_,width_,height_,width_);
    if(!canvas.isValid() || !canvas.pushClip(dirty_rect_)) { application_->error_=Error::InvalidState; return false; }
    paintTree(canvas,0,0);
    canvas.popClip();
    for(uint32_t y=(uint32_t)dirty_rect_.y;y<(uint32_t)bottom;++y) {
        uint32_t first=(uint32_t)dirty_rect_.x,last=(uint32_t)right;
        uint32_t runs=0;
        for(uint32_t at=first;at<last;) {
            uint32_t color=pixels_[y*(uint32_t)width_+at]&0x00ffffffu;
            ++at;
            while(at<last && (pixels_[y*(uint32_t)width_+at]&0x00ffffffu)==color) { ++at; }
            ++runs;
        }
        uint32_t run_messages=(runs+AERO_PIXEL_RUNS_MAX-1u)/AERO_PIXEL_RUNS_MAX;
        uint32_t raw_messages=(last-first+AERO_PIXEL_CHUNK_MAX-1u)/AERO_PIXEL_CHUNK_MAX;
        if(run_messages<raw_messages) {
            uint32_t x=first;
            while(x<last) {
                struct ipc_message message={};
                struct aero_pixel_run_update header={AERO_PROTOCOL_VERSION,0,window_id_,
                    y*(uint32_t)width_+x,0,0};
                header.generation_low=(uint16_t)frame_generation_;
                header.generation_high=(uint16_t)(frame_generation_>>16);
                uint32_t cursor=x;
                while(cursor<last && header.count<AERO_PIXEL_RUNS_MAX) {
                    uint32_t color=pixels_[y*(uint32_t)width_+cursor]&0x00ffffffu;
                    uint32_t start=cursor++;
                    while(cursor<last && (pixels_[y*(uint32_t)width_+cursor]&0x00ffffffu)==color) { ++cursor; }
                    struct aero_pixel_run run={(uint16_t)(cursor-start),0,color};
                    memcpy(message.data+AERO_PIXEL_HEADER_SIZE+(uint32_t)header.count*sizeof(run),&run,sizeof(run));
                    ++header.count;
                }
                message.version=IPC_VERSION; message.type=AERO_MESSAGE_PIXEL_RUNS;
                message.length=AERO_PIXEL_HEADER_SIZE+(uint32_t)header.count*sizeof(struct aero_pixel_run);
                memcpy(message.data,&header,sizeof(header));
                if(!queuePixelMessage(message)) { return false; }
                x=cursor;
            }
        } else {
            uint32_t x=first;
            while(x<last) {
                uint32_t count=last-x;
                if(count>AERO_PIXEL_CHUNK_MAX) { count=AERO_PIXEL_CHUNK_MAX; }
                struct ipc_message message={};
                struct aero_pixel_update header={AERO_PROTOCOL_VERSION,0,window_id_,
                    y*(uint32_t)width_+x,(uint16_t)count,0};
                header.generation_low=(uint16_t)frame_generation_;
                header.generation_high=(uint16_t)(frame_generation_>>16);
                message.version=IPC_VERSION; message.type=AERO_MESSAGE_PIXELS;
                message.length=AERO_PIXEL_HEADER_SIZE+count*sizeof(uint32_t);
                memcpy(message.data,&header,sizeof(header));
                memcpy(message.data+sizeof(header),pixels_+y*(uint32_t)width_+x,count*sizeof(uint32_t));
                if(!queuePixelMessage(message)) { return false; }
                x+=count;
            }
        }
    }
    if(!flushPixelBatch()) { return false; }
    if(initialFlush) {
        seyrix_trace_value("initial_pixel_ipc_messages",pixelMessageCount);
        seyrix_trace_value("initial_pixel_ipc_batches",pixelBatchCount);
    }
    dirty_=false;
    dirty_rect_={0,0,0,0};
    return true;
}

bool Window::resize(uint16_t width,uint16_t height,const void *requestValue)
{
    const struct aero_resize *request=static_cast<const struct aero_resize *>(requestValue);
    if(!request || request->window_id!=window_id_ || request->version!=AERO_PROTOCOL_VERSION ||
       request->reserved || request->width!=width || request->height!=height || !request->serial ||
       width<AERO_RESIZE_WIDTH_MIN || width>AERO_CLIENT_WIDTH_MAX ||
       height<AERO_RESIZE_HEIGHT_MIN || height>AERO_CLIENT_HEIGHT_MAX) {
        application_->error_=Error::ProtocolError; return false;
    }
    uint64_t count=(uint64_t)width*height;
    if(count>SIZE_MAX/sizeof(uint32_t)) { application_->error_=Error::ProtocolError; return false; }
    uint32_t *replacement=static_cast<uint32_t *>(seyrix_memory_allocate((size_t)(count*sizeof(uint32_t)),alignof(uint32_t)));
    if(!replacement) {
        struct aero_resize reject=*request;
        if(!application_->send(AERO_MESSAGE_RESIZE_REJECT,&reject,sizeof(reject))) { return false; }
        return true;
    }
    memset(replacement,0,(size_t)(count*sizeof(uint32_t)));
    seyrix_trace_value("resize_peak_dynamic_bytes",seyrix_memory_peak_dynamic_bytes());
    uint32_t oldWidth=width_,oldHeight=height_;
    uint32_t copyWidth=width<oldWidth ? width : oldWidth;
    uint32_t copyHeight=height<oldHeight ? height : oldHeight;
    for(uint32_t row=0;row<copyHeight;++row) {
        memcpy(replacement+(size_t)row*width,pixels_+(size_t)row*oldWidth,copyWidth*sizeof(uint32_t));
    }
    uint32_t *oldPixels=pixels_;
    pixels_=replacement; width_=width; height_=height;
    (void)setBounds(0,0,width_,height_);
    for(uint8_t index=0;index<childCount();++index) {
        Widget *child=childAt(index); if(!child) { continue; }
        if(child->stretch()) {
            Rect old=child->bounds();
            (void)child->setBounds(old.x,old.y,width_,height_);
        }
    }
    struct aero_resize ack=*request;
    if(!application_->send(AERO_MESSAGE_RESIZE_ACK,&ack,sizeof(ack))) { pixels_=oldPixels; width_=(uint16_t)oldWidth; height_=(uint16_t)oldHeight; seyrix_memory_free(replacement); return false; }
    if(oldPixels) { seyrix_memory_free(oldPixels); }
    frame_generation_=request->serial;
    requestRedraw();
    if(!flushRedraw()) { return false; }
    return application_->send(AERO_MESSAGE_RESIZE_FRAME_READY,&ack,sizeof(ack));
}

void Window::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    const Theme &colors=application_->theme();
    (void)canvas.fillRect({absoluteX,absoluteY,width_,height_},colors.window);
    Container::paint(canvas,absoluteX,absoluteY);
}

Widget *Window::findWidgetAt(int32_t x,int32_t y)
{ return hitTest(x,y,{0,0,width_,height_}); }

}
