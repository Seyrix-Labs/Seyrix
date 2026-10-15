#ifndef SEYRIX_PHYSICAL_RUN_H
#define SEYRIX_PHYSICAL_RUN_H
#include <seyrix/block.h>
/* All bytes explicitly encoded; no pointer, native padding or disk number in a receipt. */
struct run_record { uint8_t nonce[16],image[32],identity[32],layout[32],baseline[32],payload[32],seal[32]; };
struct run_sha { uint32_t h[8]; uint64_t length; uint8_t buffer[64]; size_t used; };
void run_sha_init(struct run_sha *);
void run_sha_update(struct run_sha *,const void *,size_t);
void run_sha_finish(struct run_sha *,uint8_t[32]);
void run_hash(const void *,size_t,uint8_t[32]);
bool run_hex_parse(const char *,size_t,uint8_t *,size_t);
void run_hex_print(const uint8_t *,size_t,char *);
void run_identity_hash(uint16_t,uint16_t,uint32_t,uint8_t[32]);
void run_record_pattern(const struct run_record *,uint8_t[4096]);
bool run_record_verify(const struct run_record *,const uint8_t[16],const uint8_t[32],const uint8_t[32],const uint8_t[4096]);
#ifndef SEYRIX_4K_RUNBOUND_VERIFY
bool run_begin(struct block_device *,const struct run_record *,uint64_t,uint64_t);
bool run_reserve(const uint8_t[32],uint64_t);
bool run_approve(const uint8_t[32],uint64_t);
bool run_authorized(struct block_device *,uint64_t);
bool run_take_write(struct block_device *,uint64_t,uint32_t,size_t,uint64_t);
void run_write_result(enum block_result);
bool run_take_flush(struct block_device *);
void run_flush_result(enum block_result);
bool run_read_gate(struct block_device *,uint64_t,uint32_t,size_t);
void run_read_result(enum block_result,const void *,size_t);
bool run_submit_gate(struct block_device *,uint8_t);
bool run_matches_clearance(const uint8_t[32],const uint8_t[32],const uint8_t[32],uint64_t);
void run_abort(void);
void run_token(uint8_t[32]);
bool run_active_pattern(uint8_t[4096]);
bool run_commit(struct run_record *);
#endif
#endif
