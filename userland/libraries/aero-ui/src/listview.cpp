#include "aero/listview.hpp"

namespace Aero {

static constexpr uint32_t ListScrollbarWidth=10u;
static constexpr uint32_t ListThumbMinimum=20u;

ListView::ListView() : items_{},count_(0),selected_(-1),hovered_(-1),scroll_offset_(0),
    dragging_scrollbar_(false),drag_start_y_(0),drag_start_offset_(0)
{ setFocusable(true); }

uint32_t ListView::contentHeight() const { return (uint32_t)count_*RowHeight; }
uint32_t ListView::maximumOffset() const
{ uint32_t content=contentHeight(),viewport=bounds().height; return content>viewport ? content-viewport : 0u; }
uint32_t ListView::trackHeight() const { uint32_t height=bounds().height; return height>4u ? height-4u : 0u; }
uint32_t ListView::thumbHeight() const
{
    uint32_t track=trackHeight(),content=contentHeight(),viewport=bounds().height;
    if(!content || content<=viewport || !track) { return track; }
    uint64_t size=(uint64_t)track*viewport/content;
    if(size<ListThumbMinimum) { size=ListThumbMinimum; }
    return size>track ? track : (uint32_t)size;
}
uint32_t ListView::thumbTop() const
{
    uint32_t maximum=maximumOffset(),track=trackHeight(),thumb=thumbHeight();
    return !maximum || track<=thumb ? 0u : (uint32_t)((uint64_t)(track-thumb)*scroll_offset_/maximum);
}

void ListView::clear()
{
    if(!count_) { return; }
    count_=0; selected_=hovered_=-1; scroll_offset_=0; invalidate();
}

bool ListView::addItem(const char *text)
{
    if(!text || count_>=ItemLimit) { return false; }
    uint32_t length=0;
    while(length<ItemTextLimit && text[length]) {
        uint8_t character=(uint8_t)text[length];
        items_[count_][length]=(character>=0x20u && character<=0x7eu) ? (char)character : '?';
        ++length;
    }
    if(text[length]) { return false; }
    items_[count_][length]=0; ++count_; invalidate(); return true;
}

bool ListView::setSelected(int16_t index)
{
    if(index<-1 || (index>=0 && (uint16_t)index>=count_)) { return false; }
    if(selected_==index) { return true; }
    int16_t previous=selected_; selected_=index;
    invalidateRow(previous); invalidateRow(selected_); ensureSelectedVisible(); return true;
}

void ListView::scrollTo(uint32_t offset)
{
    uint32_t maximum=maximumOffset(); if(offset>maximum) { offset=maximum; }
    if(scroll_offset_==offset) { return; }
    scroll_offset_=offset; invalidate();
}

void ListView::ensureSelectedVisible()
{
    if(selected_<0 || !bounds().height) { return; }
    uint32_t top=(uint32_t)selected_*RowHeight,bottom=top+RowHeight,viewport=bounds().height;
    if(top<scroll_offset_) { scrollTo(top); }
    else if(bottom>scroll_offset_+viewport) { scrollTo(bottom>viewport ? bottom-viewport : 0u); }
}

void ListView::invalidateRow(int16_t index)
{
    if(index<0 || (uint16_t)index>=count_) { return; }
    int64_t y=(int64_t)index*RowHeight-scroll_offset_;
    if(y+RowHeight<=0 || y>=(int64_t)bounds().height) { return; }
    invalidate({1,(int32_t)y+1,bounds().width>ListScrollbarWidth+4u ? bounds().width-ListScrollbarWidth-4u : bounds().width,
        RowHeight-1u});
}

void ListView::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    Rect area=bounds(); const Theme &colors=theme();
    (void)canvas.fillRoundedRect({absoluteX,absoluteY,area.width,area.height},6u,colors.border);
    if(area.width<=2u || area.height<=2u) { return; }
    (void)canvas.fillRoundedRect({absoluteX+1,absoluteY+1,area.width-2u,area.height-2u},5u,colors.window);
    uint32_t visible=area.height/RowHeight+2u;
    uint32_t first=scroll_offset_/RowHeight;
    if(first>count_) { first=count_; }
    uint32_t last=first+visible; if(last>count_) { last=count_; }
    int32_t clip_width=(int32_t)area.width-(maximumOffset() ? (int32_t)ListScrollbarWidth+3 : 2);
    if(clip_width<1) { clip_width=1; }
    for(uint32_t index=first;index<last;++index) {
        int32_t y=absoluteY+1+(int32_t)(index*RowHeight)-(int32_t)scroll_offset_;
        Rect row={absoluteX+1,y,(uint32_t)clip_width,RowHeight};
        bool selected=(int16_t)index==selected_,hovered=(int16_t)index==hovered_;
        if(selected) { (void)canvas.fillRoundedRect(row,4u,isEnabled()?colors.accent:colors.disabled); }
        else if(hovered && isEnabled()) { (void)canvas.fillRoundedRect(row,4u,colors.hover); }
        (void)canvas.drawText({absoluteX+9,y+5},items_[index],selected?0xfff9fbfdu:colors.text,Font::System(14));
    }
    if(maximumOffset()) {
        uint32_t track=trackHeight(),thumb=thumbHeight(),top=thumbTop();
        int32_t x=absoluteX+(int32_t)area.width-(int32_t)ListScrollbarWidth-2;
        int32_t y=absoluteY+2;
        (void)canvas.fillRoundedRect({x,y,ListScrollbarWidth,track},5u,colors.secondary);
        (void)canvas.fillRoundedRect({x,y+(int32_t)top,ListScrollbarWidth,thumb},5u,
            dragging_scrollbar_?colors.accent:colors.muted);
    }
    if(isFocused()) {
        (void)canvas.drawLine({absoluteX+2,absoluteY+2},{absoluteX+(int32_t)area.width-3,absoluteY+2},colors.accent);
        (void)canvas.drawLine({absoluteX+2,absoluteY+(int32_t)area.height-3},
            {absoluteX+(int32_t)area.width-3,absoluteY+(int32_t)area.height-3},colors.accent);
    }
}

bool ListView::pointerEvent(const PointerEvent &event)
{
    uint32_t maximum=maximumOffset(),thumb=thumbHeight(),top=thumbTop(),track=trackHeight();
    Rect area=bounds();
    bool scrollbar=maximum && area.width>=ListScrollbarWidth+8u &&
        event.x>=(int32_t)area.width-(int32_t)ListScrollbarWidth-4;
    if(event.type==PointerType::Scroll && maximum) {
        int64_t next=(int64_t)scroll_offset_-(int64_t)event.wheel*RowHeight*3;
        scrollTo(next<0 ? 0u : (uint64_t)next>maximum ? maximum : (uint32_t)next);
        return true;
    }
    if(event.type==PointerType::Press && event.inside) {
        requestFocus();
        if(scrollbar) {
            int32_t trackY=event.y-2;
            if(trackY<(int32_t)top) { scrollTo(scroll_offset_>area.height?scroll_offset_-area.height:0); }
            else if(trackY>=(int32_t)(top+thumb)) { scrollTo(scroll_offset_+area.height>maximum?maximum:scroll_offset_+area.height); }
            else { dragging_scrollbar_=true; drag_start_y_=event.y; drag_start_offset_=scroll_offset_; invalidate(); }
            return true;
        }
        int64_t row=(int64_t)event.y+scroll_offset_;
        if(row>=0) { int64_t index=row/RowHeight; if(index<count_) { (void)setSelected((int16_t)index); } }
        return true;
    }
    if(event.type==PointerType::Move) {
        if(dragging_scrollbar_) {
            uint32_t travel=track>thumb?track-thumb:0u;
            if(travel) {
                int64_t offset=(int64_t)drag_start_offset_+((int64_t)event.y-drag_start_y_)*maximum/travel;
                scrollTo(offset<0?0u:(uint64_t)offset>maximum?maximum:(uint32_t)offset);
            }
            return true;
        }
        int16_t next=-1;
        int64_t row=(int64_t)event.y+scroll_offset_;
        if(event.inside && !scrollbar && row>=0 && (uint64_t)(row/RowHeight)<count_) { next=(int16_t)(row/RowHeight); }
        if(next!=hovered_) { int16_t old=hovered_; hovered_=next; invalidateRow(old); invalidateRow(next); }
        return true;
    }
    if(event.type==PointerType::Release && dragging_scrollbar_) { dragging_scrollbar_=false; invalidate(); return true; }
    return event.type==PointerType::Release;
}

bool ListView::keyEvent(const KeyEvent &event)
{
    if(!event.pressed || !isEnabled()) { return false; }
    if(!count_) { return event.usage==74u || event.usage==75u || event.usage==77u || event.usage==78u || event.usage==81u || event.usage==82u; }
    int32_t next=selected_<0?0:selected_;
    switch(event.usage) {
        case 82u: --next; break; /* Up */
        case 81u: ++next; break; /* Down */
        case 74u: next=0; break; /* Home */
        case 77u: next=count_-1; break; /* End */
        case 75u: next-=bounds().height/RowHeight; break; /* Page Up */
        case 78u: next+=bounds().height/RowHeight; break; /* Page Down */
        default: return false;
    }
    if(next<0) { next=0; } if(next>=count_) { next=count_-1; }
    return setSelected((int16_t)next);
}

void ListView::onBoundsChanged()
{ uint32_t maximum=maximumOffset(); if(scroll_offset_>maximum) { scroll_offset_=maximum; } }

}
