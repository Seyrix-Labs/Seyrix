#include <seyrix/block.h>
#include <seyrix/sync.h>
/* Single-threaded host fixture: model the IRQ critical sections used by the
 * production block synchronization layer without privileged instructions. */
static bool interrupts_enabled=true;
irq_state arch_irq_save(void)
{ irq_state f=interrupts_enabled ? 0x200 : 0; interrupts_enabled=false; return f; }
void arch_irq_restore(irq_state f) { interrupts_enabled=(f&0x200)!=0; }
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
static unsigned int writes,flushes;
static enum block_result read_stub(void *c,uint64_t l,uint32_t n,void *b,size_t z)
{ (void)c; (void)l; (void)n; (void)b; (void)z; return BLOCK_OK; }
static enum block_result write_stub(void *c,uint64_t l,uint32_t n,const void *b,size_t z)
{ (void)c; (void)l; (void)n; (void)b; (void)z; ++writes; return BLOCK_OK; }
static enum block_result flush_stub(void *c) { (void)c; ++flushes; return BLOCK_OK; }
__declspec(dllexport) int physical_block_contract(void)
{
    struct block_device *target=block_register("renamed",512,468862128,read_stub,0);
    struct block_device *protected=block_register("protected",512,468862128,read_stub,0);
    CHECK(target && protected && block_set_writable(target,write_stub,flush_stub) && block_set_writable(protected,write_stub,flush_stub));
    unsigned char buffer[4096]={0};
    CHECK(block_write(target,468861000,1,buffer,512)==BLOCK_UNSUPPORTED);
    CHECK(block_flush(target)==BLOCK_UNSUPPORTED && !writes && !flushes);
    CHECK(!block_physical_authorize(target)); CHECK(block_retain(target)); CHECK(block_physical_authorize(target));
    CHECK(block_write(protected,468861000,1,buffer,512)==BLOCK_UNSUPPORTED);
    CHECK(block_flush(protected)==BLOCK_UNSUPPORTED && !writes && !flushes);
    CHECK(block_write(target,468860999,1,buffer,512)==BLOCK_RANGE);
    CHECK(block_write(target,468861032,1,buffer,512)==BLOCK_RANGE);
    CHECK(block_write(target,468861031,2,buffer,1024)==BLOCK_RANGE);
    CHECK(block_write(target,UINT64_MAX,1,buffer,512)==BLOCK_RANGE);
    CHECK(block_write(target,468861000,0,buffer,0)==BLOCK_RANGE && !writes);
    struct block_device *child=block_partition(target,"partition",468861000,32); CHECK(child);
    CHECK(block_write(child,0,1,buffer,512)==BLOCK_UNSUPPORTED && block_flush(child)==BLOCK_UNSUPPORTED);
    CHECK(block_write(target,468861000,1,buffer,512)==BLOCK_RANGE);
    CHECK(block_write(target,468861000,9,buffer,4096)==BLOCK_RANGE);
    CHECK(block_write(target,468861001,8,buffer,4096)==BLOCK_RANGE);
    CHECK(block_write(target,468861000,8,buffer,4096)==BLOCK_OK && writes==1);
    CHECK(block_flush(target)==BLOCK_OK && flushes==1);
    block_physical_disarm();
    CHECK(block_write(target,468861000,1,buffer,512)==BLOCK_UNSUPPORTED && block_flush(target)==BLOCK_UNSUPPORTED);
    CHECK(writes==1 && flushes==1); return 0;
}
