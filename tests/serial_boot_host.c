#include <stdint.h>
#define SEYRIX_X86_64_IO_H
static unsigned int reads, writes, mode;
static uint8_t inb(uint16_t port)
{
    ++reads;
    if (mode==1) { return 0xff; }
    if (port==0x3fd) { return mode==2 ? 0 : (reads>8 ? 0x21 : 0x20); }
    return 0xae;
}
static void outb(uint16_t port,uint8_t value) { (void)port; (void)value; ++writes; }
#include "../kernel/arch/x86_64/serial.c"
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
__declspec(dllexport) int serial_boot_contract(void)
{
    mode=0; reads=writes=0;
    CHECK(arch_serial_init()); CHECK(reads>8); CHECK(arch_serial_write("BOOT\n"));
    mode=1; reads=writes=0;
    CHECK(!arch_serial_init()); CHECK(reads==1 && writes==0); CHECK(!arch_serial_write("BOOT"));
    mode=2; reads=writes=0;
    CHECK(!arch_serial_init()); CHECK(reads==POLL_LIMIT+1);
    mode=0; reads=0; CHECK(arch_serial_init());
    mode=2; reads=0; CHECK(!arch_serial_write("BOOT")); CHECK(reads==POLL_LIMIT);
    reads=0; CHECK(!arch_serial_write("BOOT")); CHECK(reads==0);
    mode=0; reads=0; CHECK(arch_serial_init());
    mode=1; reads=0; CHECK(!arch_serial_write("BOOT")); CHECK(reads==1);
    return 0;
}
