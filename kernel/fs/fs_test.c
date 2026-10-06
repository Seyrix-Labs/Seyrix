#include <seyrix/initramfs.h>
#include <seyrix/fd.h>
#include <seyrix/pmm.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
struct test_record { char path[128]; uint64_t offset, size; uint32_t type, reserved; } __attribute__((packed));
struct fixture { uint32_t magic, count; struct test_record records[2]; unsigned char data[2]; } __attribute__((packed));
static void reject(const struct fixture *f, size_t size)
{
    if (initramfs_validate(f, size)) { kernel_panic("Archive negative accepted"); }
}
void filesystem_self_test(void)
{
    struct fixture good = {.magic=UINT32_C(0x31525853), .count=2,
        .records={{.path="/a",.offset=312,.size=1}, {.path="/b",.offset=313,.size=1}}, .data={42,43}};
    if (!initramfs_validate(&good, sizeof(good))) { kernel_panic("Archive fixture"); }
    struct fixture bad = good; bad.magic = 0; reject(&bad, sizeof(bad));
    reject(&good, 7); reject(&good, sizeof(good) - 1); reject(&good, 311);
    bad = good; bad.records[0].size = UINT64_MAX; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].path[1] = '.'; bad.records[0].path[2] = '.'; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].type = 2; reject(&bad, sizeof(bad));
    bad = good; bad.records[1].offset = 312; reject(&bad, sizeof(bad));
    bad = good; bad.records[1].offset = UINT64_MAX; reject(&bad, sizeof(bad));
    bad = good; bad.records[1].path[1] = 'a'; reject(&bad, sizeof(bad));
    bad = good; for (unsigned int i = 0; i < 128; ++i) { bad.records[0].path[i] = 'a'; } reject(&bad, sizeof(bad));
    bad = good; bad.records[0].reserved = 1; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].path[0] = 'a'; reject(&bad, sizeof(bad));
    bad = good; bad.count = INITRAMFS_ENTRIES + 1; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].type = 1; reject(&bad, sizeof(bad));
    bad = good; bad.count = 0; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].path[1] = 0; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].path[3] = 'x'; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].path[2] = '/'; reject(&bad, sizeof(bad));
    bad = good; bad.records[0].path[2] = '/'; bad.records[0].path[3] = 'x'; reject(&bad, sizeof(bad));
    log_text("PASS: Phase5B archive header, truncation, sizes, traversal, type, overlap, bounds and duplicate rejection.\n");
    struct file *handles[VFS_FILES];
    for (unsigned int i = 0; i < VFS_FILES; ++i) { if (vfs_open("/etc/seyrix-release", &handles[i])) { kernel_panic("VFS pool setup"); } }
    struct file *extra = 0;
    if (vfs_open_count() != VFS_FILES || vfs_open("/etc/seyrix-release", &extra) != -SEYRIX_ERR_MFILE) { kernel_panic("VFS pool exhaustion"); }
    for (unsigned int i = 0; i < VFS_FILES; ++i) { vfs_close(handles[i]); }
    uint64_t baseline = pmm_free_count();
    struct process *a = process_create(), *b = process_create();
    if (!a || !b || fd_open(a, "/etc/seyrix-release") != 3 || fd_get(b, 3) || fd_close(b, 3) != -SEYRIX_ERR_BADF || fd_open(b, "/test/readme.txt") != 3 || fd_get(a, 3) == fd_get(b, 3)) { kernel_panic("Descriptor isolation"); }
    process_terminate(a); process_terminate(b); process_reap();
    if (vfs_open_count() || pmm_free_count() != baseline) { kernel_panic("Descriptor cleanup recovery"); }
    log_text("PASS: Phase5B handle pool exhaustion, descriptor isolation and process cleanup with exact recovery.\n");
}
