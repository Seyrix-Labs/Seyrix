#include <seyrix/nvme.h>
#include <seyrix/panic.h>
#include <seyrix/log.h>
#include <seyrix/dma.h>
#include <seyrix/memory.h>
static uint8_t buffer[NVME_TRANSFER+4097];
static void check_pattern(struct block_device *d,uint64_t lba,uint32_t count)
{
    size_t bytes=(size_t)count*d->sector_size;
    if (block_read(d,lba,count,buffer+1,bytes)!=BLOCK_OK) { kernel_panic("Storage pattern read"); }
    uint64_t absolute=lba+(d->parent ? d->first : 0);
    for (size_t i=0;i<bytes;++i) {
        uint8_t expected=(uint8_t)((absolute+i/d->sector_size)*17+(i%d->sector_size)*13+0x53);
        if (buffer[i+1]!=expected) { log_hex("Storage mismatch byte: ",i); kernel_panic("Storage pattern mismatch"); }
    }
}
void storage_self_test(void)
{
    unsigned int disks=0,partitions=0;
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *d=block_at(i); if (!d) { continue; }
        if (!d->parent) {
            ++disks;
            bool writable=d->writable,flushable=d->flushable;
            d->writable=false; d->flushable=false;
            if (block_read(d,d->blocks,1,buffer,d->sector_size)!=BLOCK_RANGE ||
                block_read(d,UINT64_MAX,1,buffer,d->sector_size)!=BLOCK_RANGE ||
                block_read(d,0,0,buffer,0)!=BLOCK_INVALID ||
                block_read(d,0,1,buffer,d->sector_size-1)!=BLOCK_INVALID ||
                block_read(d,64,NVME_TRANSFER/d->sector_size+1,buffer,NVME_TRANSFER+d->sector_size)!=BLOCK_INVALID ||
                block_write(d,64,1,buffer,d->sector_size)!=BLOCK_UNSUPPORTED || block_flush(d)!=BLOCK_UNSUPPORTED) { kernel_panic("Block negative contract"); }
            d->writable=writable; d->flushable=flushable;
            check_pattern(d,64,1); check_pattern(d,64,8192/d->sector_size); check_pattern(d,64,NVME_TRANSFER/d->sector_size);
            static const char marker[]="Seyrix Phase 7A read-only NVMe fixture\n";
            if (block_read(d,500,1,buffer,d->sector_size)!=BLOCK_OK || memcmp(buffer,marker,sizeof(marker)-1)) { kernel_panic("Storage text marker"); }
        } else {
            ++partitions;
            check_pattern(d,0,1); check_pattern(d,d->blocks-1,1);
            check_pattern(d,0,32768/d->sector_size);
            for (unsigned int j=0;j<32;++j) { check_pattern(d,0,16384/d->sector_size); }
            if (block_read(d,d->blocks-1,2,buffer,2*d->sector_size)!=BLOCK_RANGE) { kernel_panic("Partition escape"); }
        }
    }
    if (!disks || partitions!=2*disks) { kernel_panic("Storage device/partition discovery"); }
    log_hex("Phase7A namespaces: ",disks); log_hex("Phase7A partitions: ",partitions);
    log_text("PASS: Phase7A PRP1, PRP2, PRP list, unaligned caller bounce, partition boundaries and repeated read stress.\n");
    log_hex("Phase7A DMA live pages: ",dma_live_pages()); log_hex("Phase7A DMA quarantined pages: ",dma_quarantined_pages());
}
