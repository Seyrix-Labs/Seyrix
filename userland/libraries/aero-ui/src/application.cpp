#include "aero/application.hpp"
#include "aero/button.hpp"
#include "aero/container.hpp"
#include "aero/window.hpp"
#include <seyrix/graphics.h>
#include <seyrix/ipc.h>
#include <seyrix/libc.h>
#include <seyrix/syscall.h>
#include <seyrix/memory.h>
#include <seyrix/trace.h>

namespace Aero {

static Application *active_application;
Application::Allocation Application::allocations_[Application::AllocationLimit]{};
uint8_t Application::allocation_count_;

static void collectFocusable(Widget *widget,Widget **items,uint8_t &count)
{
    if(!widget || !widget->isVisible() || !widget->isEnabled()) { return; }
    if(widget->isFocusable() && count<64u) { items[count++]=widget; }
    for(uint8_t child=0;child<widget->childCount() && count<64u;++child) {
        collectFocusable(widget->childAt(child),items,count);
    }
}

static int32_t localX(const Widget *widget,int32_t absolute)
{ return absolute-widget->absolutePosition().x; }
static int32_t localY(const Widget *widget,int32_t absolute)
{ return absolute-widget->absolutePosition().y; }

Application::Application(uint16_t appId)
    : app_id_(appId),channel_(0),window_id_(0),window_(nullptr),focus_(nullptr),capture_(nullptr),
      hover_(nullptr),theme_(Theme::Light()),error_(Error::None),
      registered_(false),connected_(false),running_(false),quit_requested_(false),focused_(false),shift_left_(false),shift_right_(false),
      event_dispatch_depth_(0)
{
    if(active_application) { error_=Error::InvalidState; return; }
    seyrix_trace("framework_init_begin");
    active_application=this;
    allocation_count_=0;
    for(uint8_t index=0;index<AllocationLimit;++index) { allocations_[index]={nullptr,nullptr,false,false}; }
    if(app_id_<AERO_APP_ONE || app_id_>AERO_APP_UI_DEMO) { error_=Error::InvalidState; }
    seyrix_trace("framework_init");
}

Application::~Application()
{
    running_=false;
    if(connected_ && channel_) { (void)ipc_close(channel_); }
    connected_=false; channel_=0;
    // Destroy owner roots first so Container destructors can destroy live children.
    // Allocation order is independent of ownership order: a child may be created
    // before its parent and attached later.
    for(uint8_t index=0;index<allocation_count_;++index) {
        Allocation &entry=allocations_[index];
        if(entry.active && !entry.pending && entry.object && entry.destroy &&
           !static_cast<Widget *>(entry.object)->parent_) {
            destroyWidget(static_cast<Widget *>(entry.object));
        }
    }
    // Keep cleanup bounded even if a future widget type violates the tree rules.
    for(uint8_t index=0;index<allocation_count_;++index) {
        Allocation &entry=allocations_[index];
        if(entry.active && entry.object && entry.destroy) {
            destroyWidget(static_cast<Widget *>(entry.object));
        }
    }
    if(active_application==this) { active_application=nullptr; allocation_count_=0; }
}

void *Application::allocateWidget(uint32_t size,uint32_t alignment)
{
    if(active_application!=this || !size || !alignment || alignment>16u ||
       (alignment&(alignment-1u))) { return nullptr; }
    return seyrix_memory_allocate(size,alignment);
}

bool Application::trackWidget(void *object,void (*destroy)(void *))
{
    if(!object || !destroy) { return false; }
    for(uint8_t index=0;index<allocation_count_;++index) {
        if(!allocations_[index].active) { allocations_[index]={object,destroy,true,false}; return true; }
    }
    if(allocation_count_>=AllocationLimit) { return false; }
    allocations_[allocation_count_++]={object,destroy,true,false};
    return true;
}

void Application::destroyWidget(Widget *widget)
{
    if(!widget) { return; }
    for(uint8_t index=allocation_count_;index>0;--index) {
        Allocation &entry=allocations_[index-1u];
        if(entry.active && entry.object==widget) {
            if(event_dispatch_depth_) {
                entry.pending=true;
                clearInteractionTree(widget);
                return;
            }
            entry.active=false;
            entry.pending=false;
            clearInteractionTree(widget);
            void *storage=entry.object;
            entry.destroy(entry.object);
            seyrix_memory_free(storage);
            return;
        }
    }
}

bool Application::pendingDestruction(const Widget *widget) const
{
    for(const Widget *current=widget;current;current=current->parent_) {
        for(uint8_t index=0;index<allocation_count_;++index) {
            const Allocation &entry=allocations_[index];
            if(entry.active && entry.pending && entry.object==current) { return true; }
        }
    }
    return false;
}

void Application::clearInteractionTree(Widget *widget)
{
    if(!widget) { return; }
    for(uint8_t index=0;index<widget->childCount();++index) {
        clearInteractionTree(widget->childAt(index));
    }
    if(capture_==widget) { capture_=nullptr; }
    if(hover_==widget) { hover_=nullptr; }
    if(focus_==widget) { focus_->focused_=false; focus_=nullptr; }
}

void Application::drainPendingDestruction()
{
    if(event_dispatch_depth_) { return; }
    for(uint8_t index=0;index<allocation_count_;++index) {
        Allocation &entry=allocations_[index];
        if(entry.active && entry.pending && entry.object) {
            Widget *widget=static_cast<Widget *>(entry.object);
            destroyWidget(widget);
        }
    }
}

Window *Application::createWindow(const char *title,uint16_t width,uint16_t height)
{
    if(error_!=Error::None || window_ || !title || width<AERO_RESIZE_WIDTH_MIN ||
       width>AERO_CLIENT_WIDTH_MAX || height<AERO_RESIZE_HEIGHT_MIN || height>AERO_CLIENT_HEIGHT_MAX) {
        error_=Error::InvalidState; return nullptr;
    }
    Window *created=make<Window>(*this,title,width,height);
    if(!created) { return nullptr; }
    if(!created->hasPixelBuffer()) {
        destroyWidget(created); error_=Error::AllocationFailed; return nullptr;
    }
    window_=created;
    created->attach(this,created,nullptr);
    created->setTreeWindow(created);
    return created;
}

bool Application::send(uint32_t type,const void *payload,uint32_t length)
{
    if(!connected_ || !channel_ || length>IPC_PAYLOAD || (length && !payload)) {
        error_=Error::InvalidState; return false;
    }
    struct ipc_message message={};
    message.version=IPC_VERSION; message.type=type; message.length=length;
    if(length) { memcpy(message.data,payload,length); }
    if(ipc_send(channel_,&message,0)<0) { error_=Error::IpcError; return false; }
    return true;
}

bool Application::receive(struct ipc_message &message)
{
    if(!connected_ || !channel_) { error_=Error::InvalidState; return false; }
    int64_t result=ipc_receive(channel_,&message,0);
    if(result<0) {
        error_=result==-SEYRIX_ERR_PIPE ? Error::Disconnected : Error::IpcError;
        return false;
    }
    if(message.version!=IPC_VERSION || message.reserved || message.length>IPC_PAYLOAD) {
        error_=Error::ProtocolError; return false;
    }
    return true;
}

bool Application::receivePending(struct ipc_message &message,bool &available)
{
    available=false;
    if(!connected_ || !channel_) { error_=Error::InvalidState; return false; }
    int64_t result=ipc_receive(channel_,&message,IPC_NONBLOCK);
    if(result==-SEYRIX_ERR_AGAIN) { return true; }
    if(result<0) {
        error_=result==-SEYRIX_ERR_PIPE ? Error::Disconnected : Error::IpcError;
        return false;
    }
    available=true;
    if(message.version!=IPC_VERSION || message.reserved || message.length>IPC_PAYLOAD) {
        error_=Error::ProtocolError; return false;
    }
    return true;
}

bool Application::connect()
{
    int64_t inherited=ipc_inherited();
    if(inherited<0) { error_=Error::NoInheritedChannel; return false; }
    channel_=(uint64_t)inherited;
    connected_=true;
    int64_t graphics=gfx_acquire();
    if(graphics!=-SEYRIX_ERR_ACCESS) {
        if(graphics>0) { (void)gfx_release((uint64_t)graphics); }
        error_=Error::RegistrationFailed; return false;
    }

    struct aero_register registration={AERO_PROTOCOL_VERSION,app_id_,
        AERO_CAP_RESIZE|AERO_CAP_APPEARANCE|AERO_CAP_TITLE|AERO_CAP_PIXEL_RUNS|AERO_CAP_RESIZE_REJECT|
        AERO_CAP_RESIZE_FRAME};
    if(!send(AERO_MESSAGE_REGISTER,&registration,sizeof(registration))) { return false; }
    struct ipc_message message;
    if(!receive(message)) { return false; }
    if(message.type!=AERO_MESSAGE_REGISTERED || message.length!=sizeof(struct aero_registered)) {
        error_=Error::RegistrationFailed; return false;
    }
    struct aero_registered registered={};
    memcpy(&registered,message.data,sizeof(registered));
    if(registered.version!=AERO_PROTOCOL_VERSION || registered.reserved || registered.app_id!=app_id_) {
        error_=Error::RegistrationFailed; return false;
    }
    registered_=true;

    struct aero_appearance_query query={AERO_PROTOCOL_VERSION,0};
    if(!send(AERO_MESSAGE_APPEARANCE_QUERY,&query,sizeof(query)) || !receive(message)) { return false; }
    if(message.type!=AERO_MESSAGE_APPEARANCE || message.length!=sizeof(struct aero_appearance_update)) {
        error_=Error::ProtocolError; return false;
    }
    struct aero_appearance_update appearance={};
    memcpy(&appearance,message.data,sizeof(appearance));
    if(appearance.version!=AERO_PROTOCOL_VERSION || appearance.reserved || appearance.mode>1u) {
        error_=Error::ProtocolError; return false;
    }
    theme_=appearance.mode==1u ? Theme::Dark() : Theme::Light();
    theme_.desktop=appearance.desktop; theme_.menu=appearance.menu; theme_.window=appearance.window;
    theme_.secondary=appearance.secondary; theme_.text=appearance.text; theme_.muted=appearance.muted;
    theme_.accent=appearance.accent; theme_.border=appearance.border;
    return true;
}

int Application::run()
{
    if(error_!=Error::None) { return (int)error_; }
    if(!window_ || !window_->isShown()) { error_=Error::InvalidState; return (int)error_; }
    if(!connect()) { if(connected_ && channel_) { (void)ipc_close(channel_); channel_=0; connected_=false; } return (int)error_; }
    if(!window_->createOnServer() || !window_->flushRedraw()) {
        if(error_==Error::None) { error_=Error::WindowCreationFailed; }
        (void)ipc_close(channel_); channel_=0; connected_=false; return (int)error_;
    }
    seyrix_trace("client_initial_render_complete");
    struct aero_ready ready={AERO_PROTOCOL_VERSION,0,window_id_};
    if(!send(AERO_MESSAGE_READY,&ready,sizeof(ready))) {
        (void)ipc_close(channel_); channel_=0; connected_=false; return (int)error_;
    }
    running_=true;
    while(running_ && error_==Error::None) {
        struct ipc_message message;
        if(!receive(message)) { break; }
        if(!dispatch(message)) { break; }
        for(unsigned int handled=1;handled<IPC_DEPTH && running_ && error_==Error::None;++handled) {
            bool available=false;
            struct ipc_message pending;
            if(!receivePending(pending,available)) { running_=false; break; }
            if(!available) { break; }
            if(!dispatch(pending)) { running_=false; break; }
        }
        if(running_ && window_ && !window_->flushRedraw()) { break; }
    }
    running_=false;
    if(connected_ && channel_) { (void)ipc_close(channel_); }
    channel_=0; connected_=false;
    return (int)error_;
}

bool Application::dispatch(const struct ipc_message &message)
{
    if(!window_) { error_=Error::InvalidState; return false; }
    if(message.type==AERO_MESSAGE_CLOSE_REQUEST) {
        if(message.length!=sizeof(struct aero_close)) { error_=Error::ProtocolError; return false; }
        struct aero_close request={}; memcpy(&request,message.data,sizeof(request));
        if(request.version!=AERO_PROTOCOL_VERSION || request.reserved || request.window_id!=window_id_) {
            error_=Error::ProtocolError; return false;
        }
        if(!send(AERO_MESSAGE_CLOSED,&request,sizeof(request))) { return false; }
        running_=false; quit_requested_=true; return true;
    }
    if(message.type==AERO_MESSAGE_CLOSED) {
        if(!quit_requested_ || message.length!=sizeof(struct aero_close)) { error_=Error::ProtocolError; return false; }
        struct aero_close response={}; memcpy(&response,message.data,sizeof(response));
        if(response.version!=AERO_PROTOCOL_VERSION || response.reserved || response.window_id!=window_id_) {
            error_=Error::ProtocolError; return false;
        }
        running_=false; return true;
    }
    if(message.type==AERO_MESSAGE_FOCUS) {
        if(message.length!=sizeof(struct aero_focus)) { error_=Error::ProtocolError; return false; }
        struct aero_focus focus={}; memcpy(&focus,message.data,sizeof(focus));
        if(focus.version!=AERO_PROTOCOL_VERSION || focus.window_id!=window_id_ || focus.focused>1u) {
            error_=Error::ProtocolError; return false;
        }
        focused_=focus.focused!=0;
        if(!focused_ && capture_) { cancelInteraction(capture_); }
        return true;
    }
    if(message.type==AERO_MESSAGE_KEY) {
        if(message.length!=sizeof(struct aero_key)) { error_=Error::ProtocolError; return false; }
        struct aero_key key={}; memcpy(&key,message.data,sizeof(key));
        if(key.version!=AERO_PROTOCOL_VERSION || key.window_id!=window_id_ || key.pressed>1u) {
            error_=Error::ProtocolError; return false;
        }
        dispatchKey(key); return true;
    }
    if(message.type==AERO_MESSAGE_MOUSE) {
        if(message.length!=sizeof(struct aero_mouse)) { error_=Error::ProtocolError; return false; }
        struct aero_mouse mouse={}; memcpy(&mouse,message.data,sizeof(mouse));
        if(mouse.version!=AERO_PROTOCOL_VERSION || mouse.window_id!=window_id_ ||
           mouse.x < -4096 || mouse.y < -4096 || mouse.x > 4096 || mouse.y > 4096 ||
           (mouse.type!=GFX_MOVE && mouse.type!=GFX_BUTTON && mouse.type!=GFX_SCROLL) ||
           (mouse.type==GFX_SCROLL && ((int32_t)mouse.value < -128 || (int32_t)mouse.value > 127))) {
            error_=Error::ProtocolError; return false;
        }
        dispatchPointer(mouse); return true;
    }
    if(message.type==AERO_MESSAGE_RESIZE) {
        if(message.length!=sizeof(struct aero_resize)) { error_=Error::ProtocolError; return false; }
        struct aero_resize resize={}; memcpy(&resize,message.data,sizeof(resize));
        if(resize.version!=AERO_PROTOCOL_VERSION || resize.reserved || resize.window_id!=window_id_ ||
           !resize.serial || resize.width<AERO_RESIZE_WIDTH_MIN || resize.width>AERO_CLIENT_WIDTH_MAX ||
           resize.height<AERO_RESIZE_HEIGHT_MIN || resize.height>AERO_CLIENT_HEIGHT_MAX) {
            error_=Error::ProtocolError; return false;
        }
        return window_->resize(resize.width,resize.height,&resize);
    }
    if(message.type==AERO_MESSAGE_APPEARANCE) {
        if(message.length!=sizeof(struct aero_appearance_update)) { error_=Error::ProtocolError; return false; }
        struct aero_appearance_update appearance={}; memcpy(&appearance,message.data,sizeof(appearance));
        if(appearance.version!=AERO_PROTOCOL_VERSION || appearance.reserved || appearance.mode>1u) {
            error_=Error::ProtocolError; return false;
        }
        theme_=appearance.mode==1u ? Theme::Dark() : Theme::Light();
        theme_.desktop=appearance.desktop; theme_.menu=appearance.menu; theme_.window=appearance.window;
        theme_.secondary=appearance.secondary; theme_.text=appearance.text; theme_.muted=appearance.muted;
        theme_.accent=appearance.accent; theme_.border=appearance.border;
        window_->requestRedraw(); return true;
    }
    error_=Error::ProtocolError;
    return false;
}

void Application::dispatchPointer(const struct aero_mouse &mouse)
{
    if(mouse.type==GFX_BUTTON && mouse.code!=0u) { return; }
    ++event_dispatch_depth_;
    PointerType type=PointerType::Move;
    if(mouse.type==GFX_BUTTON) { type=mouse.value ? PointerType::Press : PointerType::Release; }
    else if(mouse.type==GFX_SCROLL) { type=PointerType::Scroll; }
    int32_t x=mouse.x,y=mouse.y;
    Widget *target=nullptr;
    if(type==PointerType::Release && capture_) { target=capture_; }
    else if(type==PointerType::Move && capture_) { target=capture_; }
    else { target=window_->findWidgetAt(x,y); }

    if(type==PointerType::Move && !capture_ && hover_ && hover_!=target) {
        PointerEvent leave={PointerType::Move,localX(hover_,x),localY(hover_,y),mouse.buttons,0,0,false};
        if(hover_->isEnabled()) { (void)hover_->pointerEvent(leave); }
    }
    if(type==PointerType::Press) {
        if(target && target->isFocusable() && target->isEnabled()) { setFocus(target); }
        else { setFocus(nullptr); }
    }
    Widget *original=target;
    bool handled=false;
    if(target) {
        for(Widget *receiver=target;receiver;receiver=receiver->parent()) {
            bool inside=receiver->contains(x,y);
            PointerEvent event={type,localX(receiver,x),localY(receiver,y),mouse.buttons,
                mouse.code,type==PointerType::Scroll ? static_cast<int32_t>(mouse.value) : 0,inside};
            if(receiver->isEnabled()) { handled=receiver->pointerEvent(event); }
            if(handled) { target=receiver; break; }
        }
        if(type==PointerType::Press) {
            Widget *candidate=handled ? target : original;
            capture_=pendingDestruction(candidate) ? nullptr : candidate;
        }
        if(type==PointerType::Move && !capture_) { hover_=pendingDestruction(target) ? nullptr : target; }
    }
    if(type==PointerType::Release) {
        capture_=nullptr;
        Widget *under=window_->findWidgetAt(x,y);
        if(hover_!=under && hover_) {
            PointerEvent leave={PointerType::Move,localX(hover_,x),localY(hover_,y),mouse.buttons,0,0,false};
            if(hover_->isEnabled()) { (void)hover_->pointerEvent(leave); }
        }
        hover_=under;
    }
    --event_dispatch_depth_;
    drainPendingDestruction();
}

void Application::dispatchKey(const struct aero_key &key)
{
    if(key.usage==225u) { shift_left_=key.pressed!=0; }
    if(key.usage==229u) { shift_right_=key.pressed!=0; }
    if(!key.pressed) { return; }
    if(key.usage==AERO_KEY_ESCAPE) { (void)quit(); return; }
    if(key.usage==AERO_KEY_TAB) { focusNext(); return; }
    if(focus_ && focus_->isEnabled()) {
        Widget *target=focus_;
        ++event_dispatch_depth_;
        (void)target->keyEvent({key.usage,true,shift_left_||shift_right_});
        --event_dispatch_depth_;
        drainPendingDestruction();
    }
}

void Application::setFocus(Widget *widget)
{
    if(widget && (!widget->isFocusable() || !widget->isEnabled() || !widget->isVisible())) { widget=nullptr; }
    if(focus_==widget) { return; }
    Widget *previous=focus_; focus_=widget;
    if(previous) { previous->focused_=false; previous->invalidate(); }
    if(focus_) { focus_->focused_=true; focus_->invalidate(); }
}

void Application::focusNext()
{
    if(!window_) { return; }
    Widget *items[AllocationLimit]={nullptr}; uint8_t count=0;
    for(uint8_t child=0;child<window_->childCount() && count<AllocationLimit;++child) {
        collectFocusable(window_->childAt(child),items,count);
    }
    if(!count) { setFocus(nullptr); return; }
    uint8_t current=count;
    for(uint8_t index=0;index<count;++index) { if(items[index]==focus_) { current=index; break; } }
    setFocus(items[current==count ? 0u : (uint8_t)((current+1u)%count)]);
}

void Application::cancelInteraction(Widget *widget)
{
    if(!widget) { return; }
    if(capture_==widget) {
        PointerEvent release={PointerType::Release,-1,-1,0,0,0,false};
        if(widget->isEnabled()) { (void)widget->pointerEvent(release); }
        capture_=nullptr;
    }
    if(hover_==widget) { hover_=nullptr; }
    if(focus_==widget) { setFocus(nullptr); }
}

void Application::cancelInteractionTree(Widget *widget)
{
    if(!widget) { return; }
    for(uint8_t index=0;index<widget->childCount();++index) {
        cancelInteractionTree(widget->childAt(index));
    }
    cancelInteraction(widget);
}

bool Application::requestClose()
{
    if(!connected_ || !window_id_) { error_=Error::InvalidState; return false; }
    struct aero_close close={AERO_PROTOCOL_VERSION,0,window_id_};
    if(!send(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close))) { return false; }
    quit_requested_=true;
    return true;
}

bool Application::quit()
{
    if(quit_requested_) { return true; }
    if(!running_) { error_=Error::InvalidState; return false; }
    return requestClose();
}

}
