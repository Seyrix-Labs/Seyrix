#include <seyrix/power.h>
#include <seyrix/block.h>
#include <seyrix/tty.h>
#include <seyrix/time.h>
#include <seyrix/scheduler.h>
#include <stdint.h>
static void text(const char*s){size_t n=0;while(s[n])++n;tty_write(s,n);}
static void number(uint64_t v){char d[20];unsigned int n=0;do{d[n++]=(char)('0'+v%10);v/=10;}while(v);while(n)tty_write(&d[--n],1);}
static const char *driver(const struct block_device*d)
{
    switch(d->driver){case BLOCK_DRIVER_AHCI:return "AHCI";case BLOCK_DRIVER_NVME:return "NVMe";
    case BLOCK_DRIVER_USB_BOT:return "USB BOT";case BLOCK_DRIVER_VIRTIO:return "VirtIO Block";default:return "unknown";}
}
static const char *operation(enum block_operation o){switch(o){case BLOCK_OP_WRITE:return "WRITE";case BLOCK_OP_FLUSH:return "FLUSH";
case BLOCK_OP_ATA_FLUSH_EXT:return "ATA FLUSH CACHE EXT";case BLOCK_OP_NVME_FLUSH:return "NVMe Flush";
case BLOCK_OP_VIRTIO_FLUSH:return "VirtIO FLUSH";case BLOCK_OP_SCSI_SYNC_CACHE10:return "SCSI SYNCHRONIZE CACHE(10)";default:return "none";}}
static const char *durability(enum block_durability d){return d==BLOCK_DURABILITY_FLUSH?"flush":d==BLOCK_DURABILITY_WRITE_THROUGH?"write-through":"unknown";}
static const char *result(enum block_result r)
{
    switch(r){case BLOCK_OK:return "BLOCK_OK";case BLOCK_INVALID:return "BLOCK_INVALID";case BLOCK_RANGE:return "BLOCK_RANGE";
    case BLOCK_UNSUPPORTED:return "BLOCK_UNSUPPORTED";case BLOCK_BUSY:return "BLOCK_BUSY";case BLOCK_IO:return "BLOCK_IO";
    case BLOCK_TIMEOUT:return "BLOCK_TIMEOUT";case BLOCK_WRITE_UNKNOWN:return "BLOCK_WRITE_UNKNOWN";case BLOCK_OFFLINE:return "BLOCK_OFFLINE";}
    return "BLOCK_UNKNOWN";
}
static const char *reason(enum block_result r)
{
    switch(r){case BLOCK_OK:return "device cache synchronized";case BLOCK_UNSUPPORTED:return "writable device has no supported flush operation";
    case BLOCK_BUSY:return "device or controller remained busy";case BLOCK_IO:return "device reported an I/O error";
    case BLOCK_TIMEOUT:return "bounded flush completion timed out";case BLOCK_WRITE_UNKNOWN:return "flush outcome is ambiguous";
    case BLOCK_OFFLINE:return "device/controller is offline";case BLOCK_INVALID:return "block registry or flush callback rejected the device";
    case BLOCK_RANGE:return "invalid range returned for a flush operation";}return "unknown block result";
}
static void identity(const struct block_device*d)
{
    text("device=");text(d->name);text(" id=");number(d->id);text(" driver=");text(driver(d));
    text(" writable=");text(d->writable?"yes":"no");text(" flush-capable=");text(d->flushable&&d->flush?"yes":"no");
    text(" state=");text(d->offline?"offline":"online");text(" durability=");text(durability(d->durability));
    text(" dirty=");text(block_is_dirty(d)?"yes":"no");text(" generation=");number(d->write_generation);
    text(" durable-generation=");number(d->durable_generation);text(" outstanding=");number(block_outstanding_writes(d));
    text(" uncertain-write=");text(d->uncertain_write?"yes":"no");
}
void power_storage_status(void)
{
    bool found=false;text("Power synchronization candidates:\n");
    for(unsigned int i=0;i<BLOCK_LIMIT;++i){struct block_device*d=block_at(i);if(!d||d->parent)continue;found=true;text("  ");identity(d);
        text(!d->writable?" disposition=skip-read-only\n":!block_is_dirty(d)?" disposition=skip-clean\n":d->offline?" disposition=refuse-offline\n":d->durability==BLOCK_DURABILITY_WRITE_THROUGH?" disposition=write-through-synchronized\n":d->durability==BLOCK_DURABILITY_FLUSH&&d->flushable&&d->flush?" disposition=flush-required\n":" disposition=refuse-unknown-durability\n");}
    if(!found)text("  none\n");
}
bool power_storage_sync(void)
{
    bool ok=true,found=false;
    /* Freeze every writable root before inspecting dirty state. This makes the
     * snapshots below a single power-transition barrier, not four races. */
    for(unsigned int i=0;i<BLOCK_LIMIT;++i){struct block_device*d=block_at(i);if(!d||d->parent||!d->writable)continue;
        if(!block_sync_freeze(d)){uint64_t deadline=kernel_ticks()+500;while(block_outstanding_writes(d)&&kernel_ticks()<deadline)thread_yield();
            if(block_outstanding_writes(d)){block_error_set(d,BLOCK_OP_WRITE,BLOCK_TIMEOUT,0,0,500,"outstanding writes did not drain before power barrier");
                text("Power sync: ");identity(d);text(" action=freeze operation=WRITE result=BLOCK_TIMEOUT reason=outstanding writes did not drain before power barrier native-code=0 native-aux=0 timeout-ticks=500\n");ok=false;break;}}}
    if(!ok){for(unsigned int i=0;i<BLOCK_LIMIT;++i){struct block_device*d=block_at(i);if(d&&!d->parent&&d->writable)block_sync_thaw(d);}}
    if(!ok)return false;
    for(unsigned int i=0;i<BLOCK_LIMIT;++i){
        struct block_device*d=block_at(i);if(!d||d->parent)continue;found=true;
        text("Power sync: ");identity(d);
        if(!d->writable){text(" action=skip reason=read-only device\n");continue;}
        if(!block_is_dirty(d)){text(" action=skip-clean reason=no writes since last durability point\n");continue;}
        enum block_result r;
        if(d->offline)r=BLOCK_OFFLINE;
        else if(d->durability==BLOCK_DURABILITY_WRITE_THROUGH){d->durable_generation=d->write_generation;r=BLOCK_OK;}
        else if(d->durability==BLOCK_DURABILITY_FLUSH){
#if defined(SEYRIX_STORAGE_IDENTITY) && !defined(SEYRIX_PHYSICAL_ACCEPTANCE)
            /* Read-only diagnostics intentionally omit the flush entry point. */
            r=BLOCK_UNSUPPORTED;
#else
            r=block_flush(d);
#endif
        }
        else r=BLOCK_UNSUPPORTED;
        text(" action=");text(d->durability==BLOCK_DURABILITY_WRITE_THROUGH?"write-through":"flush");text(" operation=");text(operation(d->flush_operation));
        text(" result=");text(result(r));text(" reason=");text(d->error.result==r&&d->error.reason?d->error.reason:reason(r));
        if(d->error.result==r){text(" native-code=");number(d->error.native_code);text(" native-aux=");number(d->error.native_aux);if(d->error.timeout_ticks){text(" timeout-ticks=");number(d->error.timeout_ticks);}}
        text("\n");
        if(r!=BLOCK_OK)ok=false;
    }
    if(!found)text("Power sync: no registered root block devices; no device cache requires flushing.\n");
    if(!ok){for(unsigned int i=0;i<BLOCK_LIMIT;++i){struct block_device*d=block_at(i);if(d&&!d->parent&&d->writable)block_sync_thaw(d);}}
    return ok;
}
