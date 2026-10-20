#include "shell.h"
#include <stddef.h>

#define SHELL_BAR 0x00242d3cu
#define SHELL_TEXT 0x00f0f2f4u
#define SHELL_MUTED 0x00aebcc9u
#define SHELL_HOVER 0x0042607au
#define SHELL_PANEL 0x00313d4du
#define SHELL_EDGE 0x006c8297u

static bool contains(struct aero_rect r,int32_t x,int32_t y)
{
    int64_t dx=(int64_t)x-r.x,dy=(int64_t)y-r.y;
    return dx>=0 && dy>=0 && (uint64_t)dx<r.width && (uint64_t)dy<r.height;
}

void aero_shell_init(struct aero_shell *shell)
{
    if(!shell) { return; }
    *shell=(struct aero_shell){.launcher_selected=0,.dock_hover=-1,.menu_hover=-1};
}

struct aero_rect aero_shell_dock_rect(const struct aero_state *state)
{
    uint32_t width=3u*AERO_DOCK_ICON+4u*10u;
    if(width>state->display_width) { width=state->display_width; }
    uint32_t height=52u;
    if(height>state->display_height) { height=state->display_height; }
    return (struct aero_rect){(int32_t)((state->display_width-width)/2u),
        (int32_t)(state->display_height-height-((state->display_height>height+6u) ? 6u : 0u)),width,height};
}

static struct aero_rect dock_icon(const struct aero_state *state,unsigned int index)
{
    struct aero_rect dock=aero_shell_dock_rect(state);
    return (struct aero_rect){dock.x+10+(int32_t)(index*(AERO_DOCK_ICON+10u)),dock.y+5,
        AERO_DOCK_ICON,AERO_DOCK_ICON};
}

struct aero_rect aero_shell_menu_rect(const struct aero_state *state,unsigned int menu)
{
    int32_t x=menu==AERO_MENU_SYSTEM ? 2 : menu==AERO_MENU_APP ? 202 : 268;
    uint32_t width=182;
    if((uint32_t)x>=state->display_width) { x=0; }
    if((uint64_t)x+width>state->display_width) { width=state->display_width-(uint32_t)x; }
    uint32_t height=(menu==AERO_MENU_SYSTEM ? 3u : 3u)*24u+6u;
    if(height>state->display_height-AERO_MENU_HEIGHT) { height=state->display_height-AERO_MENU_HEIGHT; }
    return (struct aero_rect){x,AERO_MENU_HEIGHT,width,height};
}

struct aero_rect aero_shell_launcher_rect(const struct aero_state *state)
{
    uint32_t width=360,height=190;
    if(width>state->display_width-16u) { width=state->display_width>16u ? state->display_width-16u : state->display_width; }
    if(height>state->display_height-16u) { height=state->display_height>16u ? state->display_height-16u : state->display_height; }
    return (struct aero_rect){(int32_t)((state->display_width-width)/2u),
        (int32_t)((state->display_height-height)/2u),width,height};
}

struct aero_shell_hit aero_shell_hit_test(const struct aero_shell *shell,const struct aero_state *state,int32_t x,int32_t y)
{
    if(!shell || !state) { return (struct aero_shell_hit){AERO_SHELL_NONE,0}; }
    if(shell->launcher_open) {
        struct aero_rect box=aero_shell_launcher_rect(state);
        if(!contains(box,x,y)) { return (struct aero_shell_hit){AERO_SHELL_OUTSIDE,0}; }
        if(x>=box.x+(int32_t)box.width-30 && y<box.y+30) { return (struct aero_shell_hit){AERO_SHELL_CANCEL,0}; }
        for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
            struct aero_rect row={box.x+16,box.y+47+(int32_t)i*43,box.width>32u ? box.width-32u : 0u,36};
            if(contains(row,x,y)) { return (struct aero_shell_hit){AERO_SHELL_LAUNCH_ITEM,(uint8_t)i}; }
        }
        return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
    }
    if(shell->menu_open) {
        struct aero_rect popup=aero_shell_menu_rect(state,shell->menu_open);
        if(contains(popup,x,y)) {
            uint32_t index=(uint32_t)(y-popup.y-3)/24u;
            if(y>=popup.y+3 && index<3u) { return (struct aero_shell_hit){AERO_SHELL_MENU_ITEM,(uint8_t)index}; }
            return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
        }
    }
    if(y>=0 && y<(int32_t)AERO_MENU_HEIGHT) {
        if(x>=0 && x<84) { return (struct aero_shell_hit){AERO_SHELL_BAR,AERO_MENU_SYSTEM}; }
        if(x>=202 && x<266) { return (struct aero_shell_hit){AERO_SHELL_BAR,AERO_MENU_APP}; }
        if(x>=268 && x<356) { return (struct aero_shell_hit){AERO_SHELL_BAR,AERO_MENU_WINDOW}; }
        return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
    }
    if(shell->menu_open) { return (struct aero_shell_hit){AERO_SHELL_OUTSIDE,0}; }
    struct aero_rect dock=aero_shell_dock_rect(state);
    if(contains(dock,x,y)) {
        for(unsigned int i=0;i<3;++i) {
            if(contains(dock_icon(state,i),x,y)) { return (struct aero_shell_hit){AERO_SHELL_DOCK,(uint8_t)i}; }
        }
        return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
    }
    return (struct aero_shell_hit){AERO_SHELL_NONE,0};
}

struct aero_shell_request aero_shell_click(struct aero_shell *shell,const struct aero_state *state,int32_t x,int32_t y)
{
    struct aero_shell_hit hit=aero_shell_hit_test(shell,state,x,y);
    struct aero_shell_request request={.consumed=hit.kind!=AERO_SHELL_NONE};
    if(hit.kind==AERO_SHELL_BAR) {
        shell->menu_open=shell->menu_open==hit.index ? AERO_MENU_NONE : hit.index;
        shell->menu_hover=-1;
    } else if(hit.kind==AERO_SHELL_DOCK) {
        if(hit.index==0) {
            shell->menu_open=AERO_MENU_NONE; shell->launcher_open=true;
            shell->launcher_selected=0; shell->launch_failed=false;
        } else { request.kind=AERO_SHELL_REQUEST_LAUNCH; request.index=hit.index-1u; }
    } else if(hit.kind==AERO_SHELL_MENU_ITEM) {
        request.kind=AERO_SHELL_REQUEST_MENU;
        request.menu=shell->menu_open; request.index=hit.index;
        shell->menu_open=AERO_MENU_NONE; shell->menu_hover=-1;
    } else if(hit.kind==AERO_SHELL_LAUNCH_ITEM) {
        shell->launcher_selected=(int8_t)hit.index;
        request.kind=AERO_SHELL_REQUEST_LAUNCH; request.index=hit.index;
    } else if(hit.kind==AERO_SHELL_CANCEL || hit.kind==AERO_SHELL_OUTSIDE) {
        shell->menu_open=AERO_MENU_NONE; shell->launcher_open=false; shell->launch_failed=false;
    }
    return request;
}

struct aero_shell_request aero_shell_key(struct aero_shell *shell,uint32_t usage,bool pressed)
{
    struct aero_shell_request request={0};
    if(usage==227u || usage==231u) {
        shell->super_down=pressed; request.consumed=true; return request;
    }
    if(!pressed) { return request; }
    if(shell->super_down && usage==15u) {
        shell->launcher_open=true; shell->menu_open=AERO_MENU_NONE;
        shell->launcher_selected=0; shell->launch_failed=false;
        request.consumed=true; return request;
    }
    if(shell->super_down) { request.consumed=true; return request; }
    if(usage==AERO_KEY_ESCAPE && (shell->launcher_open || shell->menu_open)) {
        shell->launcher_open=false; shell->menu_open=AERO_MENU_NONE;
        shell->launch_failed=false; request.consumed=true; return request;
    }
    if(shell->launcher_open) {
        request.consumed=true;
        if(usage==81u || usage==AERO_KEY_TAB) {
            shell->launcher_selected=(int8_t)((shell->launcher_selected+1)%AERO_APP_COUNT);
        } else if(usage==82u) {
            shell->launcher_selected=(int8_t)((shell->launcher_selected+AERO_APP_COUNT-1)%AERO_APP_COUNT);
        } else if(usage==40u) {
            request.kind=AERO_SHELL_REQUEST_LAUNCH;
            request.index=(uint8_t)shell->launcher_selected;
        }
        return request;
    }
    if(shell->menu_open) { request.consumed=true; }
    return request;
}

static void rect(uint32_t *pixels,uint32_t width,uint32_t height,int32_t tx,int32_t ty,
                 int32_t x,int32_t y,uint32_t w,uint32_t h,uint32_t color)
{
    int64_t left=x>tx ? x : tx,top=y>ty ? y : ty;
    int64_t right=(int64_t)x+w,bottom=(int64_t)y+h;
    if(right>(int64_t)tx+width) { right=(int64_t)tx+width; }
    if(bottom>(int64_t)ty+height) { bottom=(int64_t)ty+height; }
    for(int64_t row=top;row<bottom;++row) {
        for(int64_t column=left;column<right;++column) {
            pixels[(uint64_t)(row-ty)*width+(uint64_t)(column-tx)]=color;
        }
    }
}

static const char characters[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:-/";
static const uint8_t font[][7]={
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {14,17,16,23,17,17,14},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
    {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,30,1,1,17,14},
    {6,8,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
    {14,17,17,15,1,2,12},{0,4,4,0,4,4,0},{0,0,0,31,0,0,0},
    {1,2,2,4,8,8,16}
};

static void text_at(uint32_t *pixels,uint32_t width,uint32_t height,int32_t tx,int32_t ty,
                    int32_t x,int32_t y,const char *string,uint32_t color)
{
    for(unsigned int n=0;string[n];++n) {
        char c=string[n];
        if(c==' ') { x+=6; continue; }
        unsigned int glyph=0;
        while(characters[glyph] && characters[glyph]!=c) { ++glyph; }
        if(!characters[glyph]) { x+=6; continue; }
        for(unsigned int row=0;row<7;++row) {
            for(unsigned int col=0;col<5;++col) {
                if(font[glyph][row]&(1u<<(4u-col))) {
                    rect(pixels,width,height,tx,ty,x+(int32_t)col,y+(int32_t)row,1,1,color);
                }
            }
        }
        x+=6;
    }
}

static const char *const app_names[AERO_APP_COUNT]={"AERO ONE","AERO TWO"};
static const char *const system_items[3]={"OPEN LAUNCHER","FOCUS DESKTOP","EXIT AERO"};
static const char *const app_items[3]={"FOCUS ONE","FOCUS TWO","CLOSE ACTIVE"};
static const char *const window_items[3]={"MINIMIZE","RESTORE","NEXT WINDOW"};

static void draw_bar(const struct aero_shell *shell,const struct aero_state *state,
                     int32_t tx,int32_t ty,uint32_t width,uint32_t height,uint32_t *pixels)
{
    rect(pixels,width,height,tx,ty,0,0,state->display_width,AERO_MENU_HEIGHT,SHELL_BAR);
    rect(pixels,width,height,tx,ty,0,AERO_MENU_HEIGHT-1,state->display_width,1,SHELL_EDGE);
    if(shell->menu_open) {
        int x=shell->menu_open==AERO_MENU_SYSTEM ? 0 : shell->menu_open==AERO_MENU_APP ? 202 : 268;
        int w=shell->menu_open==AERO_MENU_SYSTEM ? 84 : shell->menu_open==AERO_MENU_APP ? 64 : 88;
        rect(pixels,width,height,tx,ty,x,0,w,AERO_MENU_HEIGHT-1,SHELL_HOVER);
    }
    text_at(pixels,width,height,tx,ty,9,8,"SEYRIX",SHELL_TEXT);
    const char *active=state->focused>=0 ? app_names[(unsigned int)state->focused] : "DESKTOP";
    text_at(pixels,width,height,tx,ty,96,8,active,SHELL_TEXT);
    text_at(pixels,width,height,tx,ty,216,8,"APP",SHELL_TEXT);
    text_at(pixels,width,height,tx,ty,278,8,"WINDOW",SHELL_TEXT);
    unsigned int running=shell->running[0]+shell->running[1];
    const char *status=running==2 ? "2 RUNNING" : running==1 ? "1 RUNNING" : "0 RUNNING";
    if(state->display_width>=100) { text_at(pixels,width,height,tx,ty,(int32_t)state->display_width-90,8,status,SHELL_MUTED); }
}

static void draw_dock(const struct aero_shell *shell,const struct aero_state *state,
                      int32_t tx,int32_t ty,uint32_t width,uint32_t height,uint32_t *pixels)
{
    struct aero_rect dock=aero_shell_dock_rect(state);
    rect(pixels,width,height,tx,ty,dock.x,dock.y,dock.width,dock.height,SHELL_EDGE);
    if(dock.width>2 && dock.height>2) { rect(pixels,width,height,tx,ty,dock.x+1,dock.y+1,dock.width-2,dock.height-2,SHELL_PANEL); }
    const uint32_t colors[3]={0x006d88ddu,0x005ebbd3u,0x00d4a254u};
    const char *labels[3]={"A","1","2"};
    for(unsigned int i=0;i<3;++i) {
        struct aero_rect icon=dock_icon(state,i);
        rect(pixels,width,height,tx,ty,icon.x,icon.y,icon.width,icon.height,
             shell->dock_hover==(int8_t)i ? SHELL_TEXT : SHELL_EDGE);
        rect(pixels,width,height,tx,ty,icon.x+2,icon.y+2,icon.width-4,icon.height-4,colors[i]);
        text_at(pixels,width,height,tx,ty,icon.x+16,icon.y+15,labels[i],0x001b2630u);
        if(i && shell->running[i-1]) {
            rect(pixels,width,height,tx,ty,icon.x+15,dock.y+(int32_t)dock.height-5,8,3,SHELL_TEXT);
        }
    }
}

static void draw_menu(const struct aero_shell *shell,const struct aero_state *state,
                      int32_t tx,int32_t ty,uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!shell->menu_open) { return; }
    struct aero_rect menu=aero_shell_menu_rect(state,shell->menu_open);
    rect(pixels,width,height,tx,ty,menu.x,menu.y,menu.width,menu.height,SHELL_EDGE);
    if(menu.width>2 && menu.height>2) { rect(pixels,width,height,tx,ty,menu.x+1,menu.y+1,menu.width-2,menu.height-2,SHELL_PANEL); }
    const char *const *items=shell->menu_open==AERO_MENU_SYSTEM ? system_items :
        shell->menu_open==AERO_MENU_APP ? app_items : window_items;
    for(unsigned int i=0;i<3;++i) {
        int32_t row=menu.y+3+(int32_t)i*24;
        if(shell->menu_hover==(int8_t)i && menu.width>8) {
            rect(pixels,width,height,tx,ty,menu.x+4,row,menu.width-8,23,SHELL_HOVER);
        }
        text_at(pixels,width,height,tx,ty,menu.x+12,row+8,items[i],SHELL_TEXT);
    }
}

static void draw_launcher(const struct aero_shell *shell,const struct aero_state *state,
                          int32_t tx,int32_t ty,uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!shell->launcher_open) { return; }
    struct aero_rect box=aero_shell_launcher_rect(state);
    rect(pixels,width,height,tx,ty,box.x,box.y,box.width,box.height,SHELL_EDGE);
    if(box.width>2 && box.height>2) { rect(pixels,width,height,tx,ty,box.x+1,box.y+1,box.width-2,box.height-2,SHELL_PANEL); }
    text_at(pixels,width,height,tx,ty,box.x+16,box.y+15,"APPLICATIONS",SHELL_TEXT);
    text_at(pixels,width,height,tx,ty,box.x+(int32_t)box.width-23,box.y+15,"X",SHELL_TEXT);
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
        int32_t row=box.y+47+(int32_t)i*43;
        if(box.width>32) {
            rect(pixels,width,height,tx,ty,box.x+16,row,box.width-32,36,
                shell->launcher_selected==(int8_t)i ? SHELL_HOVER : SHELL_BAR);
        }
        rect(pixels,width,height,tx,ty,box.x+22,row+5,26,26,
             i ? 0x00d4a254u : 0x005ebbd3u);
        text_at(pixels,width,height,tx,ty,box.x+57,row+14,app_names[i],SHELL_TEXT);
        if(shell->running[i]) { text_at(pixels,width,height,tx,ty,box.x+(int32_t)box.width-85,row+14,"OPEN",SHELL_MUTED); }
    }
    if(shell->launch_failed) { text_at(pixels,width,height,tx,ty,box.x+16,box.y+(int32_t)box.height-21,"LAUNCH FAILED",0x00ff9b87u); }
    else { text_at(pixels,width,height,tx,ty,box.x+16,box.y+(int32_t)box.height-21,"ENTER TO OPEN  ESC TO CLOSE",SHELL_MUTED); }
}

void aero_shell_compose_tile(const struct aero_shell *shell,const struct aero_state *state,
                             int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!shell || !state || !pixels || width>AERO_TILE_WIDTH || height>AERO_TILE_HEIGHT) { return; }
    draw_bar(shell,state,x,y,width,height,pixels);
    draw_dock(shell,state,x,y,width,height,pixels);
    draw_menu(shell,state,x,y,width,height,pixels);
    draw_launcher(shell,state,x,y,width,height,pixels);
}
