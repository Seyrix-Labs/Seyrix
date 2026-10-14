#ifndef SEYRIX_GPT_H
#define SEYRIX_GPT_H
#include <seyrix/block.h>
#define GPT_PARTITIONS 16u
struct gpt_partition { uint8_t type[16], guid[16]; uint64_t first,last; char name[145]; unsigned int index; };
struct gpt_table { struct gpt_partition partitions[GPT_PARTITIONS]; unsigned int count; };
enum gpt_result { GPT_OK, GPT_NONE, GPT_INVALID, GPT_IO, GPT_LIMIT };
uint32_t gpt_crc32(const void *,size_t);
/* Validate entire primary and backup metadata before publishing any children. */
enum gpt_result gpt_scan(struct block_device *,struct gpt_table *);
/* Structural GPT clearance only; does not authorize writes or certify free space. */
enum gpt_result gpt_scratch_audit(struct block_device *,uint64_t,uint32_t,struct gpt_table *);
/* Positive evidence only: zero/absent signatures never establishes ownership.
 * Reads scratch, first 16 sectors, last 256 sectors and first 8 of each partition.
 * Limited to structurally clear, 512-byte root devices and at most 32 scratch sectors. */
#define GPT_SIGNATURE_FS 1u
#define GPT_SIGNATURE_RAID 2u
#define GPT_SIGNATURE_LVM 4u
struct gpt_scratch_evidence { uint32_t signatures; bool scratch_nonzero; };
uint32_t gpt_storage_signatures(const uint8_t *,size_t);
enum gpt_result gpt_scratch_inspect(struct block_device *,uint64_t,uint32_t,struct gpt_table *,struct gpt_scratch_evidence *);
#if defined(SEYRIX_4K_RUNBOUND) || defined(SEYRIX_4K_RUNBOUND_VERIFY)
enum gpt_result gpt_scratch_fingerprint(struct block_device *,uint64_t,uint32_t,uint8_t[32]);
#endif
enum gpt_result gpt_publish(struct block_device *,const struct gpt_table *);
#endif
