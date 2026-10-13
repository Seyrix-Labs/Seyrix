#ifndef SEYRIX_INITRAMFS_H
#define SEYRIX_INITRAMFS_H
#include <seyrix/vfs.h>
#define INITRAMFS_ENTRIES 32u
bool initramfs_validate(const void *image, size_t size);
bool initramfs_mount(const void *image, size_t size);
#ifdef SEYRIX_PHASE8A
bool initramfs_fixture_admin(const struct vnode *);
#endif
void filesystem_self_test(void);
#endif
