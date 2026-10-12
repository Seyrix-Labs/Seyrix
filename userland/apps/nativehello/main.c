#include <seyrix/libc.h>
static volatile unsigned char bss[4096];
static volatile unsigned int initialized = 0x8e;
int main(int argc, char **argv)
{
    if (initialized != 0x8e || argv[argc]) { return 90; }
    for (unsigned int i = 0; i < sizeof(bss); ++i) { if (bss[i]) { return 91; } }
    bss[4095] = 1;
    (void)puts("Phase8E native hello: BSS and writable data verified");
    (void)print("argc="); print_integer(argc); (void)putchar('\n');
    for (int i = 0; i < argc; ++i) { (void)print("argv="); (void)puts(argv[i]); }
    if (argc > 1 && !strcmp(argv[1], "fault")) { __asm__ volatile("ud2"); }
    if (argc > 1 && !strcmp(argv[1], "status")) { return 23; }
    const char *bad[SEYRIX_ARG_MAX + 1] = {0};
    if (spawn_args("/bin/nativehello", SEYRIX_ARG_MAX + 1, bad) != -SEYRIX_ERR_2BIG) { return 92; }
    char large[SEYRIX_ARG_BYTES + 1];
    memset(large, 'x', sizeof(large)); large[sizeof(large)-1] = 0;
    const char *vector[] = {large};
    if (spawn_args("/bin/nativehello", 1, vector) != -SEYRIX_ERR_2BIG) { return 93; }
    if (spawn_args("/bin/nativehello", 1, (void *)SEYRIX_USER_END) != -SEYRIX_ERR_FAULT) { return 94; }
    (void)puts("Phase8E argument bounds and invalid pointer rejection verified");
    for (unsigned int i = 0; i < 20; ++i) {
        if (spawn("/bin/badelf") != -SEYRIX_ERR_NOEXEC) { return 97; }
    }
    (void)puts("Phase8E failed-load process slots recovered while parent alive");
    int64_t fd = open("/test/readme.txt"); char buffer[64];
    if (fd < 0) { return 95; }
    int64_t n = read(fd,buffer,sizeof(buffer));
    const char expected[] = "Read-only native file I/O works.\n";
    if (close(fd) || n != (int64_t)(sizeof(expected)-1) || strncmp(buffer,expected,sizeof(expected)-1)) { return 96; }
    (void)puts("Phase8E VFS runtime read and close verified");
    return 0;
}
