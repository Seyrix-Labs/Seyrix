#include "aero/scrollview.hpp"

namespace Aero {

static constexpr uint32_t ScrollbarWidth=10u;
static constexpr uint32_t ScrollbarMinimumThumb=20u;

ScrollView::ScrollView() : explicit_content_height_(0),scroll_offset_(0),content_root_(nullptr),dragging_scrollbar_(false),
    drag_start_y_(0),drag_start_offset_(0) {}

bool ScrollView::setContent(Widget *widget)
{
    if(!widget || content_root_ || childCount() || !addChild(widget)) { return false; }
    content_root_=widget; onBoundsChanged(); return true;
}

bool ScrollView::removeChild(Widget *widget)
{
    if(!widget) { return false; }
    if(widget==content_root_) {
        if(childCount()!=1u || childAt(0)!=widget) { return false; }
        content_root_=nullptr; explicit_content_height_=0; scroll_offset_=0; dragging_scrollbar_=false;
    }
    return Container::removeChild(widget);
}

uint32_t ScrollView::contentHeight() const
{
    if(explicit_content_height_) { return explicit_content_height_; }
    uint64_t bottom=0;
    for(uint8_t index=0;index<childCount();++index) {
        const Widget *child=childAt(index); if(!child) { continue; }
        Rect bounds=child->bounds();
        int64_t child_bottom=(int64_t)bounds.y+bounds.height;
        if(child_bottom>0 && (uint64_t)child_bottom>bottom) { bottom=(uint64_t)child_bottom; }
    }
    return bottom>32768u ? 32768u : (uint32_t)bottom;
}

uint32_t ScrollView::maximumOffset() const
{ uint32_t content=contentHeight(),viewport=bounds().height; return content>viewport ? content-viewport : 0u; }

bool ScrollView::setContentHeight(uint32_t height)
{
    if(height>32768u) { return false; }
    explicit_content_height_=height; onBoundsChanged(); invalidate(); return true;
}

void ScrollView::scrollTo(uint32_t offset)
{
    uint32_t maximum=maximumOffset(); if(offset>maximum) { offset=maximum; }
    if(scroll_offset_==offset) { return; }
    scroll_offset_=offset; invalidate();
}

void ScrollView::scrollBy(int32_t amount)
{
    int64_t next=(int64_t)scroll_offset_+amount;
    uint32_t maximum=maximumOffset();
    scrollTo(next<0 ? 0u : (uint64_t)next>maximum ? maximum : (uint32_t)next);
}

Point ScrollView::childOffset() const { return {0,-(int32_t)scroll_offset_}; }

uint32_t ScrollView::thumbHeight(uint32_t trackHeight) const
{
    uint32_t content=contentHeight(),viewport=bounds().height;
    if(!content || content<=viewport || !trackHeight) { return trackHeight; }
    uint64_t height=(uint64_t)trackHeight*viewport/content;
    if(height<ScrollbarMinimumThumb) { height=ScrollbarMinimumThumb; }
    return height>trackHeight ? trackHeight : (uint32_t)height;
}

uint32_t ScrollView::thumbTop(uint32_t trackHeight) const
{
    uint32_t maximum=maximumOffset(),thumb=thumbHeight(trackHeight);
    if(!maximum || trackHeight<=thumb) { return 0; }
    return (uint32_t)((uint64_t)(trackHeight-thumb)*scroll_offset_/maximum);
}

void ScrollView::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    Container::paint(canvas,absoluteX,absoluteY);
    uint32_t maximum=maximumOffset(),height=bounds().height;
    if(!maximum || height<=4u || bounds().width<ScrollbarWidth+8u) { return; }
    uint32_t trackHeight=height-4u,thumb=thumbHeight(trackHeight),top=thumbTop(trackHeight);
    int32_t x=absoluteX+(int32_t)bounds().width-(int32_t)ScrollbarWidth-2;
    int32_t y=absoluteY+2;
    (void)canvas.fillRoundedRect({x,y,ScrollbarWidth,trackHeight},5u,theme().secondary);
    (void)canvas.fillRoundedRect({x,y+(int32_t)top,ScrollbarWidth,thumb},5u,
        dragging_scrollbar_ ? theme().accent : theme().muted);
}

bool ScrollView::pointerEvent(const PointerEvent &event)
{
    uint32_t maximum=maximumOffset();
    Rect area=bounds();
    bool scrollbar=area.width>=ScrollbarWidth+8u && event.x>=(int32_t)area.width-(int32_t)ScrollbarWidth-4;
    uint32_t trackHeight=area.height>4u ? area.height-4u : 0u;
    uint32_t thumb=thumbHeight(trackHeight),top=thumbTop(trackHeight);
    if(event.type==PointerType::Scroll && maximum) { scrollBy(-event.wheel*32); return true; }
    if(event.type==PointerType::Press && event.inside && scrollbar && maximum) {
        int32_t trackY=event.y-2;
        if(trackY<(int32_t)top) { scrollBy(-(int32_t)area.height); }
        else if(trackY>=(int32_t)(top+thumb)) { scrollBy((int32_t)area.height); }
        else { dragging_scrollbar_=true; drag_start_y_=event.y; drag_start_offset_=scroll_offset_; invalidate(); }
        return true;
    }
    if(event.type==PointerType::Move && dragging_scrollbar_) {
        uint32_t travel=trackHeight>thumb ? trackHeight-thumb : 0u;
        if(travel) {
            int64_t delta=(int64_t)event.y-drag_start_y_;
            int64_t offset=(int64_t)drag_start_offset_+delta*maximum/travel;
            scrollTo(offset<0 ? 0u : (uint64_t)offset>maximum ? maximum : (uint32_t)offset);
        }
        return true;
    }
    if(event.type==PointerType::Release && dragging_scrollbar_) {
        dragging_scrollbar_=false; invalidate(); return true;
    }
    return false;
}

void ScrollView::onBoundsChanged()
{
    Widget *content=content_root_;
    if(content) {
        Rect child=content->bounds(),viewport=bounds();
        uint32_t width=viewport.width>child.width?viewport.width:child.width;
        uint32_t height=viewport.height>child.height?viewport.height:child.height;
        if(child.x!=0 || child.y!=0 || child.width!=width || child.height!=height) {
            (void)content->setBounds(0,0,width,height);
        }
    }
    uint32_t maximum=maximumOffset(); if(scroll_offset_>maximum) { scroll_offset_=maximum; }
}

}
