#include "aero/window.hpp"
#include "aero/application.hpp"
#include <seyrix/libc.h>
#include <seyrix/ipc.h>

namespace Aero {

static uint32_t window_pixels[AERO_CLIENT_WIDTH_MAX*AERO_CLIENT_HEIGHT_MAX];

Window::Window(Application &application,const char *title,uint16_t width,uint16_t height)
    : application_(&application),title_{},window_id_(0),width_(width),height_(height),
      shown_(false),created_(false),dirty_(false),dirty_rect_{}
{
    (void)setBounds(0,0,width,height);
    (void)setTitle(title);
}

Window::~Window() = default;

bool Window::show()
{
    if(created_) { return true; }
    if(width_<AERO_RESIZE_WIDTH_MIN || width_>AERO_CLIENT_WIDTH_MAX ||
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
    if(!sendTitle()) { return false; }
    requestRedraw();
    return true;
}

bool Window::flushRedraw()
{
    if(!created_ || !dirty_) { return true; }
    int64_t right=(int64_t)dirty_rect_.x+dirty_rect_.width;
    int64_t bottom=(int64_t)dirty_rect_.y+dirty_rect_.height;
    if(dirty_rect_.x<0 || dirty_rect_.y<0 || right>(int64_t)width_ || bottom>(int64_t)height_ ||
       !dirty_rect_.width || !dirty_rect_.height) {
        dirty_=false; return true;
    }
    Canvas canvas(window_pixels,width_,height_,width_);
    if(!canvas.isValid() || !canvas.pushClip(dirty_rect_)) { application_->error_=Error::InvalidState; return false; }
    paintTree(canvas,0,0);
    canvas.popClip();
    for(uint32_t y=(uint32_t)dirty_rect_.y;y<(uint32_t)bottom;++y) {
        uint32_t x=(uint32_t)dirty_rect_.x;
        uint32_t last=(uint32_t)right;
        while(x<last) {
            uint32_t count=last-x;
            if(count>AERO_PIXEL_CHUNK_MAX) { count=AERO_PIXEL_CHUNK_MAX; }
            struct ipc_message message={};
            struct aero_pixel_update header={AERO_PROTOCOL_VERSION,0,window_id_,y*(uint32_t)width_+x,
                (uint16_t)count,0};
            message.version=IPC_VERSION; message.type=AERO_MESSAGE_PIXELS;
            message.length=AERO_PIXEL_HEADER_SIZE+count*sizeof(uint32_t);
            memcpy(message.data,&header,sizeof(header));
            memcpy(message.data+sizeof(header),window_pixels+y*(uint32_t)width_+x,count*sizeof(uint32_t));
            if(ipc_send(application_->channel_,&message,0)<0) {
                application_->error_=Error::IpcError; return false;
            }
            x+=count;
        }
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
    width_=width; height_=height;
    (void)setBounds(0,0,width_,height_);
    for(uint8_t index=0;index<childCount();++index) {
        Widget *child=childAt(index); if(!child) { continue; }
        if(child->stretch()) {
            Rect old=child->bounds();
            (void)child->setBounds(old.x,old.y,width_,height_);
        }
    }
    struct aero_resize ack=*request;
    if(!application_->send(AERO_MESSAGE_RESIZE_ACK,&ack,sizeof(ack))) { return false; }
    requestRedraw();
    return flushRedraw();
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
