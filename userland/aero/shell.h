#ifndef SEYRIX_AERO_SHELL_H
#define SEYRIX_AERO_SHELL_H
#include "core.h"

#define AERO_MENU_HEIGHT 24u
#define AERO_DOCK_RESERVED 64u
#define AERO_DOCK_ICON 38u

enum aero_shell_menu { AERO_MENU_NONE=0, AERO_MENU_SYSTEM=1, AERO_MENU_APP=2, AERO_MENU_WINDOW=3 };
enum aero_shell_hit_kind {
    AERO_SHELL_NONE=0, AERO_SHELL_CHROME, AERO_SHELL_BAR, AERO_SHELL_DOCK,
    AERO_SHELL_MENU_ITEM, AERO_SHELL_LAUNCH_ITEM, AERO_SHELL_CANCEL, AERO_SHELL_OUTSIDE
};
struct aero_shell_hit { uint8_t kind, index; };
enum aero_shell_request_kind {
    AERO_SHELL_REQUEST_NONE=0, AERO_SHELL_REQUEST_LAUNCH=1,
    AERO_SHELL_REQUEST_MENU=2, AERO_SHELL_REQUEST_APPEARANCE=3
};
struct aero_shell_request { uint8_t kind, index, menu; bool consumed; };
struct aero_shell {
    bool launcher_open, super_down, mouse_capture, quitting, launch_failed;
    uint8_t menu_open, running[AERO_APP_COUNT];
    int8_t launcher_selected, dock_hover, menu_hover;
};

void aero_shell_init(struct aero_shell *shell);
struct aero_rect aero_shell_dock_rect(const struct aero_state *state);
struct aero_rect aero_shell_menu_rect(const struct aero_state *state,unsigned int menu);
struct aero_rect aero_shell_launcher_rect(const struct aero_state *state);
struct aero_shell_hit aero_shell_hit_test(const struct aero_shell *shell,const struct aero_state *state,int32_t x,int32_t y);
struct aero_shell_request aero_shell_click(struct aero_shell *shell,const struct aero_state *state,int32_t x,int32_t y);
struct aero_shell_request aero_shell_key(struct aero_shell *shell,uint32_t usage,bool pressed);
bool aero_shell_set_hover(struct aero_shell *shell,const struct aero_state *state,int32_t x,int32_t y);
void aero_shell_compose_tile(const struct aero_shell *shell,const struct aero_state *state,
                             int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels);
#endif
