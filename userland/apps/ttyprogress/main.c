#include <seyrix/libc.h>
int main(void)
{
    volatile uint64_t progress = 0;
    for (uint64_t i = 0; i < 100000000; ++i) { ++progress; }
    return progress == 100000000 ? 47 : 1;
}
