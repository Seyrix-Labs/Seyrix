#ifndef SEYRIX_NVME_H
#define SEYRIX_NVME_H
#include <seyrix/block.h>
#include <seyrix/shutdown.h>
#define NVME_CONTROLLERS 2u
#define NVME_NAMESPACES 8u
#define NVME_TRANSFER 131072u
struct nvme_caps { unsigned int depth,stride,timeout_ticks; bool cqr,nssrs; unsigned int ams,css,mpsmin,mpsmax; };
struct nvme_namespace_info { uint64_t blocks,capacity; uint32_t block_size; };
bool nvme_validate_cap(uint64_t,uint32_t,struct nvme_caps *);
bool nvme_namespace_parse(const uint8_t *,struct nvme_namespace_info *);
bool nvme_prp(uint64_t,size_t,uint64_t,uint64_t *,unsigned int,uint64_t *,uint64_t *);
void nvme_init(void);
void nvme_tick(void);
struct shutdown_result nvme_shutdown(void);
#if SEYRIX_PHASE7A || SEYRIX_PHASE7C1
bool nvme_regression_retire(void);
#endif
void nvme_report(void);
bool nvme_readtest(void);
void storage_self_test(void);
#endif
