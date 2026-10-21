#include <aero/aero.hpp>
#include <seyrix/abi.h>
#include <seyrix/graphics.h>
#include <seyrix/ipc.h>
#include <seyrix/libc.h>

namespace {

enum class Scenario : uint8_t { Interactive, Typing, BadRegistration, BadMessage, NoChannel, GraphicsGranted, ResizeAllocationFailure, InitialAllocationFailure, ListEvents, ScrollEvents, TextEditing, WidgetRemoval, MalformedScroll };
static Scenario scenario;
static struct ipc_message incoming[24];
static uint32_t incoming_read,incoming_write;
static uint32_t app_id,click_count,tracked_destructors,close_count,registered_count;
static uint32_t title_count,pixel_count,resize_ack_count,resize_frame_ready_count,closed_count;
static uint32_t resize_reject_count,allocation_free_count,allocation_error_count;
static uint32_t debug_stage;
static uint32_t pixel_count_at_key_a,key_a_redraw_messages;
static bool typing_close_queued;
static bool title_updated;
static bool fail_next_allocation;
static uint32_t allocation_call_count;
alignas(16) static uint8_t host_memory[2u*1024u*1024u];
struct HostAllocation { void *pointer; size_t size; bool active; };
static HostAllocation host_allocations[256];
static size_t host_memory_used;
static bool ownership_child_alive,ownership_order_failed;
static uint32_t removal_parent_destroyed,removal_child_destroyed,removal_key_calls;
static bool removal_deferred_ok,removal_parent_saw_child_alive;

static void enqueue(uint32_t type,const void *payload,uint32_t length,uint32_t version=IPC_VERSION)
{
    if(incoming_write>=24u) { return; }
    struct ipc_message &message=incoming[incoming_write++];
    message={}; message.version=version; message.type=type; message.length=length;
    if(payload && length<=IPC_PAYLOAD) { memcpy(message.data,payload,length); }
}

static void queueMouse(uint32_t window,uint16_t type,int16_t x,int16_t y,uint32_t buttons,uint32_t value)
{
    struct aero_mouse event={AERO_PROTOCOL_VERSION,type,window,x,y,buttons,0,value};
    enqueue(AERO_MESSAGE_MOUSE,&event,sizeof(event));
}

static void queueKey(uint32_t window,uint32_t usage)
{
    struct aero_key event={AERO_PROTOCOL_VERSION,1,window,usage};
    enqueue(AERO_MESSAGE_KEY,&event,sizeof(event));
}

static void queueKeyState(uint32_t window,uint32_t usage,uint16_t pressed)
{
    struct aero_key event={AERO_PROTOCOL_VERSION,pressed,window,usage};
    enqueue(AERO_MESSAGE_KEY,&event,sizeof(event));
}

static uint32_t activeHostAllocations()
{
    uint32_t count=0; for(const HostAllocation &entry:host_allocations) { if(entry.active) { ++count; } }
    return count;
}

static void prepare(Scenario value)
{
    scenario=value; incoming_read=incoming_write=0; app_id=0;
    click_count=tracked_destructors=close_count=registered_count=0;
    title_count=pixel_count=resize_ack_count=resize_frame_ready_count=closed_count=0; title_updated=false;
    resize_reject_count=allocation_free_count=allocation_error_count=0; fail_next_allocation=false; allocation_call_count=0;
    host_memory_used=0; memset(host_allocations,0,sizeof(host_allocations));
    pixel_count_at_key_a=key_a_redraw_messages=0;
    typing_close_queued=false;
    removal_parent_destroyed=removal_child_destroyed=removal_key_calls=0;
    removal_deferred_ok=removal_parent_saw_child_alive=false;
    memset(incoming,0,sizeof(incoming));
}

struct DemoState { Aero::Window *window; };
static void onClick(void *context)
{
    ++click_count;
    DemoState *state=static_cast<DemoState *>(context);
    if(state && state->window) { (void)state->window->setTitle("Updated title"); }
}

class TrackedWidget final : public Aero::Widget {
public:
    ~TrackedWidget() override { ++tracked_destructors; }
};

class OwnershipChild final : public Aero::Widget {
public:
    ~OwnershipChild() override { ownership_child_alive=false; }
};

class OwnershipParent final : public Aero::Container {
public:
    ~OwnershipParent() override { if(!ownership_child_alive) { ownership_order_failed=true; } }
};

class RemovalParent final : public Aero::Container {
public:
    ~RemovalParent() override { removal_parent_saw_child_alive=removal_child_destroyed==0; ++removal_parent_destroyed; }
};

class SelfRemovingWidget final : public Aero::Widget {
public:
    SelfRemovingWidget() { setFocusable(true); }
    ~SelfRemovingWidget() override { ++removal_child_destroyed; }
protected:
    bool pointerEvent(const Aero::PointerEvent &event) override
    {
        if(event.type==Aero::PointerType::Press) { return true; }
        if(event.type!=Aero::PointerType::Move || !parent() || !parent()->parent()) { return false; }
        Aero::Container *parent_container=parent();
        Aero::Container *owner=parent_container->parent();
        bool removed=owner->removeChild(parent_container);
        removal_deferred_ok=removed && removal_parent_destroyed==0 && removal_child_destroyed==0 && !isFocused();
        return removed;
    }
    bool keyEvent(const Aero::KeyEvent &) override { ++removal_key_calls; return true; }
};

static bool runOwnershipOrder()
{
    prepare(Scenario::Interactive);
    ownership_child_alive=true; ownership_order_failed=false;
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("ownership order",160,100);
        Aero::Container *parent=app.make<OwnershipParent>();
        Aero::Widget *child=app.make<OwnershipChild>();
        if(!window || !parent || !child || !window->addChild(parent) || !parent->addChild(child) ||
           parent->addChild(window)) { return false; }
    }
    return !ownership_child_alive && !ownership_order_failed;
}

static bool runWidgetRemoval()
{
    prepare(Scenario::WidgetRemoval);
    removal_parent_destroyed=removal_child_destroyed=removal_key_calls=0;
    removal_deferred_ok=removal_parent_saw_child_alive=false;
    bool result=false;
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("widget removal",180,120);
        Aero::Container *parent=app.make<RemovalParent>();
        Aero::Widget *child=app.make<SelfRemovingWidget>();
        if(!window || !parent || !child || !parent->setBounds(0,0,100,70) ||
           !child->setBounds(0,0,50,30) || !window->addChild(parent) || !parent->addChild(child) ||
           !window->show() || app.run()!=0) { return false; }
        result=removal_deferred_ok && removal_parent_destroyed==1u && removal_child_destroyed==1u &&
            removal_parent_saw_child_alive && removal_key_calls==0u;
    }
    return result && activeHostAllocations()==0;
}

static bool runMalformedScroll()
{
    prepare(Scenario::MalformedScroll);
    bool result=false;
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("malformed scroll",180,120);
        result=window && window->show() && app.run()==static_cast<int>(Aero::Error::ProtocolError) && close_count==1u;
    }
    return result && activeHostAllocations()==0;
}

static bool runInteractive()
{
    prepare(Scenario::Interactive); debug_stage=1;
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("Aero host test",320,200);
        if(!window) { return false; } debug_stage=2;
        Aero::Layout *root=app.make<Aero::Layout>(Aero::Direction::Vertical,4,2);
        Aero::Button *button=app.make<Aero::Button>("Host button");
        Aero::TextField *field=app.make<Aero::TextField>(3);
        TrackedWidget *tracked=app.make<TrackedWidget>();
        if(!root || !button || !field || !tracked) { return false; } debug_stage=3;
        (void)root->setBounds(0,0,320,200); (void)root->setStretch(1);
        if(!window->addChild(root) || !root->add(button,32) || !root->add(field,32) || !root->add(tracked,24)) { return false; } debug_stage=4;
        if(button->parent()!=root || root->addChild(button)) { return false; } debug_stage=5;
        DemoState state={window}; button->setOnClick(onClick,&state);
        if(button->bounds().x!=4 || button->bounds().y!=4 || button->bounds().height!=32 ||
           field->bounds().x!=4 || field->bounds().y!=38 || field->bounds().height!=32) { return false; } debug_stage=6;
        if(field->setText("abcd") || field->length()!=3 || strcmp(field->text(),"abc")) { return false; } debug_stage=7;
        if(!field->setText("\xc3\xa9") || field->length()!=1 || strcmp(field->text(),"?")) { return false; } debug_stage=8;
        field->clear();
        if(!window->show()) { debug_stage=80; return false; }
        int runResult=app.run(); if(runResult!=0) { debug_stage=100u+(uint32_t)runResult; return false; }
        debug_stage=9;
        if(app.theme().appearance!=Aero::Appearance::Dark || window->width()!=300 || window->height()!=180) { return false; } debug_stage=10;
        if(click_count!=2) { debug_stage=111; return false; }
        if(strcmp(field->text(),"a") || field->cursor()!=1) { debug_stage=112; return false; }
        debug_stage=11;
        if(!title_updated || title_count<2 || !pixel_count || resize_ack_count!=1 ||
           resize_frame_ready_count!=1 || closed_count!=1) { return false; } debug_stage=12;
    }
    debug_stage=13; return tracked_destructors==1 && close_count==1 && activeHostAllocations()==0 && allocation_error_count==0;
}

static bool runListViewEvents()
{
    prepare(Scenario::ListEvents);
    bool result=false;
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("list host",260,160);
        Aero::ListView *list=app.make<Aero::ListView>();
        if(!window || !list || !list->setBounds(10,10,220,120)) { return false; }
        for(unsigned int index=0;index<Aero::ListView::ItemLimit;++index) { if(!list->addItem("entry")) { return false; } }
        if(list->addItem("overflow") || list->setSelected(128) || !list->setSelected(-1)) { return false; }
        list->scrollTo(UINT32_MAX);
        if(list->scrollOffset()!=3208u) { return false; }
        list->scrollTo(0); list->requestFocus();
        if(!window->addChild(list) || !window->show() || app.run()!=0) { return false; }
        result=list->selectedIndex()==5 && list->scrollOffset()==130u;
    }
    return result && activeHostAllocations()==0;
}

static uint32_t scroll_button_clicks;
static void onScrollButton(void *) { ++scroll_button_clicks; }

static bool runScrollViewEvents()
{
    prepare(Scenario::ScrollEvents); scroll_button_clicks=0;
    bool result=false;
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("scroll host",260,160);
        Aero::ScrollView *scroll=app.make<Aero::ScrollView>();
        Aero::Button *button=app.make<Aero::Button>("Scrolled button");
        if(!window || !scroll || !button || !scroll->setBounds(10,10,220,110) ||
           !button->setBounds(8,140,100,30) || !scroll->addChild(button) || !window->addChild(scroll)) { return false; }
        button->setOnClick(onScrollButton,nullptr);
        if(scroll->contentHeight()!=170u || !window->show() || app.run()!=0) { return false; }
        result=scroll->scrollOffset()==60u && button->absolutePosition().y==90 && scroll_button_clicks==1u;
    }
    return result && activeHostAllocations()==0;
}

static bool runTextEditing()
{
    prepare(Scenario::TextEditing);
    bool result=false;
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("text editing",240,100);
        Aero::TextField *field=app.make<Aero::TextField>(48);
        if(!window || !field || !field->setText("abcd") || !field->setBounds(10,10,60,32) ||
           !window->addChild(field)) { return false; }
        field->requestFocus();
        if(!window->show() || app.run()!=0) { return false; }
        if(strcmp(field->text(),"ab") || field->cursor()!=1u) { return false; }
        char long_text[49]; for(unsigned int index=0;index<48u;++index) { long_text[index]='z'; } long_text[48]=0;
        if(!field->setText(long_text) || field->length()!=48u || !field->horizontalOffset()) { return false; }
        result=true;
    }
    return result && activeHostAllocations()==0;
}

static bool runTextFieldRedraw()
{
    prepare(Scenario::Typing);
    Aero::Application app(AERO_APP_UI_DEMO);
    Aero::Window *window=app.createWindow("text redraw",640,360);
    Aero::TextField *field=app.make<Aero::TextField>(48);
    if(!window || !field || !field->setBounds(12,12,616,92) || !window->addChild(field)) { return false; }
    field->requestFocus();
    if(!window->show() || app.run()!=0) { return false; }
    return !strcmp(field->text(),"a") && key_a_redraw_messages>0u &&
        key_a_redraw_messages<128u && close_count==1u;
}

static bool runRegistrationFailure()
{
    prepare(Scenario::BadRegistration);
    Aero::Application app(AERO_APP_UI_DEMO);
    Aero::Window *window=app.createWindow("bad registration",160,100);
    return window && window->show() && app.run()==static_cast<int>(Aero::Error::RegistrationFailed) && close_count==1;
}

static bool runMalformedMessage()
{
    prepare(Scenario::BadMessage);
    Aero::Application app(AERO_APP_UI_DEMO);
    Aero::Window *window=app.createWindow("bad message",160,100);
    return window && window->show() && app.run()==static_cast<int>(Aero::Error::ProtocolError) && close_count==1;
}

static bool runNoChannel()
{
    prepare(Scenario::NoChannel);
    Aero::Application app(AERO_APP_UI_DEMO);
    Aero::Window *window=app.createWindow("no channel",160,100);
    return window && window->show() && app.run()==static_cast<int>(Aero::Error::NoInheritedChannel) && close_count==0;
}

static bool runAllocationFailure()
{
    prepare(Scenario::InitialAllocationFailure);
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        if(app.createWindow("allocation",160,100) || app.error()!=Aero::Error::AllocationFailed) { return false; }
    }
    prepare(Scenario::Interactive);
    Aero::Application app2(AERO_APP_UI_DEMO);
    Aero::Window *window=app2.createWindow("allocation table",160,100);
    if(!window) { return false; }
    for(unsigned int index=0;index<64u;++index) {
        if(!app2.make<Aero::Widget>()) { return app2.error()==Aero::Error::AllocationFailed; }
    }
    return false;
}

static bool runResizeAllocationFailure()
{
    prepare(Scenario::ResizeAllocationFailure);
    Aero::Application app(AERO_APP_UI_DEMO);
    Aero::Window *window=app.createWindow("resize allocation",320,200);
    if(!window || !window->show() || app.run()!=0) { return false; }
    return window->width()==320 && window->height()==200 && resize_ack_count==0 &&
        resize_reject_count==1 && allocation_error_count==1;
}

static bool runCanvasAndFonts()
{
    uint32_t pixels[32u*32u];
    for(unsigned int i=0;i<32u*32u;++i) { pixels[i]=0xff000000u; }
    Aero::Canvas canvas(pixels,32,32,32);
    if(!canvas.isValid() || !canvas.pushClip({8,8,8,8}) ||
       !canvas.fillRect({0,0,32,32},0xffff0000u)) { return false; }
    canvas.popClip();
    if(pixels[0]!=0xff000000u || pixels[8u*32u+8u]!=0x00ff0000u) { return false; }
    if(!canvas.fillRect({10,10,1,1},0x80ffffffu) || pixels[10u*32u+10u]!=0x00ff8080u) { return false; }
    Aero::Font inter=Aero::Font::System(14,Aero::FontWeight::Regular);
    Aero::Font semibold=Aero::Font::System(14,Aero::FontWeight::Semibold);
    Aero::Font unsupported=Aero::Font::System(15);
    if(!inter.isValid() || !semibold.isValid() || unsupported.isValid() ||
       !inter.measure("Inter").width || !inter.measure("\xc3\xa9").width) { return false; }
    if(!canvas.drawText({1,1},"A\xc3\xa9",0xffffffffu,semibold)) { return false; }
    const uint32_t iconPixels[]={0x80ff0000u,0xff00ff00u,0xff0000ffu,0xffffffffu};
    Aero::ImageView image={iconPixels,2,2,2};
    return canvas.blit({20,20},image) && pixels[20u*32u+20u]!=0xff000000u;
}

}

void operator delete(void *,size_t) noexcept {}

extern "C" int64_t seyrix_syscall6(uint64_t number,uint64_t argument0,uint64_t argument1,
                                    uint64_t argument2,uint64_t argument3,uint64_t argument4,uint64_t)
{
    (void)argument1;
    if(number==SEYRIX_SYS_IPC) {
        if(argument0==IPC_INHERITED) { return scenario==Scenario::NoChannel ? -SEYRIX_ERR_PIPE : 7; }
        if(argument0==IPC_CLOSE) { ++close_count; return 0; }
        if(argument0==IPC_SEND) {
            const struct ipc_message *sent=reinterpret_cast<const struct ipc_message *>(argument2);
            if(!sent || sent->version!=IPC_VERSION || sent->length>IPC_PAYLOAD) { return -SEYRIX_ERR_FAULT; }
            if(sent->type==AERO_MESSAGE_REGISTER) {
                struct aero_register request={}; memcpy(&request,sent->data,sizeof(request));
                app_id=request.app_id; ++registered_count;
                struct aero_registered reply={(uint16_t)(scenario==Scenario::BadRegistration ? 99u : AERO_PROTOCOL_VERSION),0,request.app_id};
                enqueue(AERO_MESSAGE_REGISTERED,&reply,sizeof(reply));
            } else if(sent->type==AERO_MESSAGE_APPEARANCE_QUERY) {
                struct aero_appearance_update reply={AERO_PROTOCOL_VERSION,0,0,0xffe8eef5u,0xeaf8fafcu,
                    0xfffdfefeu,0xffedf1f5u,0xff24313du,0xff667787u,0xff287bd1u,0xffb8c4d0u};
                enqueue(AERO_MESSAGE_APPEARANCE,&reply,sizeof(reply));
            } else if(sent->type==AERO_MESSAGE_CREATE) {
                struct aero_created reply={AERO_PROTOCOL_VERSION,0,71};
                enqueue(AERO_MESSAGE_CREATED,&reply,sizeof(reply));
            } else if(sent->type==AERO_MESSAGE_TITLE) {
                struct aero_title title={}; memcpy(&title,sent->data,sizeof(title)); ++title_count;
                if(title.length==13 && !strcmp(title.text,"Updated title")) { title_updated=true; }
            } else if(sent->type==AERO_MESSAGE_PIXELS || sent->type==AERO_MESSAGE_PIXEL_RUNS) { ++pixel_count; }
            else if(sent->type==AERO_MESSAGE_RESIZE_ACK) { ++resize_ack_count; }
            else if(sent->type==AERO_MESSAGE_RESIZE_FRAME_READY) { ++resize_frame_ready_count; }
            else if(sent->type==AERO_MESSAGE_RESIZE_REJECT) { ++resize_reject_count; }
            else if(sent->type==AERO_MESSAGE_CLOSED) { ++closed_count; }
            else if(sent->type==AERO_MESSAGE_READY) {
                if(scenario==Scenario::Interactive) {
                    struct aero_focus focus={AERO_PROTOCOL_VERSION,1,71}; enqueue(AERO_MESSAGE_FOCUS,&focus,sizeof(focus));
                    queueMouse(71,GFX_BUTTON,10,10,1,1); queueMouse(71,GFX_MOVE,500,190,1,0); queueMouse(71,GFX_BUTTON,500,190,0,0);
                    queueMouse(71,GFX_BUTTON,10,10,1,1); queueMouse(71,GFX_BUTTON,10,10,0,0);
                    queueKey(71,AERO_KEY_TAB); queueKey(71,4); queueKey(71,5); queueKey(71,6); queueKey(71,7);
                    queueKey(71,80); queueKey(71,42); queueKey(71,76);
                    queueKey(71,AERO_KEY_TAB); queueKey(71,40);
                    struct aero_resize resize={AERO_PROTOCOL_VERSION,300,180,0,71,1};
                    enqueue(AERO_MESSAGE_RESIZE,&resize,sizeof(resize));
                    struct aero_appearance_update dark={AERO_PROTOCOL_VERSION,1,0,0xff151d27u,0xe9232c37u,
                        0xff252d38u,0xff303a47u,0xfff1f4f7u,0xffaab7c5u,0xff62a9f5u,0xff4d5a69u};
                    enqueue(AERO_MESSAGE_APPEARANCE,&dark,sizeof(dark));
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71}; enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close));
                } else if(scenario==Scenario::Typing) {
                    queueKey(71,4u);
                } else if(scenario==Scenario::ResizeAllocationFailure) {
                    fail_next_allocation=true;
                    struct aero_resize resize={AERO_PROTOCOL_VERSION,300,180,0,71,1};
                    enqueue(AERO_MESSAGE_RESIZE,&resize,sizeof(resize));
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71}; enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close));
                } else if(scenario==Scenario::ListEvents) {
                    queueKey(71,81u); queueKey(71,81u);
                    queueMouse(71,GFX_SCROLL,20,20,0,(uint32_t)-2);
                    queueMouse(71,GFX_BUTTON,20,20,1,1); queueMouse(71,GFX_BUTTON,20,20,0,0);
                    queueKey(71,82u);
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71}; enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close));
                } else if(scenario==Scenario::ScrollEvents) {
                    queueMouse(71,GFX_SCROLL,20,30,0,(uint32_t)-2);
                    queueMouse(71,GFX_BUTTON,25,95,1,1); queueMouse(71,GFX_BUTTON,25,95,0,0);
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71}; enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close));
                } else if(scenario==Scenario::TextEditing) {
                    queueKeyState(71,225u,1); queueKey(71,80u); queueKey(71,42u); queueKeyState(71,225u,0);
                    queueKey(71,74u); queueKey(71,80u); queueKey(71,77u);
                    queueKeyState(71,225u,1); queueKey(71,80u); queueKey(71,76u); queueKeyState(71,225u,0);
                    queueKey(71,74u); queueKey(71,42u); queueKey(71,77u); queueKey(71,76u);
                    queueMouse(71,GFX_BUTTON,22,20,1,1); queueMouse(71,GFX_BUTTON,22,20,0,0);
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71}; enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close));
                } else if(scenario==Scenario::WidgetRemoval) {
                    queueMouse(71,GFX_BUTTON,20,20,1,1); queueMouse(71,GFX_MOVE,20,20,1,0);
                    queueMouse(71,GFX_BUTTON,20,20,0,0); queueKey(71,4u);
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71}; enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close));
                } else if(scenario==Scenario::MalformedScroll) {
                    queueMouse(71,GFX_SCROLL,20,20,0,0x7fffffffu);
                } else if(scenario==Scenario::BadMessage) {
                    enqueue(AERO_MESSAGE_FOCUS,nullptr,0,0);
                }
            }
            return 0;
        }
        if(argument0==IPC_SEND_BATCH) {
            if(!argument4 || argument4>IPC_DEPTH) { return -SEYRIX_ERR_INVAL; }
            const struct ipc_message *messages=reinterpret_cast<const struct ipc_message *>(argument2);
            if(!messages) { return -SEYRIX_ERR_FAULT; }
            for(uint64_t index=0;index<argument4;++index) {
                const struct ipc_message &sent=messages[index];
                if(sent.version!=IPC_VERSION || sent.reserved || sent.length>IPC_PAYLOAD) { return -SEYRIX_ERR_INVAL; }
                if(sent.type==AERO_MESSAGE_PIXELS || sent.type==AERO_MESSAGE_PIXEL_RUNS) { ++pixel_count; }
            }
            return (int64_t)argument4;
        }
        if(argument0==IPC_RECEIVE) {
            if(incoming_read>=incoming_write) {
                if(argument3&IPC_NONBLOCK) { return -SEYRIX_ERR_AGAIN; }
                if(scenario==Scenario::Typing && !typing_close_queued) {
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71};
                    enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close)); typing_close_queued=true;
                    key_a_redraw_messages=pixel_count-pixel_count_at_key_a;
                } else { return -SEYRIX_ERR_PIPE; }
            }
            struct ipc_message *received=reinterpret_cast<struct ipc_message *>(argument2);
            *received=incoming[incoming_read++];
            if((scenario==Scenario::Interactive || scenario==Scenario::Typing) && received->type==AERO_MESSAGE_KEY &&
               received->length==sizeof(struct aero_key)) {
                struct aero_key key={}; memcpy(&key,received->data,sizeof(key));
                if(key.usage==4u) { pixel_count_at_key_a=pixel_count; }
                else if(scenario==Scenario::Interactive && key.usage==5u && pixel_count_at_key_a) {
                    key_a_redraw_messages=pixel_count-pixel_count_at_key_a;
                }
            }
            return 1;
        }
        if(argument0==IPC_RECEIVE_BATCH) {
            if(!argument4 || argument4>IPC_DEPTH) { return -SEYRIX_ERR_INVAL; }
            if(incoming_read>=incoming_write) {
                if(argument3&IPC_NONBLOCK) { return -SEYRIX_ERR_AGAIN; }
                if(scenario==Scenario::Typing && !typing_close_queued) {
                    struct aero_close close={AERO_PROTOCOL_VERSION,0,71};
                    enqueue(AERO_MESSAGE_CLOSE_REQUEST,&close,sizeof(close)); typing_close_queued=true;
                    key_a_redraw_messages=pixel_count-pixel_count_at_key_a;
                } else { return -SEYRIX_ERR_PIPE; }
            }
            struct ipc_message *received=reinterpret_cast<struct ipc_message *>(argument2);
            if(!received) { return -SEYRIX_ERR_FAULT; }
            uint64_t count=incoming_write-incoming_read;
            if(count>argument4) { count=argument4; }
            for(uint64_t index=0;index<count;++index) { received[index]=incoming[incoming_read++]; }
            return (int64_t)count;
        }
        return -SEYRIX_ERR_INVAL;
    }
    if(number==SEYRIX_SYS_GRAPHICS) {
        return argument0==GFX_ACQUIRE ?
            (scenario==Scenario::GraphicsGranted ? 42 : -SEYRIX_ERR_ACCESS) : 0;
    }
    return -SEYRIX_ERR_NOSYS;
}

extern "C" __declspec(dllexport) int phase9e_host_validate(void)
{
    if(!runCanvasAndFonts()) { return 1; }
    if(!runOwnershipOrder()) { return 9; }
    if(!runInteractive()) { return 200+(int)debug_stage; }
    if(!runTextFieldRedraw()) { return 8; }
    if(!runRegistrationFailure()) { return 3; }
    if(!runMalformedMessage()) { return 4; }
    if(!runNoChannel()) { return 5; }
    if(!runAllocationFailure()) { return 6; }
    if(!runResizeAllocationFailure()) { return 10; }
    if(!runListViewEvents()) { return 11; }
    if(!runScrollViewEvents()) { return 12; }
    if(!runTextEditing()) { return 13; }
    if(!runWidgetRemoval()) { return 14; }
    if(!runMalformedScroll()) { return 15; }
    prepare(Scenario::GraphicsGranted);
    {
        Aero::Application app(AERO_APP_UI_DEMO);
        Aero::Window *window=app.createWindow("graphics denial",160,100);
        if(!window || !window->show() || app.run()!=static_cast<int>(Aero::Error::RegistrationFailed) || !close_count) { return 7; }
    }
    return 0;
}

extern "C" void *seyrix_memory_allocate(size_t size,size_t alignment)
{
    ++allocation_call_count;
    if(!size || !alignment || alignment>16u || (alignment&(alignment-1u))) { ++allocation_error_count; return nullptr; }
    if((scenario==Scenario::InitialAllocationFailure && allocation_call_count==2u) || fail_next_allocation) {
        fail_next_allocation=false; ++allocation_error_count; return nullptr;
    }
    size_t aligned=(host_memory_used+alignment-1u)&~(alignment-1u);
    if(aligned>sizeof(host_memory) || size>sizeof(host_memory)-aligned) { ++allocation_error_count; return nullptr; }
    void *pointer=host_memory+aligned;
    for(unsigned int index=0;index<256u;++index) {
        if(host_allocations[index].active) { continue; }
        host_allocations[index]={pointer,size,true}; host_memory_used=aligned+size; return pointer;
    }
    ++allocation_error_count; return nullptr;
}

extern "C" void seyrix_memory_free(void *pointer)
{
    if(!pointer) { return; }
    for(unsigned int index=0;index<256u;++index) {
        if(host_allocations[index].active && host_allocations[index].pointer==pointer) {
            host_allocations[index].active=false; ++allocation_free_count; return;
        }
    }
    ++allocation_error_count;
}

extern "C" uint64_t seyrix_memory_peak_dynamic_bytes(void) { return 0; }
extern "C" void seyrix_trace(const char *) {}
extern "C" void seyrix_trace_value(const char *,uint64_t) {}
