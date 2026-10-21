#include "aero/widget.hpp"
#include "aero/application.hpp"
#include "aero/container.hpp"
#include "aero/window.hpp"
#include <limits.h>

namespace Aero {

static const Theme fallback_theme={Appearance::Light,0xffe8eef5u,0xeaf8fafcu,0xfffdfefeu,
    0xffedf1f5u,0xff24313du,0xff667787u,0xff287bd1u,0xffb8c4d0u,0x353a8fe8u,0xffd5dce3u};

Widget::Widget() : application_(nullptr),window_(nullptr),parent_(nullptr),x_(0),y_(0),
    width_(0),height_(0),stretch_(0),visible_(true),enabled_(true),focused_(false),focusable_(false) {}

Widget::~Widget() = default;

bool Widget::setBounds(int32_t x,int32_t y,uint32_t width,uint32_t height)
{
    if(x < -4096 || x > 4096 || y < -4096 || y > 4096 ||
       width>AERO_RENDER_WIDTH_MAX || height>AERO_RENDER_HEIGHT_MAX ||
       (int64_t)x+width>4096 || (int64_t)y+height>4096) { return false; }
    if(x_==x && y_==y && width_==width && height_==height) { return true; }
    invalidate();
    x_=x; y_=y; width_=width; height_=height;
    onBoundsChanged();
    invalidate();
    return true;
}

bool Widget::setVisible(bool visible)
{
    if(visible_==visible) { return true; }
    invalidate();
    visible_=visible;
    if(!visible && application_) { application_->cancelInteractionTree(this); }
    invalidate();
    return true;
}

bool Widget::setEnabled(bool enabled)
{
    if(enabled_==enabled) { return true; }
    enabled_=enabled;
    if(!enabled && application_) { application_->cancelInteractionTree(this); }
    invalidate();
    return true;
}

bool Widget::setStretch(uint8_t weight)
{
    if(stretch_==weight) { return true; }
    stretch_=weight;
    if(parent_) { parent_->childChanged(); }
    invalidate();
    return true;
}

Size Widget::preferredSize() const { return {48u,24u}; }
Size Widget::minimumSize() const { return {1u,1u}; }

void Widget::invalidate()
{
    if(!window_ || !width_ || !height_) { return; }
    Point position=absolutePosition();
    window_->invalidate({position.x,position.y,width_,height_});
}

void Widget::invalidate(Rect localRectangle)
{
    if(!window_ || !width_ || !height_ || !localRectangle.width || !localRectangle.height) { return; }
    int64_t left=localRectangle.x<0 ? 0 : localRectangle.x;
    int64_t top=localRectangle.y<0 ? 0 : localRectangle.y;
    int64_t right=(int64_t)localRectangle.x+localRectangle.width;
    int64_t bottom=(int64_t)localRectangle.y+localRectangle.height;
    if(right>width_) { right=width_; }
    if(bottom>height_) { bottom=height_; }
    if(left>=right || top>=bottom) { return; }
    Point position=absolutePosition();
    int64_t absoluteX=(int64_t)position.x+left,absoluteY=(int64_t)position.y+top;
    if(absoluteX<INT32_MIN || absoluteX>INT32_MAX || absoluteY<INT32_MIN || absoluteY>INT32_MAX) { return; }
    window_->invalidate({(int32_t)absoluteX,(int32_t)absoluteY,(uint32_t)(right-left),(uint32_t)(bottom-top)});
}

void Widget::requestFocus()
{
    if(application_ && focusable_ && enabled_ && visible_) { application_->setFocus(this); }
}

const Theme &Widget::theme() const
{ return application_ ? application_->theme() : fallback_theme; }

void Widget::paint(Canvas &,int32_t,int32_t) {}
bool Widget::pointerEvent(const PointerEvent &) { return false; }
bool Widget::keyEvent(const KeyEvent &) { return false; }
void Widget::onBoundsChanged() {}

void Widget::paintTree(Canvas &canvas,int32_t absoluteX,int32_t absoluteY)
{
    if(visible_ && width_ && height_) { paint(canvas,absoluteX,absoluteY); }
}

bool Widget::contains(int32_t absoluteX,int32_t absoluteY) const
{
    Point position=absolutePosition();
    int64_t dx=(int64_t)absoluteX-position.x,dy=(int64_t)absoluteY-position.y;
    return visible_ && dx>=0 && dy>=0 && (uint64_t)dx<width_ && (uint64_t)dy<height_;
}

Point Widget::absolutePosition() const
{
    int64_t x=x_,y=y_;
    for(const Container *parent=parent_;parent;parent=parent->parent()) {
        Rect bounds=parent->bounds(); Point offset=parent->childOffset();
        x+=(int64_t)bounds.x+offset.x; y+=(int64_t)bounds.y+offset.y;
    }
    if(x<INT32_MIN) { x=INT32_MIN; } if(x>INT32_MAX) { x=INT32_MAX; }
    if(y<INT32_MIN) { y=INT32_MIN; } if(y>INT32_MAX) { y=INT32_MAX; }
    return {(int32_t)x,(int32_t)y};
}

Widget *Widget::hitTest(int32_t absoluteX,int32_t absoluteY,Rect clip)
{
    Point position=absolutePosition();
    int64_t right=(int64_t)position.x+width_,bottom=(int64_t)position.y+height_;
    if(!visible_ || absoluteX<clip.x || absoluteY<clip.y ||
       (int64_t)absoluteX>=(int64_t)clip.x+clip.width ||
       (int64_t)absoluteY>=(int64_t)clip.y+clip.height ||
       absoluteX<position.x || absoluteY<position.y || absoluteX>=right || absoluteY>=bottom) {
        return nullptr;
    }
    return this;
}

void Widget::attach(Application *application,Window *window,Container *parent)
{
    application_=application; window_=window; parent_=parent;
}

void Widget::setTreeWindow(Window *window) { window_=window; }

}
