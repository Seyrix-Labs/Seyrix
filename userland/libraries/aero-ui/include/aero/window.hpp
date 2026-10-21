#ifndef SEYRIX_AERO_UI_WINDOW_HPP
#define SEYRIX_AERO_UI_WINDOW_HPP
#include "container.hpp"

namespace Aero {

class Application;

class Window : public Container {
public:
    Window(Application &application,const char *title,uint16_t width,uint16_t height);
    ~Window() override;
    bool show();
    bool setTitle(const char *title);
    const char *title() const { return title_; }
    uint16_t width() const { return width_; }
    uint16_t height() const { return height_; }
    uint32_t id() const { return window_id_; }
    bool isShown() const { return shown_; }
    bool hasPixelBuffer() const { return pixels_!=nullptr; }
    void requestRedraw();
private:
    Application *application_;
    char title_[64];
    uint32_t window_id_,frame_generation_;
    uint16_t width_,height_;
    uint32_t *pixels_;
    bool shown_,created_,dirty_,first_pixel_reported_;
    Rect dirty_rect_;
    bool createOnServer();
    bool resize(uint16_t width,uint16_t height,const void *request);
    Widget *findWidgetAt(int32_t x,int32_t y);
    bool sendTitle();
    bool flushRedraw();
    void invalidate(Rect rectangle);
    void paint(Canvas &canvas,int32_t absoluteX,int32_t absoluteY) override;
    friend class Application;
    friend class Widget;
};

}
#endif
