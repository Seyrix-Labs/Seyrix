#include <seyrix/vfs.h>
#include <seyrix/abi.h>
#include <seyrix/panic.h>
static const struct filesystem *root;
static struct file files[VFS_FILES];
int vfs_path(const char *p)
{
    if (!p || p[0] != '/') { return -SEYRIX_ERR_INVAL; }
    unsigned int start = 1;
    for (unsigned int i = 1; i < VFS_PATH_MAX; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (!c || c == '/') {
            unsigned int n = i - start;
            if ((!n && (i != 1 || c)) || (n == 1 && p[start] == '.') ||
                (n == 2 && p[start] == '.' && p[start + 1] == '.')) { return -SEYRIX_ERR_INVAL; }
            if (!c) { return 0; }
            start = i + 1;
        } else if (c < 33 || c > 126 || c == '\\') { return -SEYRIX_ERR_INVAL; }
    }
    return -SEYRIX_ERR_NAMETOOLONG;
}
int vfs_mount(const struct filesystem *fs)
{
    if (root || !fs || !fs->lookup || !fs->read) { return -SEYRIX_ERR_INVAL; }
    root = fs; return 0;
}
int vfs_open(const char *path, struct file **out)
{
    int error = vfs_path(path);
    if (error) { return error; }
    if (!root || !out) { return -SEYRIX_ERR_INVAL; }
    const struct vnode *node = 0;
    error = root->lookup(path, &node);
    if (error) { return error; }
    if (node->directory) { return -SEYRIX_ERR_ISDIR; }
    for (unsigned int i = 0; i < VFS_FILES; ++i) {
        if (!files[i].used) { files[i] = (struct file){node, 0, true}; *out = &files[i]; return 0; }
    }
    return -SEYRIX_ERR_MFILE;
}
void vfs_close(struct file *f)
{
    uintptr_t address = (uintptr_t)f, base = (uintptr_t)files;
    if (address < base || address - base >= sizeof(files) || (address - base) % sizeof(*f) || !f->used) { kernel_panic("VFS close ownership"); }
    *f = (struct file){0};
}
int64_t vfs_read_at(struct file *f, uint64_t offset, void *buffer, size_t size)
{
    if (!f || !f->used || (!buffer && size)) { return -SEYRIX_ERR_INVAL; }
    if (f->node->directory) { return -SEYRIX_ERR_ISDIR; }
    return f->node->fs->read(f->node, offset, buffer, size);
}
int64_t vfs_seek(struct file *f, int64_t offset, unsigned int whence)
{
    if (!f || !f->used || whence > 2) { return -SEYRIX_ERR_INVAL; }
    uint64_t base = whence == 0 ? 0 : whence == 1 ? f->offset : f->node->size;
    uint64_t result;
    if (offset < 0) {
        uint64_t magnitude = (uint64_t)(-(offset + 1)) + 1;
        if (magnitude > base) { return -SEYRIX_ERR_INVAL; }
        result = base - magnitude;
    } else {
        if ((uint64_t)offset > INT64_MAX - base) { return -SEYRIX_ERR_OVERFLOW; }
        result = base + (uint64_t)offset;
    }
    if (result > f->node->size) { return -SEYRIX_ERR_INVAL; }
    f->offset = result; return (int64_t)result;
}
unsigned int vfs_open_count(void)
{
    unsigned int count = 0;
    for (unsigned int i = 0; i < VFS_FILES; ++i) { count += files[i].used; }
    return count;
}
int vfs_opendir(const char *path, struct file **out)
{
    int error = vfs_path(path); const struct vnode *node = 0;
    if (error) { return error; }
    if (!root || !out) { return -SEYRIX_ERR_INVAL; }
    error = root->lookup(path, &node);
    if (error) { return error; }
    if (!node->directory) { return -SEYRIX_ERR_NOTDIR; }
    for (unsigned int i = 0; i < VFS_FILES; ++i) {
        if (!files[i].used) { files[i] = (struct file){node,0,true}; *out = &files[i]; return 0; }
    }
    return -SEYRIX_ERR_MFILE;
}
int vfs_readdir(struct file *f, struct seyrix_dirent *entry)
{
    if (!f || !f->used) { return -SEYRIX_ERR_BADF; }
    if (!f->node->directory) { return -SEYRIX_ERR_NOTDIR; }
    if (!f->node->fs->readdir) { return -SEYRIX_ERR_NOSYS; }
    return f->node->fs->readdir(f->node,f->offset,entry);
}
