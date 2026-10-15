#ifndef SEYRIX_MBR_H
#define SEYRIX_MBR_H
#include <seyrix/block.h>
#define MBR_PARTITIONS 4u
struct mbr_partition {
    uint64_t first, blocks;
    uint8_t index, type;
};
struct mbr_table {
    unsigned int count;
    struct mbr_partition partitions[MBR_PARTITIONS];
};
enum mbr_result { MBR_NONE, MBR_OK, MBR_INVALID, MBR_UNSUPPORTED, MBR_IO, MBR_LIMIT };
enum mbr_result mbr_parse(const uint8_t *, size_t, uint32_t, uint64_t, struct mbr_table *);
enum mbr_result mbr_scan(struct block_device *, struct mbr_table *);
enum mbr_result mbr_publish(struct block_device *, const struct mbr_table *);
#endif
