#ifndef SEYRIX_VFS_H
#define SEYRIX_VFS_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <seyrix/abi.h>
#define VFS_PATH_MAX 128u
#define VFS_FILES 64u
struct vnode;
struct filesystem {
    int (*lookup)(const char *, const struct vnode **);
    int64_t (*read)(const struct vnode *, uint64_t, void *, size_t);
    int (*readdir)(const struct vnode *, uint64_t, struct seyrix_dirent *);
};
struct vnode { const struct filesystem *fs; const void *data; uint64_t size; bool directory; };
struct file { const struct vnode *node; uint64_t offset; bool used; struct vnode owned; };
struct block_device;
int vfs_normalize(const char *, char out[VFS_PATH_MAX]);
int vfs_register(const char *, const struct filesystem *);
int vfs_mount_block(const char *device, const char *path);
int vfs_unmount(void);
const struct filesystem *vfs_root(void);
int64_t vfs_io(int64_t (*operation)(void *), void *argument);
int vfs_path(const char *path);
int vfs_mount(const struct filesystem *fs);
int vfs_open(const char *path, struct file **out);
int vfs_opendir(const char *path, struct file **out);
int vfs_readdir(struct file *file, struct seyrix_dirent *entry);
void vfs_close(struct file *file);
int64_t vfs_read_at(struct file *file, uint64_t offset, void *buffer, size_t size);
int64_t vfs_seek(struct file *file, int64_t offset, unsigned int whence);
unsigned int vfs_open_count(void);
#endif
