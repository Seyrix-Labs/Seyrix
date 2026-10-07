#ifndef SEYRIX_FAT32_H
#define SEYRIX_FAT32_H
#include <seyrix/vfs.h>
#include <seyrix/block.h>
int fat32_prepare(struct block_device *, const struct filesystem **);
void fat32_release(void);
#endif
