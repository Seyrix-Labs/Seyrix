#include "../userland/aero/appearance.c"
#include "../userland/aero/render.c"
#include "../userland/aero/icons.c"
#include "../userland/aero/core.c"
#include "../userland/aero/shell.c"
#include "../userland/aero/render.h"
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
    CHECK(dock.x==539 && dock.y==742 && dock.width==202 && dock.height==52);
    CHECK(aero_shell_hit_test(&shell,&desktop,568,760).kind==AERO_SHELL_DOCK);
    CHECK(aero_shell_hit_test(&shell,&desktop,568,760).index==0);
    CHECK(aero_shell_hit_test(&shell,&desktop,616,760).index==1);
    CHECK(aero_shell_hit_test(&shell,&desktop,664,760).index==2);
    CHECK(aero_shell_hit_test(&shell,&desktop,712,760).index==3);
    CHECK(aero_shell_hit_test(&shell,&desktop,640,400).kind==AERO_SHELL_NONE);
    struct aero_shell_request request=aero_shell_click(&shell,&desktop,616,760);
    CHECK(request.consumed && request.kind==AERO_SHELL_REQUEST_LAUNCH && request.index==0);
    request=aero_shell_click(&shell,&desktop,568,760);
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
    (void)aero_shell_click(&shell,&desktop,20,10);
    request=aero_shell_click(&shell,&desktop,30,110);
    CHECK(request.consumed && request.kind==AERO_SHELL_REQUEST_APPEARANCE);
    CHECK(shell.menu_open==AERO_MENU_NONE);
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
    CHECK(aero_shell_hit_test(&shell,&desktop,616,760).kind==AERO_SHELL_DOCK);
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
    CHECK(tile[1+38*AERO_TILE_WIDTH+52]!=aero_palette_for(AERO_APPEARANCE_LIGHT)->desktop);
    aero_compose_tile(&desktop,512,768,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    aero_shell_compose_tile(&shell,&desktop,512,768,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    CHECK(tile[1+21*AERO_TILE_WIDTH+124]!=aero_palette_for(AERO_APPEARANCE_LIGHT)->desktop);
    shell.menu_open=AERO_MENU_SYSTEM;
    aero_compose_tile(&desktop,0,0,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    aero_shell_compose_tile(&shell,&desktop,0,0,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    CHECK(tile[1]==aero_blend_pixel(aero_palette_for(AERO_APPEARANCE_LIGHT)->desktop,
                                    aero_palette_for(AERO_APPEARANCE_LIGHT)->menu));
    CHECK(tile[1+24*AERO_TILE_WIDTH+2]!=aero_palette_for(AERO_APPEARANCE_LIGHT)->desktop);
    shell.menu_open=0; shell.launcher_open=true;
    aero_compose_tile(&desktop,384,256,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    aero_shell_compose_tile(&shell,&desktop,384,256,AERO_TILE_WIDTH,AERO_TILE_HEIGHT,tile+1);
    CHECK(tile[1+49*AERO_TILE_WIDTH+76]!=aero_palette_for(AERO_APPEARANCE_LIGHT)->desktop);
    CHECK(tile[0]==0xdeadbeefu && tile[AERO_TILE_WIDTH*AERO_TILE_HEIGHT+1]==0xdeadbeefu);
    return 0;
}

#if defined(_WIN32)
__declspec(dllexport)
#endif
int aero_shell_host_renderer_run(void)
{
    uint32_t pixels[32u*32u];
    struct aero_canvas canvas;
    for(unsigned int i=0;i<32u*32u;++i) { pixels[i]=0xff102030u; }
    CHECK(aero_blend_pixel(0xff000000u,0x80ffffffu)==0x00808080u);
    CHECK(aero_canvas_init(&canvas,pixels,32,32,32,0,0));
    CHECK(aero_canvas_push_clip(&canvas,2,2,16,16,6,true));
    aero_fill_rect(&canvas,0,0,32,32,0xffff0000u);
    aero_canvas_pop_clip(&canvas);
    CHECK(pixels[2u*32u+2u]==0xff102030u);
    CHECK(pixels[9u*32u+9u]==0x00ff0000u);

    for(unsigned int i=0;i<32u*32u;++i) { pixels[i]=0xfff0f2f5u; }
    aero_draw_shadow(&canvas,10,10,10,10,3,0xff000000u);
    CHECK(pixels[3u*32u+3u]==0xfff0f2f5u);
    CHECK(pixels[10u*32u+7u]!=0xfff0f2f5u);

    for(unsigned int i=0;i<32u*32u;++i) { pixels[i]=0xff000000u; }
    CHECK(aero_canvas_init(&canvas,pixels,32,32,32,0,0));
    (void)aero_draw_text(&canvas,2,4,"A",0xffffffffu,1);
    unsigned int antialiased=0;
    for(unsigned int i=0;i<32u*32u;++i) {
        uint32_t pixel=pixels[i]&255u;
        if(pixel && pixel<255u) { ++antialiased; }
    }
    CHECK(antialiased>0);

    uint32_t replacement[32u*32u],missing[32u*32u];
    for(unsigned int i=0;i<32u*32u;++i) { replacement[i]=missing[i]=0xff000000u; }
    CHECK(aero_canvas_init(&canvas,replacement,32,32,32,0,0));
    (void)aero_draw_text(&canvas,2,4,"\xef\xbf\xbd",0xffffffffu,1);
    CHECK(aero_canvas_init(&canvas,missing,32,32,32,0,0));
    (void)aero_draw_text(&canvas,2,4,"\xe2\x98\x83",0xffffffffu,1);
    for(unsigned int i=0;i<32u*32u;++i) { CHECK(replacement[i]==missing[i]); }

    const struct aero_icon *icon=aero_icon_get(AERO_ICON_APP_ONE);
    CHECK(icon && icon->width==24 && icon->height==24 && (icon->argb[0]>>24)==0);
    for(unsigned int i=0;i<32u*32u;++i) { pixels[i]=0xff112233u; }
    CHECK(aero_canvas_init(&canvas,pixels,32,32,32,0,0));
    aero_draw_icon(&canvas,icon,4,4,24,24);
    CHECK(pixels[4u*32u+4u]==0xff112233u);
    CHECK(pixels[16u*32u+16u]!=0xff112233u);

    CHECK(aero_state_init(&desktop,1280,800));
    CHECK(aero_create_window(&desktop,0,1,200,100));
    struct aero_rect bounds,damage;
    CHECK(aero_window_bounds(&desktop,0,&bounds));
    CHECK(aero_window_damage_bounds(&desktop,0,&damage));
    uint32_t extent=aero_metrics_for(desktop.ui_scale)->shadow_extent;
    CHECK(damage.x==bounds.x-(int32_t)extent && damage.y==bounds.y-(int32_t)extent);
    CHECK(damage.width==bounds.width+2u*extent && damage.height==bounds.height+2u*extent);
    CHECK(aero_hit_test(&desktop,bounds.x,bounds.y)==-1);
    CHECK(aero_hit_test(&desktop,bounds.x+(int32_t)extent,bounds.y+(int32_t)extent)==0);
    CHECK(aero_scale_for_display(1919)==1 && aero_scale_for_display(1920)==2);
    CHECK(aero_metrics_for(2)->menu_height==2u*aero_metrics_for(1)->menu_height);
    CHECK(aero_set_appearance(&desktop,AERO_APPEARANCE_DARK));
    CHECK(aero_palette_for(desktop.appearance)->window!=aero_palette_for(AERO_APPEARANCE_LIGHT)->window);
    CHECK(!aero_set_appearance(&desktop,2));
    for(unsigned int i=0;i<1000;++i) {
        CHECK(aero_set_appearance(&desktop,(uint8_t)(i&1u)));
        CHECK(aero_palette_for(desktop.appearance)!=0);
    }

    CHECK(aero_state_init(&desktop,1280,800));
    CHECK(aero_create_window(&desktop,0,1,100,100));
    CHECK(aero_create_window(&desktop,1,2,100,100));
    desktop.windows[1].x=80; desktop.windows[1].y=60;
    for(unsigned int i=0;i<10000;++i) {
        desktop.windows[0].pixels[i]=0x00ff0000u;
        desktop.windows[1].pixels[i]=0x000000ffu;
    }
    /* Composition now honors the compositor's initial-frame visibility gate. */
    desktop.windows[0].ready=true;desktop.windows[1].ready=true;
    CHECK(aero_focus_window(&desktop,1));
    aero_compose_tile(&desktop,64,48,32,32,pixels);
    uint32_t clipped_corner=pixels[12u*32u+16u];
    CHECK(((clipped_corner>>16)&255u)>(clipped_corner&255u));
    return 0;
}
