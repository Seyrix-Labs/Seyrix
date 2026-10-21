#include "aero/layout.hpp"

namespace Aero {

static uint32_t boundedAdd(uint32_t left,uint32_t right,uint32_t maximum)
{
    uint64_t sum=(uint64_t)left+right;
    return sum>maximum ? maximum : (uint32_t)sum;
}

Layout::Layout(Direction direction,uint16_t padding,uint16_t spacing)
    : direction_(direction),padding_(padding>64u ? 64u : padding),spacing_(spacing>64u ? 64u : spacing),
      minimum_width_(0),minimum_height_(0),minimum_main_{}
{}

bool Layout::setDirection(Direction direction)
{
    if(direction!=Direction::Vertical && direction!=Direction::Horizontal) { return false; }
    if(direction_!=direction) { direction_=direction; arrange(); invalidate(); }
    return true;
}

bool Layout::setPadding(uint16_t padding)
{
    if(padding>64u) { return false; }
    padding_=padding; arrange(); invalidate(); return true;
}

bool Layout::setSpacing(uint16_t spacing)
{
    if(spacing>64u) { return false; }
    spacing_=spacing; arrange(); invalidate(); return true;
}

bool Layout::setMinimumSize(uint16_t width,uint16_t height)
{
    if(width>640u || height>360u) { return false; }
    minimum_width_=width; minimum_height_=height; arrange(); invalidate(); return true;
}

bool Layout::add(Widget *child,uint16_t minimumMain)
{
    if(minimumMain>640u || !Container::addChild(child)) { return false; }
    minimum_main_[childCount()-1u]=minimumMain;
    arrange();
    return true;
}

Size Layout::preferredSize() const
{
    uint32_t main=padding_*2u,cross=0;
    uint8_t count=childCount();
    for(uint8_t i=0;i<count;++i) {
        const Widget *child=childAt(i); if(!child) { continue; }
        Size size=child->preferredSize();
        uint32_t preferred=direction_==Direction::Vertical ? size.height : size.width;
        if(minimum_main_[i]>preferred) { preferred=minimum_main_[i]; }
        uint32_t crossSize=direction_==Direction::Vertical ? size.width : size.height;
        main=boundedAdd(main,preferred,640u);
        if(crossSize>cross) { cross=crossSize; }
    }
    if(count>1u) { main=boundedAdd(main,(count-1u)*(uint32_t)spacing_,640u); }
    cross=boundedAdd(cross,padding_*2u,640u);
    Size result=direction_==Direction::Vertical ? Size{cross,main} : Size{main,cross};
    if(result.width<minimum_width_) { result.width=minimum_width_; }
    if(result.height<minimum_height_) { result.height=minimum_height_; }
    return result;
}

Size Layout::minimumSize() const
{
    uint32_t main=padding_*2u,cross=0;
    uint8_t count=childCount();
    for(uint8_t i=0;i<count;++i) {
        const Widget *child=childAt(i); if(!child) { continue; }
        Size size=child->minimumSize();
        uint32_t minimum=direction_==Direction::Vertical ? size.height : size.width;
        if(minimum_main_[i]>minimum) { minimum=minimum_main_[i]; }
        uint32_t crossSize=direction_==Direction::Vertical ? size.width : size.height;
        main=boundedAdd(main,minimum,640u);
        if(crossSize>cross) { cross=crossSize; }
    }
    if(count>1u) { main=boundedAdd(main,(count-1u)*(uint32_t)spacing_,640u); }
    cross=boundedAdd(cross,padding_*2u,640u);
    Size result=direction_==Direction::Vertical ? Size{cross,main} : Size{main,cross};
    if(result.width<minimum_width_) { result.width=minimum_width_; }
    if(result.height<minimum_height_) { result.height=minimum_height_; }
    return result;
}

void Layout::arrange()
{
    Rect own=bounds();
    uint8_t count=childCount();
    if(!count) { return; }
    uint32_t mainExtent=direction_==Direction::Vertical ? own.height : own.width;
    uint32_t crossExtent=direction_==Direction::Vertical ? own.width : own.height;
    uint32_t padding=padding_;
    if(padding*2u>mainExtent) { padding=mainExtent/2u; }
    uint32_t crossPadding=padding_;
    if(crossPadding*2u>crossExtent) { crossPadding=crossExtent/2u; }
    uint32_t innerExtent=mainExtent-padding*2u;
    uint32_t effectiveSpacing=spacing_;
    if(count>1u && (uint64_t)(count-1u)*effectiveSpacing>innerExtent) {
        effectiveSpacing=innerExtent/(count-1u);
    }
    uint32_t gaps=count>1u ? (count-1u)*effectiveSpacing : 0u;
    uint32_t available=innerExtent-gaps;
    uint32_t crossAvailable=crossExtent-crossPadding*2u;
    uint32_t sizes[ChildLimit]={0},minimums[ChildLimit]={0},preferreds[ChildLimit]={0};
    uint32_t stretchTotal=0,prefTotal=0,minTotal=0;
    for(uint8_t i=0;i<count;++i) {
        Widget *child=childAt(i);
        if(!child) { continue; }
        Size preferred=child->preferredSize(),minimum=child->minimumSize();
        uint32_t pref=direction_==Direction::Vertical ? preferred.height : preferred.width;
        uint32_t min=direction_==Direction::Vertical ? minimum.height : minimum.width;
        if(minimum_main_[i]>min) { min=minimum_main_[i]; }
        if(pref<min) { pref=min; }
        uint32_t limit=direction_==Direction::Vertical ? 360u : 640u;
        if(pref>limit) { pref=limit; }
        if(min>pref) { min=pref; }
        preferreds[i]=pref; minimums[i]=min; sizes[i]=pref;
        prefTotal+=pref; minTotal+=min; stretchTotal+=child->stretch();
    }
    if(prefTotal<available && stretchTotal) {
        uint32_t extra=available-prefTotal,distributed=0;
        for(uint8_t i=0;i<count;++i) {
            Widget *child=childAt(i); if(!child || !child->stretch()) { continue; }
            uint32_t share=(uint32_t)((uint64_t)extra*child->stretch()/stretchTotal);
            sizes[i]+=share; distributed+=share;
        }
        for(uint8_t i=0;distributed<extra && i<count;++i) {
            Widget *child=childAt(i); if(child && child->stretch()) { ++sizes[i]; ++distributed; }
        }
    } else if(prefTotal>available) {
        uint32_t deficit=prefTotal-available;
        uint32_t flexible=prefTotal-minTotal;
        if(deficit<=flexible && flexible) {
            uint32_t reduced=0;
            for(uint8_t i=0;i<count;++i) {
                uint32_t capacity=preferreds[i]-minimums[i];
                uint32_t amount=(uint32_t)((uint64_t)deficit*capacity/flexible);
                sizes[i]-=amount; reduced+=amount;
            }
            for(uint8_t i=0;reduced<deficit && i<count;++i) {
                if(sizes[i]>minimums[i]) { --sizes[i]; ++reduced; }
            }
        } else {
            uint32_t used=0;
            for(uint8_t i=0;i<count;++i) {
                sizes[i]=minTotal ? (uint32_t)((uint64_t)available*minimums[i]/minTotal) : available/count;
                used+=sizes[i];
            }
            for(uint8_t i=0;used<available && i<count;++i) { ++sizes[i]; ++used; }
        }
    }
    uint32_t cursor=padding;
    for(uint8_t i=0;i<count;++i) {
        Widget *child=childAt(i); if(!child) { continue; }
        uint32_t main=sizes[i];
        if(direction_==Direction::Vertical) {
            (void)child->setBounds((int32_t)crossPadding,(int32_t)cursor,crossAvailable,main);
        } else {
            (void)child->setBounds((int32_t)cursor,(int32_t)crossPadding,main,crossAvailable);
        }
        cursor+=main;
        if(i+1u<count) { cursor+=effectiveSpacing; }
    }
}

void Layout::onBoundsChanged() { arrange(); }

}
