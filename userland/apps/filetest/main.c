#include <seyrix/syscall.h>
#include <stddef.h>
static int64_t call(uint64_t n, uint64_t a, uint64_t b, uint64_t c) { return seyrix_syscall6(n, a, b, c, 0, 0, 0); }
static void assertion(int condition, unsigned int line)
{
    if (!condition) { (void)call(SEYRIX_SYS_EXIT, line, 0, 0); for (;;) { __asm__ volatile("ud2"); } }
}
#define check(condition) assertion((condition), __LINE__)
static int64_t open_path(const char *p) { return call(SEYRIX_SYS_OPEN, (uint64_t)p, 0, 0); }
static int64_t read_file(int64_t fd, void *p, uint64_t n) { return call(SEYRIX_SYS_READ, (uint64_t)fd, (uint64_t)p, n); }
int main(void)
{
    static char pages[8192] __attribute__((aligned(4096)));
    char long_path[128];
    static const char release[] = "Seyrix Phase 5B\n";
    static const char readme[] = "Read-only native file I/O works.\n";
    char buffer[64], second[64];
    check(seyrix_syscall0(SEYRIX_SYS_GETPID) > 0);
    check(open_path("/") == -SEYRIX_ERR_ISDIR);
    check(open_path("/etc") == -SEYRIX_ERR_ISDIR);
    check(open_path("/missing") == -SEYRIX_ERR_NOENT);
    check(open_path("") == -SEYRIX_ERR_INVAL);
    check(open_path("etc/seyrix-release") == -SEYRIX_ERR_INVAL);
    check(call(SEYRIX_SYS_CLOSE, (uint64_t)open_path("/etc//seyrix-release"), 0, 0) == 0);
    check(call(SEYRIX_SYS_CLOSE, (uint64_t)open_path("/etc/../bin/hello"), 0, 0) == 0);
    check(call(SEYRIX_SYS_CLOSE, (uint64_t)open_path("/etc/./seyrix-release"), 0, 0) == 0);
    check(open_path("/etc/") == -SEYRIX_ERR_ISDIR);
    check(open_path("/etc/seyrix-release/child") == -SEYRIX_ERR_NOTDIR);
    long_path[0] = '/'; for (unsigned int i = 1; i < sizeof(long_path); ++i) { long_path[i] = 'a'; }
    check(open_path(long_path) == -SEYRIX_ERR_NAMETOOLONG);
    pages[8191] = '/'; check(open_path(&pages[8191]) == -SEYRIX_ERR_FAULT);
    check(open_path((const char *)UINT64_C(0xffffffff80000000)) == -SEYRIX_ERR_FAULT);
    check(call(SEYRIX_SYS_OPEN, (uint64_t)release, 1, 0) == -SEYRIX_ERR_ROFS);
    int64_t fd = open_path("/etc/seyrix-release"); check(fd == 3);
    check(read_file(fd, 0, 0) == 0);
    check(read_file(fd, buffer, sizeof(buffer)) == sizeof(release) - 1);
    for (unsigned int i = 0; i < sizeof(release) - 1; ++i) { check(buffer[i] == release[i]); }
    check(call(SEYRIX_SYS_WRITE_DEBUG, (uint64_t)buffer, sizeof(release) - 1, 0) == sizeof(release) - 1);
    check(read_file(fd, buffer, sizeof(buffer)) == 0);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 0, 0) == 0);
    check(read_file(fd, second, sizeof(second)) == sizeof(release) - 1);
    for (unsigned int i = 0; i < sizeof(release) - 1; ++i) { check(second[i] == buffer[i]); }
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 0, 0) == 0);
    check(read_file(fd, &pages[4090], 32) == sizeof(release) - 1);
    for (unsigned int i = 0; i < sizeof(release) - 1; ++i) { check(pages[4090 + i] == release[i]); }
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 0, 0) == 0);
    check(read_file(fd, &pages[8191], 2) == -SEYRIX_ERR_FAULT);
    check(read_file(fd, (void *)release, 1) == -SEYRIX_ERR_FAULT);
    check(read_file(fd, (void *)UINT64_C(0xffffffff80000000), 1) == -SEYRIX_ERR_FAULT);
    check(read_file(fd, (void *)(UINT64_MAX - 1), 4) == -SEYRIX_ERR_FAULT);
    check(read_file(fd, buffer, UINT64_MAX) == -SEYRIX_ERR_FAULT);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 0, 1) == 0);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 3, 1) == 3);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, (uint64_t)-1, 2) == sizeof(release) - 2);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, (uint64_t)-100, 1) == -SEYRIX_ERR_INVAL);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, (uint64_t)INT64_MIN, 2) == -SEYRIX_ERR_INVAL);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, INT64_MAX, 1) == -SEYRIX_ERR_OVERFLOW);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 0, UINT64_MAX) == -SEYRIX_ERR_INVAL);
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 0, 1) == sizeof(release) - 2);
    int64_t independent = open_path("/etc/seyrix-release"); check(independent == 4);
    check(read_file(independent, buffer, 1) == 1 && buffer[0] == 'S');
    check(call(SEYRIX_SYS_SEEK, (uint64_t)fd, 0, 1) == sizeof(release) - 2);
    check(call(SEYRIX_SYS_CLOSE, (uint64_t)independent, 0, 0) == 0);
    check(call(SEYRIX_SYS_CLOSE, (uint64_t)fd, 0, 0) == 0);
    check(call(SEYRIX_SYS_CLOSE, (uint64_t)fd, 0, 0) == -SEYRIX_ERR_BADF);
    check(read_file(fd, buffer, 1) == -SEYRIX_ERR_BADF);
    check(read_file(SEYRIX_FD_LIMIT, buffer, 1) == -SEYRIX_ERR_BADF);
    check(read_file(-1, buffer, 1) == -SEYRIX_ERR_BADF);
    fd = open_path("/test/readme.txt"); check(fd == 3);
    size_t total = 0; int64_t n;
    while ((n = read_file(fd, buffer, 3)) > 0) {
        check(total + (size_t)n <= sizeof(readme) - 1);
        for (int64_t i = 0; i < n; ++i) { check(buffer[i] == readme[total + (size_t)i]); }
        total += (size_t)n;
    }
    check(n == 0 && total == sizeof(readme) - 1); check(read_file(fd, buffer, 3) == 0);
    check(call(SEYRIX_SYS_CLOSE, (uint64_t)fd, 0, 0) == 0);
    for (unsigned int cycle = 0; cycle < 100; ++cycle) {
        fd = open_path("/etc/seyrix-release"); check(fd == 3);
        check(read_file(fd, buffer, sizeof(buffer)) == sizeof(release) - 1);
        check(call(SEYRIX_SYS_CLOSE, (uint64_t)fd, 0, 0) == 0);
    }
    for (unsigned int i = 3; i < SEYRIX_FD_LIMIT; ++i) { check(open_path("/etc/seyrix-release") == (int64_t)i); }
    check(open_path("/etc/seyrix-release") == -SEYRIX_ERR_MFILE);
    check(call(SEYRIX_SYS_CLOSE, 7, 0, 0) == 0); check(open_path("/test/readme.txt") == 7);
    static const char success[] = "Phase5B contents, pointers, descriptors, seeks, exhaustion and leaked-exit assertions passed";
    check(call(SEYRIX_SYS_WRITE_DEBUG, (uint64_t)success, sizeof(success) - 1, 0) == sizeof(success) - 1);
    /* Deliberately leave all 29 descriptors open for process reap. */
    (void)call(SEYRIX_SYS_EXIT, 0, 0, 0);
    for (;;) { __asm__ volatile("ud2"); }
}

