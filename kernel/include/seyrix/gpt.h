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
enum gpt_result gpt_publish(struct block_device *,const struct gpt_table *);
#endif
