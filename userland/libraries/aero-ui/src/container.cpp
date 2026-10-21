#include "aero/container.hpp"
#include "aero/application.hpp"
#include "aero/window.hpp"

namespace Aero {

Container::Container() : children_{},child_count_(0) {}

Container::~Container()
{
    if(!application_) { return; }
    while(child_count_) {
        Widget *child=children_[--child_count_];
        children_[child_count_]=nullptr;
        if(child) { application_->destroyWidget(child); }
    }
}

bool Container::addChild(Widget *child)
{
    if(!child || !application_ || child_count_>=ChildLimit || child==this ||
       child->application_!=application_ || child->parent_) { return false; }
    unsigned int depth=0;
    for(const Container *parent=this;parent;parent=parent->parent()) {
        if(static_cast<const Widget *>(parent)==child) { return false; }
        ++depth;
    }
    if(depth>=8u) { return false; }
    children_[child_count_++]=child;
    child->attach(application_,window_,this);
    child->setTreeWindow(window_);
    childChanged();
    return true;
}

bool Container::removeChild(Widget *child)
{
    if(!child || !application_) { return false; }
    uint8_t found=child_count_;
    for(uint8_t index=0;index<child_count_;++index) {
        if(children_[index]==child) { found=index; break; }
    }
    if(found==child_count_) { return false; }
    for(uint8_t index=found;index+1u<child_count_;++index) { children_[index]=children_[index+1u]; }
    children_[--child_count_]=nullptr;
    child->attach(application_,window_,nullptr);
    childChanged();
    application_->destroyWidget(child);
    return true;
}

void Container::childChanged()
{
    onBoundsChanged();
    invalidate();
}

Widget *Container::childAt(uint8_t index) const
{ return index<child_count_ ? children_[index] : nullptr; }

void Container::paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    Rect own={absoluteX,absoluteY,bounds().width,bounds().height};
    if(!canvas.pushClip(own)) { return; }
    Point offset=childOffset();
    for(uint8_t index=0;index<child_count_;++index) {
        Widget *child=children_[index];
        if(!child || !child->isVisible()) { continue; }
        Rect childBounds=child->bounds();
        child->paintTree(canvas,absoluteX+offset.x+childBounds.x,absoluteY+offset.y+childBounds.y);
    }
    canvas.popClip();
}

Widget *Container::hitTest(int32_t absoluteX,int32_t absoluteY,Rect clip)
{
    Point position=absolutePosition();
    Rect own={position.x,position.y,bounds().width,bounds().height};
    int64_t clipRight=(int64_t)clip.x+clip.width,clipBottom=(int64_t)clip.y+clip.height;
    int64_t ownRight=(int64_t)own.x+own.width,ownBottom=(int64_t)own.y+own.height;
    if(!isVisible() || absoluteX<clip.x || absoluteY<clip.y || absoluteX>=clipRight ||
       absoluteY>=clipBottom || absoluteX<own.x || absoluteY<own.y ||
       absoluteX>=ownRight || absoluteY>=ownBottom) { return nullptr; }
    Rect effective=own;
    int64_t left=effective.x>clip.x ? effective.x : clip.x;
    int64_t top=effective.y>clip.y ? effective.y : clip.y;
    int64_t right=ownRight<clipRight ? ownRight : clipRight;
    int64_t bottom=ownBottom<clipBottom ? ownBottom : clipBottom;
    effective={ (int32_t)left,(int32_t)top,(uint32_t)(right-left),(uint32_t)(bottom-top) };
    for(uint8_t index=child_count_;index>0;--index) {
        Widget *child=children_[index-1u];
        if(child) {
            Widget *hit=child->hitTest(absoluteX,absoluteY,effective);
            if(hit) { return hit; }
        }
    }
    return this;
}

void Container::setTreeWindow(Window *window)
{
    window_=window;
    for(uint8_t index=0;index<child_count_;++index) {
        Widget *child=children_[index];
        if(!child) { continue; }
        child->attach(application_,window,this);
        child->setTreeWindow(window);
    }
}

}
