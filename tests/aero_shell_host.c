#include "../userland/aero/core.c"
#include "../userland/aero/shell.c"
#include <stddef.h>

void *memcpy(void *out,const void *in,size_t size)
{
    uint8_t *destination=out; const uint8_t *source=in;
    for(size_t i=0;i<size;++i) { destination[i]=source[i]; }
    return out;
}
void *memset(void *out,int value,size_t size)
{
    uint8_t *destination=out;
    for(size_t i=0;i<size;++i) { destination[i]=(uint8_t)value; }
    return out;
}
#define CHECK(condition) do { if(!(condition)) { return __LINE__; } } while(0)
static struct aero_state desktop;
static struct aero_shell shell;
static uint32_t tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT+2];

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_shell_host_input_run(void)
{
    CHECK(aero_state_init(&desktop,1280,800));
    CHECK(aero_set_work_area(&desktop,AERO_MENU_HEIGHT,AERO_DOCK_RESERVED));
    aero_shell_init(&shell);
    struct aero_rect dock=aero_shell_dock_rect(&desktop);
    CHECK(dock.x==563 && dock.y==742 && dock.width==154 && dock.height==52);
    CHECK(aero_shell_hit_test(&shell,&desktop,590,760).kind==AERO_SHELL_DOCK);
    CHECK(aero_shell_hit_test(&shell,&desktop,590,760).index==0);
    CHECK(aero_shell_hit_test(&shell,&desktop,638,760).index==1);
    CHECK(aero_shell_hit_test(&shell,&desktop,686,760).index==2);
    CHECK(aero_shell_hit_test(&shell,&desktop,640,400).kind==AERO_SHELL_NONE);
    struct aero_shell_request request=aero_shell_click(&shell,&desktop,638,760);
    CHECK(request.consumed && request.kind==AERO_SHELL_REQUEST_LAUNCH && request.index==0);
    request=aero_shell_click(&shell,&desktop,590,760);
    CHECK(request.consumed && shell.launcher_open);
    CHECK(aero_shell_hit_test(&shell,&desktop,520,366).kind==AERO_SHELL_LAUNCH_ITEM);
    CHECK(aero_shell_hit_test(&shell,&desktop,640,700).kind==AERO_SHELL_OUTSIDE);
    request=aero_shell_key(&shell,81,true);
    CHECK(request.consumed && shell.launcher_selected==1);
    request=aero_shell_key(&shell,40,true);
    CHECK(request.consumed && request.kind==AERO_SHELL_REQUEST_LAUNCH && request.index==1);
    request=aero_shell_key(&shell,AERO_KEY_ESCAPE,true);
    CHECK(request.consumed && !shell.launcher_open);
    request=aero_shell_key(&shell,227,true);
    CHECK(request.consumed && shell.super_down);
    request=aero_shell_key(&shell,15,true);
    CHECK(request.consumed && shell.launcher_open);
    (void)aero_shell_key(&shell,227,false);
    CHECK(!shell.super_down);
    request=aero_shell_click(&shell,&desktop,400,500);
    CHECK(request.consumed && !shell.launcher_open);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_shell_host_menu_run(void)
{
    CHECK(aero_state_init(&desktop,1280,800));
    aero_shell_init(&shell);
    struct aero_shell_request request=aero_shell_click(&shell,&desktop,20,10);
    CHECK(request.consumed && shell.menu_open==AERO_MENU_SYSTEM);
    CHECK(aero_shell_hit_test(&shell,&desktop,20,40).kind==AERO_SHELL_MENU_ITEM);
    request=aero_shell_click(&shell,&desktop,20,40);
    CHECK(request.kind==AERO_SHELL_REQUEST_MENU && request.menu==AERO_MENU_SYSTEM && request.index==0);
    CHECK(shell.menu_open==AERO_MENU_NONE);
    request=aero_shell_click(&shell,&desktop,220,10);
    CHECK(shell.menu_open==AERO_MENU_APP);
    request=aero_shell_click(&shell,&desktop,220,90);
    CHECK(request.kind==AERO_SHELL_REQUEST_MENU && request.menu==AERO_MENU_APP && request.index==2);
    (void)aero_shell_click(&shell,&desktop,300,10);
    CHECK(shell.menu_open==AERO_MENU_WINDOW);
    request=aero_shell_key(&shell,AERO_KEY_ESCAPE,true);
    CHECK(request.consumed && shell.menu_open==AERO_MENU_NONE);
    (void)aero_shell_click(&shell,&desktop,20,10);
    request=aero_shell_click(&shell,&desktop,600,300);
    CHECK(request.consumed && shell.menu_open==AERO_MENU_NONE);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_shell_host_window_run(void)
{
    CHECK(aero_state_init(&desktop,1280,800));
    CHECK(aero_set_work_area(&desktop,AERO_MENU_HEIGHT,AERO_DOCK_RESERVED));
    aero_shell_init(&shell);
    CHECK(aero_create_window(&desktop,0,1,320,180));
    CHECK(aero_create_window(&desktop,1,2,320,180));
    CHECK(aero_focus_window(&desktop,0));
    CHECK(aero_minimize_window(&desktop,0));
    CHECK(desktop.focused==1);
    shell.running[0]=shell.running[1]=1;
    CHECK(aero_restore_window(&desktop,0));
    CHECK(desktop.focused==0 && !desktop.windows[0].minimized);
    CHECK(aero_toggle_fullscreen(&desktop,0));
    struct aero_rect bounds;
    CHECK(aero_window_bounds(&desktop,0,&bounds));
    CHECK(bounds.y==AERO_MENU_HEIGHT && bounds.height==800-AERO_MENU_HEIGHT-AERO_DOCK_RESERVED);
    CHECK(aero_hit_test(&desktop,600,760)==-1);
    CHECK(aero_shell_hit_test(&shell,&desktop,638,760).kind==AERO_SHELL_DOCK);
    CHECK(aero_pointer_press(&desktop,600,32)==AERO_ACTION_NONE);
    CHECK(aero_toggle_fullscreen(&desktop,0));
    CHECK(desktop.windows[0].x==40 && desktop.windows[0].y==40);
    for(uint32_t i=0;i<100;++i) {
        aero_remove_window(&desktop,0);
        shell.running[0]=0;
        CHECK(!desktop.windows[0].created && !shell.running[0]);
        CHECK(aero_create_window(&desktop,0,i+3,64,40));
        shell.running[0]=1;
        CHECK(desktop.windows[0].id==i+3 && shell.running[0]);
    }
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_shell_host_render_run(void)
{
    CHECK(aero_state_init(&desktop,1280,800));
    aero_shell_init(&shell);
    shell.running[0]=1;
    tile[0]=0xdeadbeefu; tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT+1]=0xdeadbeefu;
    aero_compose_tile(&desktop,512,704,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    aero_shell_compose_tile(&shell,&desktop,512,704,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    CHECK(tile[0]==0xdeadbeefu && tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT+1]==0xdeadbeefu);
    CHECK(tile[1+38*AERO_TILE_WIDTH+52]==SHELL_EDGE);
    aero_compose_tile(&desktop,512,768,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    aero_shell_compose_tile(&shell,&desktop,512,768,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    CHECK(tile[1+21*AERO_TILE_WIDTH+124]==SHELL_TEXT);
    shell.menu_open=AERO_MENU_SYSTEM;
    aero_compose_tile(&desktop,0,0,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    aero_shell_compose_tile(&shell,&desktop,0,0,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    CHECK(tile[1]==SHELL_BAR || tile[1]==SHELL_HOVER);
    CHECK(tile[1+24*AERO_TILE_WIDTH+2]==SHELL_EDGE);
    shell.menu_open=0; shell.launcher_open=true;
    aero_compose_tile(&desktop,384,256,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    aero_shell_compose_tile(&shell,&desktop,384,256,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    CHECK(tile[1+49*AERO_TILE_WIDTH+76]==SHELL_EDGE);
    CHECK(tile[0]==0xdeadbeefu && tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT+1]==0xdeadbeefu);
    return 0;
}
