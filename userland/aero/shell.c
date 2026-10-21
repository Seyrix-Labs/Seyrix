#include "shell.h"
#include "icons.h"
#include "render.h"

static bool contains(struct aero_rect rect,int32_t x,int32_t y)
{
    int64_t dx=(int64_t)x-rect.x,dy=(int64_t)y-rect.y;
    return dx>=0 && dy>=0 && (uint64_t)dx<rect.width && (uint64_t)dy<rect.height;
}

static uint32_t scaled(uint32_t value,const struct aero_metrics *metrics)
{ return value*metrics->scale; }

void aero_shell_init(struct aero_shell *shell)
{
    if(shell) { *shell=(struct aero_shell){.launcher_selected=0,.dock_hover=-1,.menu_hover=-1}; }
}

struct aero_rect aero_shell_dock_rect(const struct aero_state *state)
{
    if(!state) { return (struct aero_rect){0}; }
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    uint32_t gap=metrics->dock_gap,icon=metrics->dock_icon;
    uint32_t icon_count=AERO_APP_COUNT+1u;
    uint32_t width=icon_count*icon+(icon_count+1u)*gap,height=metrics->dock_height;
    if(width>state->display_width) { width=state->display_width; }
    if(height>state->display_height) { height=state->display_height; }
    uint32_t margin=scaled(6u,metrics);
    return (struct aero_rect){(int32_t)((state->display_width-width)/2u),
        (int32_t)(state->display_height-height-(state->display_height>height+margin ? margin : 0u)),width,height};
}

static struct aero_rect dock_icon(const struct aero_state *state,unsigned int index)
{
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    struct aero_rect dock=aero_shell_dock_rect(state);
    uint32_t gap=metrics->dock_gap,icon=metrics->dock_icon;
    return (struct aero_rect){dock.x+(int32_t)gap+(int32_t)(index*(icon+gap)),
        dock.y+(int32_t)scaled(5u,metrics),icon,icon};
}

static unsigned int menu_item_count(unsigned int menu)
{ return menu==AERO_MENU_SYSTEM ? 4u : 3u; }

struct aero_rect aero_shell_menu_rect(const struct aero_state *state,unsigned int menu)
{
    if(!state || menu<AERO_MENU_SYSTEM || menu>AERO_MENU_WINDOW) { return (struct aero_rect){0}; }
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    uint32_t scale=metrics->scale;
    int32_t x=(int32_t)(menu==AERO_MENU_SYSTEM ? 2u : menu==AERO_MENU_APP ? 202u : 268u)* (int32_t)scale;
    uint32_t width=scaled(182u,metrics);
    if((uint32_t)x>=state->display_width) { x=0; }
    if((uint64_t)x+width>state->display_width) { width=state->display_width-(uint32_t)x; }
    uint32_t top=metrics->menu_height;
    uint32_t available=state->display_height>top ? state->display_height-top : 0u;
    uint32_t height=scaled(menu_item_count(menu)*24u+6u,metrics);
    if(height>available) { height=available; }
    return (struct aero_rect){x,(int32_t)top,width,height};
}

struct aero_rect aero_shell_launcher_rect(const struct aero_state *state)
{
    if(!state) { return (struct aero_rect){0}; }
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    uint32_t margin=scaled(16u,metrics);
    uint32_t width=scaled(360u,metrics),height=scaled(225u,metrics);
    uint32_t available_width=state->display_width>margin ? state->display_width-margin : state->display_width;
    uint32_t available_height=state->display_height>margin ? state->display_height-margin : state->display_height;
    if(width>available_width) { width=available_width; }
    if(height>available_height) { height=available_height; }
    return (struct aero_rect){(int32_t)((state->display_width-width)/2u),
        (int32_t)((state->display_height-height)/2u),width,height};
}

struct aero_shell_hit aero_shell_hit_test(const struct aero_shell *shell,const struct aero_state *state,
                                           int32_t x,int32_t y)
{
    if(!shell || !state) { return (struct aero_shell_hit){AERO_SHELL_NONE,0}; }
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    if(shell->launcher_open) {
        struct aero_rect box=aero_shell_launcher_rect(state);
        if(!contains(box,x,y)) { return (struct aero_shell_hit){AERO_SHELL_OUTSIDE,0}; }
        if(x>=box.x+(int32_t)box.width-(int32_t)scaled(30u,metrics) &&
           y<box.y+(int32_t)scaled(30u,metrics)) { return (struct aero_shell_hit){AERO_SHELL_CANCEL,0}; }
        for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
            struct aero_rect row={box.x+(int32_t)scaled(16u,metrics),
                box.y+(int32_t)scaled(47u+43u*i,metrics),
                box.width>scaled(32u,metrics) ? box.width-scaled(32u,metrics) : 0u,
                scaled(36u,metrics)};
            if(contains(row,x,y)) { return (struct aero_shell_hit){AERO_SHELL_LAUNCH_ITEM,(uint8_t)i}; }
        }
        return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
    }
    if(shell->menu_open) {
        struct aero_rect popup=aero_shell_menu_rect(state,shell->menu_open);
        if(contains(popup,x,y)) {
            uint32_t inset=scaled(3u,metrics),item_height=metrics->menu_item_height;
            if(y>=popup.y+(int32_t)inset && item_height) {
                uint32_t index=(uint32_t)(y-popup.y-(int32_t)inset)/item_height;
                if(index<menu_item_count(shell->menu_open)) { return (struct aero_shell_hit){AERO_SHELL_MENU_ITEM,(uint8_t)index}; }
            }
            return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
        }
    }
    if(y>=0 && y<(int32_t)metrics->menu_height) {
        if(x>=0 && x<(int32_t)scaled(84u,metrics)) { return (struct aero_shell_hit){AERO_SHELL_BAR,AERO_MENU_SYSTEM}; }
        if(x>=(int32_t)scaled(202u,metrics) && x<(int32_t)scaled(266u,metrics)) {
            return (struct aero_shell_hit){AERO_SHELL_BAR,AERO_MENU_APP};
        }
        if(x>=(int32_t)scaled(268u,metrics) && x<(int32_t)scaled(356u,metrics)) {
            return (struct aero_shell_hit){AERO_SHELL_BAR,AERO_MENU_WINDOW};
        }
        return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
    }
    if(shell->menu_open) { return (struct aero_shell_hit){AERO_SHELL_OUTSIDE,0}; }
    struct aero_rect dock=aero_shell_dock_rect(state);
    if(contains(dock,x,y)) {
        for(unsigned int i=0;i<AERO_APP_COUNT+1u;++i) {
            if(contains(dock_icon(state,i),x,y)) { return (struct aero_shell_hit){AERO_SHELL_DOCK,(uint8_t)i}; }
        }
        return (struct aero_shell_hit){AERO_SHELL_CHROME,0};
    }
    return (struct aero_shell_hit){AERO_SHELL_NONE,0};
}

struct aero_shell_request aero_shell_click(struct aero_shell *shell,const struct aero_state *state,
                                            int32_t x,int32_t y)
{
    if(!shell || !state) { return (struct aero_shell_request){0}; }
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
        if(shell->menu_open==AERO_MENU_SYSTEM && hit.index==3) {
            request.kind=AERO_SHELL_REQUEST_APPEARANCE;
        } else {
            request.kind=AERO_SHELL_REQUEST_MENU;
            request.menu=shell->menu_open; request.index=hit.index;
        }
        shell->menu_open=AERO_MENU_NONE; shell->menu_hover=-1;
    } else if(hit.kind==AERO_SHELL_LAUNCH_ITEM) {
        shell->launcher_selected=(int8_t)hit.index;
        request.kind=AERO_SHELL_REQUEST_LAUNCH; request.index=hit.index;
    } else if(hit.kind==AERO_SHELL_CANCEL || hit.kind==AERO_SHELL_OUTSIDE) {
        shell->menu_open=AERO_MENU_NONE; shell->launcher_open=false; shell->launch_failed=false;
    }
    return request;
}

bool aero_shell_set_hover(struct aero_shell *shell,const struct aero_state *state,int32_t x,int32_t y)
{
    if(!shell || !state) { return false; }
    struct aero_shell_hit hit=aero_shell_hit_test(shell,state,x,y);
    int8_t dock=hit.kind==AERO_SHELL_DOCK ? (int8_t)hit.index : -1;
    int8_t menu=hit.kind==AERO_SHELL_MENU_ITEM ? (int8_t)hit.index : -1;
    bool changed=dock!=shell->dock_hover || menu!=shell->menu_hover;
    shell->dock_hover=dock; shell->menu_hover=menu;
    return changed;
}

struct aero_shell_request aero_shell_key(struct aero_shell *shell,uint32_t usage,bool pressed)
{
    struct aero_shell_request request={0};
    if(!shell) { return request; }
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

static uint32_t shell_alpha(uint32_t argb,uint32_t alpha)
{ return (argb&0x00ffffffu)|(((argb>>24)*alpha/255u)<<24); }

static void shell_text(struct aero_canvas *canvas,const struct aero_metrics *metrics,int32_t x,int32_t y,
                       const char *text,uint32_t color)
{
    int32_t top=y+(int32_t)(metrics->scale==1 ? 2 : 4)*metrics->scale;
    (void)aero_draw_text_weight(canvas,x,top,text,color,metrics->scale,AERO_FONT_WEIGHT_SEMIBOLD);
}

static const char *const app_names[AERO_APP_COUNT]={"AERO ONE","AERO TWO","AERO UI DEMO"};
static const char *const system_items[3]={"OPEN LAUNCHER","FOCUS DESKTOP","EXIT AERO"};
static const char *const app_items[3]={"FOCUS ONE","FOCUS TWO","CLOSE ACTIVE"};
static const char *const window_items[3]={"MINIMIZE","RESTORE","NEXT WINDOW"};

static void draw_bar(const struct aero_shell *shell,const struct aero_state *state,
                     const struct aero_metrics *metrics,const struct aero_palette *palette,
                     struct aero_canvas *canvas)
{
    uint32_t scale=metrics->scale,height=metrics->menu_height;
    aero_fill_rect(canvas,0,0,state->display_width,height,palette->menu);
    aero_fill_rect(canvas,0,(int32_t)height-1,state->display_width,1u,shell_alpha(palette->border,100));
    if(shell->menu_open) {
        int32_t x=(int32_t)(shell->menu_open==AERO_MENU_SYSTEM ? 0u :
            shell->menu_open==AERO_MENU_APP ? 202u : 268u)*(int32_t)scale;
        uint32_t width=scaled(shell->menu_open==AERO_MENU_SYSTEM ? 84u :
            shell->menu_open==AERO_MENU_APP ? 64u : 88u,metrics);
        aero_fill_round_rect(canvas,x,0,width,height-1u,scaled(7u,metrics),palette->hover);
    }
    shell_text(canvas,metrics,(int32_t)scaled(9u,metrics),0,"SEYRIX",palette->text);
    const char *active=state->focused>=0 ? app_names[(unsigned int)state->focused] : "DESKTOP";
    shell_text(canvas,metrics,(int32_t)scaled(96u,metrics),0,active,palette->text);
    shell_text(canvas,metrics,(int32_t)scaled(216u,metrics),0,"APP",palette->text);
    shell_text(canvas,metrics,(int32_t)scaled(278u,metrics),0,"WINDOW",palette->text);
    unsigned int running=0;
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) { running+=shell->running[i]; }
    const char *status=running>=3 ? "3 RUNNING" : running==2 ? "2 RUNNING" :
        running==1 ? "1 RUNNING" : "0 RUNNING";
    uint32_t status_width=scaled(90u,metrics);
    if(state->display_width>=status_width) {
        shell_text(canvas,metrics,(int32_t)(state->display_width-status_width),0,status,palette->muted);
    }
}

static void draw_dock(const struct aero_shell *shell,const struct aero_state *state,
                      const struct aero_metrics *metrics,const struct aero_palette *palette,
                      struct aero_canvas *canvas)
{
    struct aero_rect dock=aero_shell_dock_rect(state);
    aero_draw_shadow(canvas,dock.x,dock.y,dock.width,dock.height,
        scaled(18u,metrics),palette->shadow);
    aero_fill_round_rect(canvas,dock.x,dock.y,dock.width,dock.height,scaled(18u,metrics),
        shell_alpha(palette->border,125));
    if(dock.width>2u && dock.height>2u) {
        aero_fill_round_rect(canvas,dock.x+1,dock.y+1,dock.width-2u,dock.height-2u,
            scaled(17u,metrics),palette->dock);
    }
    for(unsigned int i=0;i<AERO_APP_COUNT+1u;++i) {
        struct aero_rect hit=dock_icon(state,i);
        if(shell->dock_hover==(int8_t)i) {
            aero_fill_round_rect(canvas,hit.x,hit.y,hit.width,hit.height,scaled(12u,metrics),palette->hover);
        }
        enum aero_icon_id id=i==0 ? AERO_ICON_LAUNCHER :
            i==1 ? AERO_ICON_APP_ONE : i==2 ? AERO_ICON_APP_TWO : AERO_ICON_APP_UI_DEMO;
        const struct aero_icon *icon=aero_icon_get(id);
        uint32_t image=scaled(30u,metrics);
        int32_t image_x=hit.x+(int32_t)(hit.width-image)/2;
        int32_t image_y=hit.y+(int32_t)(hit.height-image)/2;
        aero_draw_icon(canvas,icon,image_x,image_y,image,image);
        if(i && shell->running[i-1u]) {
            uint32_t marker_width=scaled(8u,metrics),marker_height=scaled(3u,metrics);
            aero_fill_round_rect(canvas,hit.x+(int32_t)(hit.width-marker_width)/2,
                dock.y+(int32_t)dock.height-(int32_t)scaled(5u,metrics),marker_width,marker_height,
                marker_height/2u,palette->accent);
        }
    }
}

static void draw_menu(const struct aero_shell *shell,const struct aero_state *state,
                      const struct aero_metrics *metrics,const struct aero_palette *palette,
                      struct aero_canvas *canvas)
{
    if(!shell->menu_open) { return; }
    struct aero_rect menu=aero_shell_menu_rect(state,shell->menu_open);
    uint32_t radius=scaled(12u,metrics);
    aero_draw_shadow(canvas,menu.x,menu.y,menu.width,menu.height,radius,palette->shadow);
    aero_fill_round_rect(canvas,menu.x,menu.y,menu.width,menu.height,radius,shell_alpha(palette->border,150));
    if(menu.width>2u && menu.height>2u) {
        aero_fill_round_rect(canvas,menu.x+1,menu.y+1,menu.width-2u,menu.height-2u,
            radius>1u ? radius-1u : 0u,palette->secondary);
    }
    if(!aero_canvas_push_clip(canvas,menu.x,menu.y,menu.width,menu.height,radius,true)) { return; }
    const char *const *items=shell->menu_open==AERO_MENU_SYSTEM ? system_items :
        shell->menu_open==AERO_MENU_APP ? app_items : window_items;
    unsigned int count=menu_item_count(shell->menu_open);
    for(unsigned int i=0;i<count;++i) {
        uint32_t inset=scaled(3u,metrics),item_height=metrics->menu_item_height;
        int32_t row=menu.y+(int32_t)inset+(int32_t)(i*item_height);
        if(shell->menu_hover==(int8_t)i && menu.width>scaled(8u,metrics)) {
            aero_fill_round_rect(canvas,menu.x+(int32_t)scaled(4u,metrics),row,
                menu.width-scaled(8u,metrics),item_height-scaled(1u,metrics),
                scaled(6u,metrics),palette->hover);
        }
        const char *label=shell->menu_open==AERO_MENU_SYSTEM && i==3 ?
            (state->appearance==AERO_APPEARANCE_DARK ? "TOGGLE LIGHT MODE" : "TOGGLE DARK MODE") : items[i];
        shell_text(canvas,metrics,menu.x+(int32_t)scaled(12u,metrics),row,label,palette->text);
    }
    aero_canvas_pop_clip(canvas);
}

static void draw_launcher(const struct aero_shell *shell,const struct aero_state *state,
                          const struct aero_metrics *metrics,const struct aero_palette *palette,
                          struct aero_canvas *canvas)
{
    if(!shell->launcher_open) { return; }
    struct aero_rect box=aero_shell_launcher_rect(state);
    uint32_t radius=scaled(16u,metrics);
    aero_draw_shadow(canvas,box.x,box.y,box.width,box.height,radius,palette->shadow);
    aero_fill_round_rect(canvas,box.x,box.y,box.width,box.height,radius,shell_alpha(palette->border,160));
    if(box.width>2u && box.height>2u) {
        aero_fill_round_rect(canvas,box.x+1,box.y+1,box.width-2u,box.height-2u,
            radius>1u ? radius-1u : 0u,palette->secondary);
    }
    if(!aero_canvas_push_clip(canvas,box.x,box.y,box.width,box.height,radius,true)) { return; }
    shell_text(canvas,metrics,box.x+(int32_t)scaled(16u,metrics),
        box.y+(int32_t)scaled(8u,metrics),"APPLICATIONS",palette->text);
    shell_text(canvas,metrics,box.x+(int32_t)box.width-(int32_t)scaled(23u,metrics),
        box.y+(int32_t)scaled(8u,metrics),"X",palette->muted);
    for(unsigned int i=0;i<AERO_APP_COUNT;++i) {
        int32_t row=box.y+(int32_t)scaled(47u+43u*i,metrics);
        uint32_t row_width=box.width>scaled(32u,metrics) ? box.width-scaled(32u,metrics) : 0u;
        uint32_t row_height=scaled(36u,metrics);
        if(row_width) {
            aero_fill_round_rect(canvas,box.x+(int32_t)scaled(16u,metrics),row,
                row_width,row_height,scaled(8u,metrics),
                shell->launcher_selected==(int8_t)i ? palette->hover : shell_alpha(palette->window,100));
        }
        enum aero_icon_id id=i==0 ? AERO_ICON_APP_ONE :
            i==1 ? AERO_ICON_APP_TWO : AERO_ICON_APP_UI_DEMO;
        uint32_t image=scaled(26u,metrics);
        aero_draw_icon(canvas,aero_icon_get(id),box.x+(int32_t)scaled(22u,metrics),
            row+(int32_t)scaled(5u,metrics),image,image);
        shell_text(canvas,metrics,box.x+(int32_t)scaled(57u,metrics),
            row+(int32_t)scaled(6u,metrics),app_names[i],palette->text);
        if(shell->running[i]) {
            shell_text(canvas,metrics,box.x+(int32_t)box.width-(int32_t)scaled(85u,metrics),
                row+(int32_t)scaled(6u,metrics),"OPEN",palette->muted);
        }
    }
    if(shell->launch_failed) {
        shell_text(canvas,metrics,box.x+(int32_t)scaled(16u,metrics),
            box.y+(int32_t)box.height-(int32_t)scaled(28u,metrics),"LAUNCH FAILED",0xffbd4a46u);
    } else {
        shell_text(canvas,metrics,box.x+(int32_t)scaled(16u,metrics),
            box.y+(int32_t)box.height-(int32_t)scaled(28u,metrics),"ENTER TO OPEN  ESC TO CLOSE",palette->muted);
    }
    aero_canvas_pop_clip(canvas);
}

void aero_shell_compose_tile(const struct aero_shell *shell,const struct aero_state *state,
                             int32_t x,int32_t y,uint32_t width,uint32_t height,uint32_t *pixels)
{
    if(!shell || !state || !pixels || width>AERO_COMPOSE_WIDTH_MAX || height>AERO_COMPOSE_HEIGHT_MAX) { return; }
    struct aero_canvas canvas;
    if(!aero_canvas_init(&canvas,pixels,width,height,width,x,y)) { return; }
    const struct aero_metrics *metrics=aero_metrics_for(state->ui_scale);
    const struct aero_palette *palette=aero_palette_for(state->appearance);
    draw_bar(shell,state,metrics,palette,&canvas);
    draw_dock(shell,state,metrics,palette,&canvas);
    draw_menu(shell,state,metrics,palette,&canvas);
    draw_launcher(shell,state,metrics,palette,&canvas);
}
