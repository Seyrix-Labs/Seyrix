#include <seyrix/framebuffer.h>
#include <seyrix/tty.h>
#include <seyrix/sync.h>
#include <seyrix/keyboard.h>
#include <seyrix/time.h>
static bool running;
static uint64_t stamp(void)
{
    uint32_t a,b,c,d,lo,hi;
    __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(0u),"c"(0u):"memory");
    __asm__ volatile("rdtsc":"=a"(lo),"=d"(hi)::"memory");
    return ((uint64_t)hi<<32)|lo;
}
static void number(uint64_t n)
{ char b[21]; unsigned int k=0; do { b[k++]=(char)('0'+n%10); n/=10; } while(n); char out[21]; for (unsigned int i=0;i<k;++i) { out[i]=b[k-i-1]; } tty_write(out,k); }
static void say(const char *s) { size_t n=0; while(s[n]) { ++n; } tty_write(s,n); }
void console_benchmark(void)
{
    irq_state f=arch_irq_save();
    if (running) { arch_irq_restore(f); return; } running=true; arch_irq_restore(f);
    unsigned int columns,rows; framebuffer_console_dimensions(&columns,&rows);
    if (!columns || !rows) { say("CONSOLE BENCH unavailable\n"); running=false; return; }
    static const char *names[]={"chars1000","chars10000","lines100","history2000","dirtyviewport","single","sustained"};
    uint64_t hz=timer_benchmark_tsc_hz();
    struct console_metrics results[7]; uint64_t elapsed[7];
    char line[CONSOLE_COLUMNS+1];
    for (unsigned int i=0;i<columns;++i) { line[i]=(char)('A'+i%26); } line[columns]='\n';
    say("CONSOLE BENCH begin (TSC ticks; sustained includes TTY serial)\n");
    for (unsigned int test=0;test<7;++test) {
        framebuffer_console_clear();
        if (test==3 && framebuffer_console_retains_history()) {
            for (unsigned int i=0;i<2000;++i) { line[0]=(char)('A'+i%26); framebuffer_console_write(line,columns+1); }
        }
        (void)framebuffer_console_metrics(true);
        uint64_t before=stamp();
        if (test==0 || test==1) {
            unsigned int count=test==0 ? 1000 : 10000;
            while (count) { unsigned int n=count>columns ? columns : count; framebuffer_console_write(line,n); count-=n; }
        } else if (test==2 || test==6) {
            unsigned int count=test==2 ? 100 : 2000;
            for (unsigned int i=0;i<count;++i) { line[0]=(char)('A'+i%26); if (test==6) { tty_write(line,columns+1); } else { framebuffer_console_write(line,columns+1); } }
        } else if (test==3) {
            framebuffer_console_navigate(CONSOLE_HOME);
            for (unsigned int i=0;i<2000;++i) { framebuffer_console_navigate(CONSOLE_DOWN); }
            framebuffer_console_navigate(CONSOLE_END);
        } else if (test==4) { framebuffer_console_redraw(); }
        else { framebuffer_console_write("X",1); }
        framebuffer_console_flush();
        elapsed[test]=stamp()-before; results[test]=framebuffer_console_metrics(false);
    }
    framebuffer_console_clear();
    say("CONSOLE BENCH results\ncolumns="); number(columns); say(" rows="); number(rows);
    say(" history_supported="); number(framebuffer_console_retains_history());
    say(" reserved_bytes="); number(framebuffer_console_memory_bytes());
    say(" keyboard_dropped="); number(keyboard_dropped()); say(" tsc_hz_estimate="); number(hz); say("\n");
    for (unsigned int i=0;i<7;++i) {
        say(names[i]); say(" tsc="); number(elapsed[i]); say(" us_estimate="); number(hz ? elapsed[i]/(hz/1000000 ? hz/1000000 : 1) : 0); say(" bytes="); number(results[i].bytes);
        say(" reads="); number(results[i].reads); say(" full="); number(results[i].full_redraws);
        say(" rows="); number(results[i].rows); say(" cells="); number(results[i].cells);
        say(" chars="); number(results[i].characters); say("\n");
    }
    say("CONSOLE BENCH done; use consolehistory for retained numbered lines\n");
    f=arch_irq_save(); running=false; arch_irq_restore(f);
}
