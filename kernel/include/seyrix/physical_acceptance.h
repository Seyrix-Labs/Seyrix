#ifndef SEYRIX_PHYSICAL_ACCEPTANCE_H
#define SEYRIX_PHYSICAL_ACCEPTANCE_H
#include <seyrix/block.h>
/* One-purpose compiled grant. Changing any field requires a new reviewed build.
 * No grant to ordinary filesystem operations; boot starts disarmed. */
#if defined(SEYRIX_PATRIOT_4K) || defined(SEYRIX_PATRIOT_4K_VERIFY)
#if defined(SEYRIX_4K_RUNBOUND) || defined(SEYRIX_4K_RUNBOUND_VERIFY)
#define ACCEPTANCE_BUILD "7D-20261014-4K-ACT1"
#else
#define ACCEPTANCE_BUILD "7D-20261014-4K-PREP1"
#endif
#define ACCEPTANCE_TEST "patriot-4k-preparation"
#define ACCEPTANCE_LAST UINT64_C(468861007)
#define ACCEPTANCE_COUNT 8u
#define ACCEPTANCE_BYTES 4096u
#define ACCEPTANCE_DISPOSABLE 0
#define ACCEPTANCE_RESERVATION "PATRIOT-4K-20261013-PREP-v1"
#define ACCEPTANCE_SEED "PATRIOT-4K-20261013-PREP:v1"
#else
#define ACCEPTANCE_BUILD "7D-20261010-A1"
#define ACCEPTANCE_TEST "sata-persist-01"
#define ACCEPTANCE_LAST UINT64_C(468861031)
#define ACCEPTANCE_COUNT 32u
#define ACCEPTANCE_BYTES 16384u
#define ACCEPTANCE_DISPOSABLE 1
#define ACCEPTANCE_SEED ACCEPTANCE_BUILD ":" ACCEPTANCE_TEST
#endif
#ifdef SEYRIX_4K_FIXTURE
#define RUN_ARTIFACT_ROLE "SEYRIX-RUNBOUND-VIRTUAL-FIXTURE"
#else
#define RUN_ARTIFACT_ROLE "SEYRIX-RUNBOUND-REAL-SSD"
#endif
#define ACCEPTANCE_MODEL "Patriot Burst"
#ifdef SEYRIX_4K_FIXTURE
#define ACCEPTANCE_SERIAL "QEMU4K-ACTIVATION-01"
#else
#define ACCEPTANCE_SERIAL "7FEF070A0C0800285881"
#endif
#define ACCEPTANCE_CONTROLLER "0000:02:00.1"
#define ACCEPTANCE_PORT 4u
#define ACCEPTANCE_BLOCKS UINT64_C(468862128)
#define ACCEPTANCE_SECTOR_BYTES 512u
#define ACCEPTANCE_WWN_PRESENT 0
#define ACCEPTANCE_WWN UINT64_C(0)
#define ACCEPTANCE_FLUSH_CACHE_EXT_REQUIRED 1
#define ACCEPTANCE_MATCHING_DEVICES 1u
#define ACCEPTANCE_FIRST UINT64_C(468861000)
#define ACCEPTANCE_OPERATIONS "IDENTIFY, READ DMA EXT, bounded WRITE DMA EXT, FLUSH CACHE EXT; no restoration"
typedef void (*acceptance_report_fn)(const char *,uint64_t);
typedef bool (*acceptance_recheck_fn)(struct block_device *);
bool acceptance_bounds(uint64_t,uint32_t);
void acceptance_pattern(uint8_t *,size_t);
uint32_t acceptance_checksum(const void *,size_t);
bool acceptance_gpt_marker(const uint8_t *,size_t);
bool acceptance_verify(struct block_device *,acceptance_report_fn);
bool acceptance_execute(struct block_device *,acceptance_recheck_fn,acceptance_report_fn);
#endif
