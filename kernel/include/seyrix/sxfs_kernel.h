#ifndef SEYRIX_SXFS_KERNEL_H
#define SEYRIX_SXFS_KERNEL_H
#include <seyrix/vfs.h>
#include <seyrix/block.h>
int sxfs_prepare(struct block_device *,bool,const struct filesystem **);
bool sxfs_power_ready(void);
#ifdef SEYRIX_FS_FIXTURE
void sxfs_inject(unsigned int,unsigned int);
unsigned int sxfs_events(void);
#endif
#endif
