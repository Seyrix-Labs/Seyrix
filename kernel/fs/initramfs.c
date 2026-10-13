#include <seyrix/initramfs.h>
#include <seyrix/abi.h>
/* SXR1: LE u32 magic, count; count records: path[128], u64 offset,
 * u64 size, u32 type (0 regular, 1 directory), u32 reserved. Packed data
 * immediately follows records. Entries and data must be contiguous. */
struct record { char path[128]; uint64_t offset, size; uint32_t type, reserved; } __attribute__((packed));
struct header { uint32_t magic, count; } __attribute__((packed));
static struct vnode nodes[INITRAMFS_ENTRIES];
static const struct record *records;
static unsigned int count;
static bool equal(const char *a, const char *b)
{
    for (unsigned int i = 0; i < VFS_PATH_MAX; ++i) { if (a[i] != b[i]) { return false; } if (!a[i]) { return true; } }
    return false;
}
bool initramfs_validate(const void *image, size_t size)
{
    if (!image || size < sizeof(struct header)) { return false; }
    const struct header *h = image;
    if (h->magic != UINT32_C(0x31525853) || !h->count || h->count > INITRAMFS_ENTRIES ||
        size < sizeof(*h) + h->count * sizeof(struct record)) { return false; }
    const struct record *r = (const struct record *)((const unsigned char *)image + sizeof(*h));
    uint64_t next = sizeof(*h) + h->count * sizeof(*r);
    for (unsigned int i = 0; i < h->count; ++i) {
        if (vfs_path(r[i].path) || r[i].type > 1 || r[i].reserved ||
            r[i].offset != next || next > size || r[i].size > size - next ||
            r[i].size > INT64_MAX || (r[i].type && r[i].size)) { return false; }
        unsigned int end = 0;
        while (end < sizeof(r[i].path) && r[i].path[end]) { ++end; }
        for (unsigned int z = end; z < sizeof(r[i].path); ++z) { if (r[i].path[z]) { return false; } }
        for (unsigned int j = 0; j < i; ++j) { if (equal(r[i].path, r[j].path)) { return false; } }
        /* Every non-root parent must be an explicit earlier directory. */
        for (unsigned int k = 1; k < end; ++k) {
            if (r[i].path[k] != '/') { continue; }
            char parent[VFS_PATH_MAX] = {0};
            for (unsigned int z = 0; z < k; ++z) { parent[z] = r[i].path[z]; }
            bool found = false;
            for (unsigned int j = 0; j < i; ++j) { if (r[j].type == 1 && equal(parent, r[j].path)) { found = true; } }
            if (!found) { return false; }
        }
        if (equal(r[i].path, "/")) { return false; }
        next += r[i].size;
    }
    return next == size;
}
static int lookup(const char *path, const struct vnode **out);
static int64_t read_node(const struct vnode *node, uint64_t offset, void *buffer, size_t size);
static int enumerate(const struct vnode *, uint64_t, struct seyrix_dirent *);
static bool executable(const struct vnode *node)
{
    for (unsigned int i = 0; i < count; ++i) {
        if (node == &nodes[i] && !nodes[i].directory) {
            const char *path = records[i].path;
            return !(path[0]=='/' && path[1]=='t' && path[2]=='e' && path[3]=='s' && path[4]=='t' && path[5]=='/');
        }
    }
    return false;
}
#ifdef SEYRIX_PHASE8A
bool initramfs_fixture_admin(const struct vnode *node)
{
    for (unsigned int i = 0; i < count; ++i) {
        if (node == &nodes[i] && !nodes[i].directory && equal(records[i].path, "/bin/sxfstest")) { return true; }
    }
    return false;
}
#endif
static const struct filesystem driver = {.lookup=lookup,.read=read_node,.readdir=enumerate,.executable=executable};
static const struct vnode root_node = {&driver, 0, 0, true};
static int lookup(const char *path, const struct vnode **out)
{
    if (equal(path, "/")) { *out = &root_node; return 0; }
    for (unsigned int i = 0; i < count; ++i) { if (equal(path, records[i].path)) { *out = &nodes[i]; return 0; } }
    /* Distinguish an existing regular-file prefix. */
    for (unsigned int i = 1; path[i]; ++i) {
        if (path[i] != '/') { continue; }
        char parent[VFS_PATH_MAX] = {0};
        for (unsigned int j = 0; j < i; ++j) { parent[j] = path[j]; }
        for (unsigned int j = 0; j < count; ++j) { if (!nodes[j].directory && equal(parent, records[j].path)) { return -SEYRIX_ERR_NOTDIR; } }
    }
    return -SEYRIX_ERR_NOENT;
}
static int64_t read_node(const struct vnode *node, uint64_t offset, void *buffer, size_t size)
{
    if (offset >= node->size) { return 0; }
    if (size > node->size - offset) { size = (size_t)(node->size - offset); }
    for (size_t i = 0; i < size; ++i) { ((unsigned char *)buffer)[i] = ((const unsigned char *)node->data)[offset + i]; }
    return (int64_t)size;
}
bool initramfs_mount(const void *image, size_t size)
{
    if (records || !initramfs_validate(image, size)) { return false; }
    const struct header *h = image;
    if (vfs_mount(&driver)) { return false; }
    records = (const struct record *)((const unsigned char *)image + sizeof(*h)); count = h->count;
    for (unsigned int i = 0; i < count; ++i) { nodes[i] = (struct vnode){&driver, (const unsigned char *)image + records[i].offset, records[i].size, records[i].type == 1}; }
    return true;
}
static int enumerate(const struct vnode *node, uint64_t offset, struct seyrix_dirent *out)
{
    const char *parent = "/";
    for (unsigned int i = 0; i < count; ++i) { if (node == &nodes[i]) { parent = records[i].path; break; } }
    unsigned int prefix = 0;
    while (parent[prefix]) { ++prefix; }
    uint64_t found = 0;
    for (unsigned int i = 0; i < count; ++i) {
        const char *path = records[i].path; unsigned int j = 0;
        while (j < prefix && path[j] == parent[j]) { ++j; }
        if (j != prefix) { continue; }
        if (prefix != 1) { if (path[j++] != '/') { continue; } }
        unsigned int start = j;
        while (path[j] && path[j] != '/') { ++j; }
        if (path[j] || j == start) { continue; }
        if (found++ != offset) { continue; }
        *out = (struct seyrix_dirent){.size=nodes[i].size,.type=nodes[i].directory ? 1u : 0u};
        for (unsigned int k = 0; k < j-start; ++k) { out->name[k] = path[start+k]; }
        return 1;
    }
    return 0;
}
