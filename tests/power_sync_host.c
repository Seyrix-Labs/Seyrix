#include <seyrix/block.h>
#include <seyrix/power.h>
#include <stdint.h>
#include <stddef.h>
static char output[8192];static size_t used;static enum block_result flush_result;static unsigned int flushes;
uint64_t arch_irq_save(void){return 0;}void arch_irq_restore(uint64_t f){(void)f;}uint64_t kernel_ticks(void){static uint64_t n;return ++n;}void thread_yield(void){}
void tty_write(const char*s,size_t n){if(n<=sizeof(output)-used){for(size_t i=0;i<n;++i)output[used+i]=s[i];used+=n;}}
static enum block_result read_ok(void*c,uint64_t l,uint32_t n,void*b,size_t z){(void)c;(void)l;(void)n;(void)b;(void)z;return BLOCK_OK;}
static enum block_result write_ok(void*c,uint64_t l,uint32_t n,const void*b,size_t z){(void)c;(void)l;(void)n;(void)b;(void)z;return BLOCK_OK;}
static enum block_result flush(void*c){(void)c;++flushes;return flush_result;}
static bool contains(const char*s){size_t n=0;while(s[n])++n;for(size_t i=0;i+n<=used;++i){size_t j=0;while(j<n&&output[i+j]==s[j])++j;if(j==n)return true;}return false;}
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
__declspec(dllexport) int power_sync_host_contract(void)
{
    struct block_device*ro=block_register("usb0",512,8,read_ok,0);CHECK(ro);power_storage_status();CHECK(flushes==0&&contains("disposition=skip-read-only"));CHECK(power_storage_sync()&&flushes==0&&contains("driver=unknown writable=no")&&contains("reason=read-only device"));
    struct block_device*rw=block_register("sata0",512,8,read_ok,0);CHECK(rw&&block_set_writable(rw,write_ok,flush));CHECK(block_set_durability(rw,BLOCK_DRIVER_AHCI,BLOCK_DURABILITY_FLUSH,BLOCK_OP_ATA_FLUSH_EXT));
    flush_result=BLOCK_OK;CHECK(power_storage_sync()&&flushes==0&&contains("action=skip-clean"));block_sync_thaw(rw);
    uint8_t data[512]={0};CHECK(block_write(rw,0,1,data,sizeof(data))==BLOCK_OK&&block_is_dirty(rw));CHECK(power_storage_sync()&&flushes==1&&!block_is_dirty(rw)&&contains("driver=AHCI")&&contains("operation=ATA FLUSH CACHE EXT")&&contains("result=BLOCK_OK"));block_sync_thaw(rw);
    struct block_device*unsupported=block_register("nvme0n1",512,8,read_ok,0);CHECK(unsupported&&block_set_writable(unsupported,write_ok,0));CHECK(power_storage_sync());block_sync_thaw(unsupported);block_sync_thaw(rw);
    CHECK(block_write(unsupported,0,1,data,sizeof(data))==BLOCK_OK);CHECK(!power_storage_sync()&&contains("result=BLOCK_UNSUPPORTED")&&contains("no supported flush operation"));
    unsupported->writable=false;CHECK(block_write(rw,0,1,data,sizeof(data))==BLOCK_OK);rw->offline=true;CHECK(!power_storage_sync()&&contains("result=BLOCK_OFFLINE")&&contains("device/controller is offline"));
    rw->offline=false;flush_result=BLOCK_IO;CHECK(!power_storage_sync()&&contains("result=BLOCK_IO")&&contains("flush failed"));
    flush_result=BLOCK_TIMEOUT;CHECK(!power_storage_sync()&&contains("result=BLOCK_TIMEOUT")&&contains("flush failed"));
    CHECK(rw->sync_frozen==false&&block_is_dirty(rw));
    rw->outstanding_writes=1;CHECK(!power_storage_sync()&&!rw->sync_frozen&&rw->error.result==BLOCK_TIMEOUT&&rw->error.timeout_ticks==500);rw->outstanding_writes=0;
    return 0;
}
