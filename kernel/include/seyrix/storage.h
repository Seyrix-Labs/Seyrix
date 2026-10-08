#ifndef SEYRIX_STORAGE_H
#define SEYRIX_STORAGE_H
#include <stdbool.h>
void storage_report(void);
bool storage_readtest(void);
#if defined(SEYRIX_PHASE7D) || defined(SEYRIX_PHYSICAL_WRITE)
#include <seyrix/block.h>
bool storage_write_scratch(struct block_device *,uint64_t,uint32_t);
#endif
#ifdef SEYRIX_PHASE7D
void storage_writetest(void);
#endif
#endif
