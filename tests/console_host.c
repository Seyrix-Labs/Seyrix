#include <seyrix/boot.h>
#include <seyrix/vmm.h>
#include <seyrix/sync.h>
#include <seyrix/keyboard.h>
#include <seyrix/irq.h>
#include <seyrix/usb.h>
#include <seyrix/framebuffer.h>
#include <stddef.h>
/* Exercise the production renderer against guarded apertures, alongside
 * device-aperture QEMU tests. Host stubs never execute privileged I/O. */
#include "../kernel/drivers/framebuffer.c"
struct boot_info boot_info;
bool graphics_active(void) { return graphics_mode; }
irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state s) { (void)s; }
void arch_disable_interrupts(void) { }
_Noreturn void arch_halt(void) { for (;;) {} }
_Noreturn void kernel_panic(const char *s) { (void)s; for (;;) {} }
void log_text(const char *s) { (void)s; }
void log_hex(const char *s,uint64_t n) { (void)s; (void)n; }
bool vmm_boot_range(uint64_t a,uint64_t n,uint64_t h,bool w) { (void)a;(void)n;(void)h;(void)w;return false; }
bool vmm_map_device_page(uint64_t a,uint64_t p) { (void)a;(void)p;return false; }
uint64_t pmm_alloc_pages_below(unsigned int n,uint64_t limit) { (void)n;(void)limit;return 0; }
bool vmm_query_page(uint64_t a,struct page_mapping *m) { (void)a;(void)m;return false; }
bool vmm_unmap_page(uint64_t a) { (void)a;return false; }
bool irq_register(unsigned int n,const void *o,void (*f)(void *),void *c) { (void)n;(void)o;(void)f;(void)c;return false; }
bool irq_set_mask(unsigned int n,const void *o,bool m) { (void)n;(void)o;(void)m;return false; }
/* Use the real translation/FIFO implementation from keyboard.c. */
uint64_t thread_create(void (*f)(void *),void *a) { (void)f;(void)a;return 1; }
bool thread_wake(uint64_t id) { (void)id;return true; }
void thread_block_locked(void) { }
void tty_key(char c) { (void)c; }
void usb_input_notice(void) { }
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while(0)
static struct console_model model;
static struct console_cell host_cells[CONSOLE_LINES*CONSOLE_COLUMNS];
static struct console_cell host_view[CONSOLE_ROWS*CONSOLE_COLUMNS];
static unsigned char aperture[1024*1024+64];
static int emitted[32],emits;
static void emit(char c,void *p) { (void)p; if(emits<32) { emitted[emits++]=(int8_t)c; } }
__declspec(dllexport) int console_host_validate(void)
{
    model.lines=host_cells; model.storage_cells=CONSOLE_LINES*CONSOLE_COLUMNS;
    CHECK(!console_model_init(&model,0,1)); CHECK(!console_model_init(&model,CONSOLE_COLUMNS+1,1));
    CHECK(console_model_init(&model,4,3));
    for (const char *s="ABCD\nE";*s;++s) { console_model_put(&model,*s); }
    CHECK(model.current==1 && model.column==1); CHECK(model.lines[3].character=='D');
    model.lines[0].foreground=2; model.lines[0].background=4; model.lines[0].attributes=1;
    struct console_cell colored=console_model_cell(&model,0,0);
    CHECK(colored.foreground==2 && colored.background==4 && colored.attributes==1);
    console_model_put(&model,'\r'); console_model_put(&model,'F'); CHECK(model.lines[model.columns].character=='F');
    console_model_put(&model,'\b'); CHECK(model.lines[model.columns].character==' ' && model.column==0);
    console_model_put(&model,'\t'); CHECK(model.current==2 && model.pending_wrap);
    console_model_put(&model,'\b'); CHECK(!model.pending_wrap && model.column==3);
    CHECK(console_model_init(&model,17,5));
    for (unsigned int i=0;i<model.capacity+50;++i) { console_model_put(&model,(char)('A'+i%26)); console_model_put(&model,'\n'); }
    CHECK(model.oldest==51 && model.current==model.capacity+50);
    console_model_navigate(&model,CONSOLE_HOME); CHECK(model.view==model.oldest && model.reviewing);
    uint64_t view=model.view; console_model_put(&model,'X'); CHECK(model.view==view);
    console_model_put(&model,'\n'); CHECK(model.view==view+1 && model.view==model.oldest);
    console_model_navigate(&model,CONSOLE_PAGE_DOWN); CHECK(model.view==model.oldest+5);
    console_model_navigate(&model,CONSOLE_UP); CHECK(model.view==model.oldest+4);
    console_model_navigate(&model,CONSOLE_PAGE_UP); CHECK(model.view==model.oldest);
    console_model_navigate(&model,CONSOLE_END); CHECK(!model.reviewing && model.view==console_model_live(&model));
    console_model_put(&model,'\b'); CHECK(model.view==console_model_live(&model));
    struct ps2_decoder d={0};
    CHECK(ps2_keyboard_decode(&d,0xe0)==0); CHECK((int8_t)ps2_keyboard_decode(&d,0x49)==-CONSOLE_PAGE_UP);
    CHECK(ps2_keyboard_decode(&d,0xe0)==0); CHECK(ps2_keyboard_decode(&d,0xc9)==0);
    CHECK(ps2_keyboard_decode(&d,42)==0); CHECK(ps2_keyboard_decode(&d,0xe0)==0);
    CHECK((int8_t)ps2_keyboard_decode(&d,0x48)==-CONSOLE_UP);
    CHECK(ps2_keyboard_decode(&d,0xaa)==0); CHECK(ps2_keyboard_decode(&d,0x1e)=='a');
    CHECK(ps2_keyboard_decode(&d,54)==0); CHECK(ps2_keyboard_decode(&d,0x1e)=='A');
    CHECK(ps2_keyboard_decode(&d,0xe0)==0); CHECK(ps2_keyboard_decode(&d,0xaa)==0);
    CHECK(ps2_keyboard_decode(&d,0x1e)=='A'); CHECK(ps2_keyboard_decode(&d,0xb6)==0);
    CHECK(ps2_keyboard_decode(&d,58)==0); CHECK(ps2_keyboard_decode(&d,0x1e)=='A');
    CHECK(ps2_keyboard_decode(&d,0xba)==0); CHECK(ps2_keyboard_decode(&d,58)==0);
    CHECK(ps2_keyboard_decode(&d,0xba)==0);
    CHECK(ps2_keyboard_decode(&d,0xe1)==0); for(unsigned int i=0;i<5;++i) { CHECK(ps2_keyboard_decode(&d,0x1e)==0); }
    CHECK(ps2_keyboard_decode(&d,0x1e)=='a');
    struct hid_keyboard k={0}; uint8_t report[8]={0,0,0x4b,0,0,0,0,0};
    emits=0; CHECK(hid_keyboard_report(&k,report,8,emit,0)); CHECK(emits==1 && emitted[0]==-CONSOLE_PAGE_UP);
    CHECK(hid_keyboard_report(&k,report,8,emit,0)); CHECK(emits==1);
    report[2]=0; CHECK(hid_keyboard_report(&k,report,8,emit,0));
    report[0]=0x22; report[2]=0x52; CHECK(hid_keyboard_report(&k,report,8,emit,0)); CHECK(emitted[1]==-CONSOLE_UP);
    static const unsigned int widths[]={12,13,24,1024,101};
    for (unsigned int width=0;width<sizeof(widths)/sizeof(widths[0]);++width) {
    for (unsigned int format=0;format<3;++format) {
        unsigned int bpp=16+8*format;
        for (unsigned int odd=0;odd<2;++odd) {
            unsigned int w=widths[width],h=width==0 ? 16 : 83,pitch=w*(bpp/8)+5+odd;
            for(size_t i=0;i<sizeof(aperture);++i) { aperture[i]=0x5a; }
            screen=(struct limine_framebuffer){.width=w,.height=h,.pitch=pitch,.bpp=bpp,
                .red_mask_size=bpp==16 ? 5 : 8,.red_mask_shift=bpp==16 ? 11 : 16,
                .green_mask_size=bpp==16 ? 6 : 8,.green_mask_shift=bpp==16 ? 5 : 8,
                .blue_mask_size=bpp==16 ? 5 : 8,.blue_mask_shift=0};
            pixels=aperture+16; owned_mapping=true; console_initialized=false; console.lines=host_cells; console.storage_cells=CONSOLE_LINES*CONSOLE_COLUMNS; displayed=host_view;
            framebuffer_console_clear(); (void)framebuffer_console_metrics(true);
            framebuffer_console_write("X",1); CHECK(metrics.cells==1 && metrics.bytes==52*(bpp/8));
            CHECK(metrics.reads==0); framebuffer_console_write("\rX",2); CHECK(metrics.cells==1);
            for (unsigned int i=0;i<100;++i) { framebuffer_console_write("abcdefghijk\n",12); }
            framebuffer_console_navigate(CONSOLE_HOME); framebuffer_console_navigate(CONSOLE_END);
            size_t cell=(console.current%console.capacity)*console.columns;
            console.lines[cell]=(struct console_cell){'X',2,4,1};
            console.dirty[console.current-console.view]=true; framebuffer_console_flush();
            console.lines[cell]=(struct console_cell){'A',7,0,0};
            console.dirty[console.current-console.view]=true; framebuffer_console_flush();
            uint64_t hash=UINT64_C(14695981039346656037);
            for (unsigned int i=0;i<pitch*h;++i) { hash=(hash^aperture[16+i])*UINT64_C(1099511628211); }
            framebuffer_console_redraw();
            uint64_t repainted=UINT64_C(14695981039346656037);
            for (unsigned int i=0;i<pitch*h;++i) { repainted=(repainted^aperture[16+i])*UINT64_C(1099511628211); }
            CHECK(hash==repainted);
            CHECK(console_column<console.columns && console_row<console.rows);
            for (unsigned int y=0;y<h;++y) { for(unsigned int x=w*(bpp/8);x<pitch;++x) { CHECK(aperture[16+y*pitch+x]==0x5a); } }
            for(unsigned int i=0;i<16;++i) { CHECK(aperture[i]==0x5a && aperture[16+pitch*h+i]==0x5a); }
        }
    }
    }
    CHECK(console_model_init(&model,CONSOLE_COLUMNS,CONSOLE_ROWS));
    console_model_put(&model,'Z'); CHECK(console_model_cell(&model,0,0).character=='Z');
    return 0;
}
__declspec(dllexport) void console_host_write(void) { for(unsigned int i=0;i<100;++i) { framebuffer_console_write("thread-order\n",13); } }
__declspec(dllexport) void console_host_navigate(void) { for(unsigned int i=0;i<100;++i) { framebuffer_console_navigate(CONSOLE_HOME); framebuffer_console_navigate(CONSOLE_END); } }
__declspec(dllexport) int console_host_concurrent_check(void)
{
    CHECK(console.current-console.oldest<console.capacity); CHECK(console.column<console.columns); CHECK(metrics.reads==0);
    CHECK(console.columns==8 && console.current>=400);
    for(unsigned int i=0;i<400;++i) {
        const char *expected=(i&1) ? "rder    " : "thread-o";
        uint64_t line=console.current-400+i;
        for(unsigned int c=0;c<8;++c) { CHECK(console.lines[(line%console.capacity)*8+c].character==expected[c]); }
    }
    return 0;
}

__declspec(dllexport) int console_host_graphics(void)
{
    struct limine_framebuffer saved=screen;
    uint64_t saved_length=length;
    uint32_t tile[16];for(unsigned int i=0;i<16;++i) {tile[i]=0xff0000;}
    for(unsigned int format=0;format<3;++format) {
        unsigned int bpp=16+format*8,pitch=16*(bpp/8)+7;
        for(size_t i=0;i<sizeof(aperture);++i) {aperture[i]=0x5a;}
        screen=(struct limine_framebuffer){.width=16,.height=16,.pitch=pitch,.bpp=bpp,
            .red_mask_size=bpp==16 ? 5 : 8,.red_mask_shift=bpp==16 ? 11 : 16,
            .green_mask_size=bpp==16 ? 6 : 8,.green_mask_shift=bpp==16 ? 5 : 8,
            .blue_mask_size=bpp==16 ? 5 : 8,.blue_mask_shift=0};
        pixels=aperture+16;length=pitch*16;owned_mapping=true;console_initialized=false;
        console.lines=host_cells;console.storage_cells=CONSOLE_LINES*CONSOLE_COLUMNS;displayed=host_view;
        struct gfx_display display;CHECK(framebuffer_graphics_info(&display) && display.width==16 && display.height==16);
        framebuffer_graphics_mode(true);framebuffer_console_write("X",1);
        for(size_t i=0;i<sizeof(aperture);++i) {CHECK(aperture[i]==0x5a);}
        CHECK(framebuffer_graphics_present(tile,4,4,-2,-2)==4u*(bpp/8u));
        uint32_t packed=fb_pack(&screen,255,0,0);
        for(unsigned int y=0;y<16;++y) {
            for(unsigned int x=0;x<16;++x) {
                for(unsigned int byte=0;byte<bpp/8;++byte) {
                    uint8_t expected=x<2 && y<2 ? (uint8_t)(packed>>(8*byte)) : 0x5a;
                    CHECK(aperture[16+y*pitch+x*(bpp/8)+byte]==expected);
                }
            }
            for(unsigned int x=16*(bpp/8);x<pitch;++x) {CHECK(aperture[16+y*pitch+x]==0x5a);}
        }
        CHECK(framebuffer_graphics_present(tile,4,4,INT32_MIN,INT32_MAX)==0);
        CHECK(aperture[16]==(uint8_t)packed);
        framebuffer_graphics_mode(false);CHECK(!graphics_mode && display_valid[0]);
        CHECK(console_model_cell(&console,0,0).character=='X');
        uint32_t white=fb_pack(&screen,230,230,230);
        for(unsigned int byte=0;byte<bpp/8;++byte) {CHECK(aperture[16+byte]==(uint8_t)(white>>(8*byte)));}
        for(unsigned int y=0;y<16;++y) {
            for(unsigned int x=16*(bpp/8);x<pitch;++x) {CHECK(aperture[16+y*pitch+x]==0x5a);}
        }
        for(unsigned int i=0;i<16;++i) {CHECK(aperture[i]==0x5a && aperture[16+pitch*16+i]==0x5a);}
    }
    screen=saved;length=saved_length;console_initialized=false;framebuffer_console_clear();
    return 0;
}
