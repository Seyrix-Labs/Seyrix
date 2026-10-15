#include <seyrix/physical_acceptance.h>
#include <seyrix/memory.h>
static uint8_t bytes[4096];
static unsigned int reads;
static void report(const char *s,uint64_t v) { (void)s; (void)v; }
uint32_t gpt_crc32(const void *p,size_t n) { (void)p; (void)n; return 0; }
enum block_result block_read(struct block_device *d,uint64_t l,uint32_t n,void *p,size_t z)
{ (void)d; ++reads; if (l!=ACCEPTANCE_FIRST || n!=8 || z!=4096) { return BLOCK_RANGE; } memcpy(p,bytes,z); return BLOCK_OK; }
__declspec(dllexport) int verify_contract(void)
{ struct block_device d={.sector_size=512,.blocks=ACCEPTANCE_BLOCKS}; acceptance_pattern(bytes,4096);
  if (!acceptance_verify(&d,report) || reads!=1) { return 1; }
  for (unsigned int i=0;i<4096;++i) { bytes[i]^=1; if (acceptance_verify(&d,report)) { return 2; } bytes[i]^=1; }
  d.offline=true; unsigned int before=reads; if (acceptance_verify(&d,report) || reads!=before) { return 3; } return 0; }
