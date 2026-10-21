#ifndef SEYRIX_AERO_UI_APPLICATION_HPP
#define SEYRIX_AERO_UI_APPLICATION_HPP
#include <stdint.h>
#include <seyrix/ipc_abi.h>
#include <seyrix/memory.h>
#include "protocol.h"
#include "detail/placement_new.hpp"
#include "theme.hpp"
#include "window.hpp"

namespace Aero {

enum class Error : int {
    None=0, InvalidState=1, NoInheritedChannel=2, RegistrationFailed=3,
    WindowCreationFailed=4, ProtocolError=5, IpcError=6, Disconnected=7,
    AllocationFailed=8
};

class Application {
public:
    explicit Application(uint16_t appId=AERO_APP_UI_DEMO);
    ~Application();
    Application(const Application &)=delete;
    Application &operator=(const Application &)=delete;
    int run();
    Error error() const { return error_; }
    Window *createWindow(const char *title,uint16_t width,uint16_t height);
    const Theme &theme() const { return theme_; }
    bool quit();

    template <typename T,typename... Args>
    T *make(Args&&... args)
    {
        void *storage=allocateWidget(sizeof(T),alignof(T));
        if(!storage) { error_=Error::AllocationFailed; return nullptr; }
        T *object=::new (storage) T(static_cast<Args&&>(args)...);
        if(!trackWidget(object,[](void *value) { static_cast<T *>(value)->~T(); })) {
            object->~T(); seyrix_memory_free(storage); error_=Error::AllocationFailed; return nullptr;
        }
        object->attach(this,window_,nullptr);
        return object;
    }

private:
    struct Allocation { void *object; void (*destroy)(void *); bool active,pending; };
    static constexpr uint8_t AllocationLimit=64;
    static Allocation allocations_[AllocationLimit];
    static uint8_t allocation_count_;
    uint16_t app_id_;
    uint64_t channel_;
    uint32_t window_id_;
    Window *window_;
    Widget *focus_;
    Widget *capture_;
    Widget *hover_;
    Theme theme_;
    Error error_;
    bool registered_,connected_,running_,quit_requested_,focused_,shift_left_,shift_right_;
    uint8_t event_dispatch_depth_;
    bool connect();
    bool receive(struct ipc_message &message);
    bool receivePending(struct ipc_message &message,bool &available);
    bool send(uint32_t type,const void *payload,uint32_t length);
    bool dispatch(const struct ipc_message &message);
    void dispatchPointer(const struct aero_mouse &mouse);
    void dispatchKey(const struct aero_key &key);
    void setFocus(Widget *widget);
    void destroyWidget(Widget *widget);
    void *allocateWidget(uint32_t size,uint32_t alignment);
    bool trackWidget(void *object,void (*destroy)(void *));
    bool pendingDestruction(const Widget *widget) const;
    void clearInteractionTree(Widget *widget);
    void drainPendingDestruction();
    bool requestClose();
    void focusNext();
    void cancelInteraction(Widget *widget);
    void cancelInteractionTree(Widget *widget);
    friend class Widget;
    friend class Container;
    friend class Window;
};

}
#endif
