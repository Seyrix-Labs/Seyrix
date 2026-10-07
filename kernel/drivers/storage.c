#include <seyrix/storage.h>
#include <seyrix/block.h>
#include <seyrix/nvme.h>
#include <seyrix/ahci.h>
#include <seyrix/usb_storage.h>
#include <seyrix/tty.h>
#include <seyrix/sync.h>
#include <seyrix/irq.h>
#include <seyrix/memory.h>
static void text(const char *s) { size_t n=0; while (s[n]) { ++n; } tty_write(s,n); }
static void number(uint64_t value) { char d[20]; unsigned int n=0; do { d[n++]=(char)('0'+value%10); value/=10; } while (value); while (n) { tty_write(&d[--n],1); } }
void usb_storage_report(void)
{
    text("USB:\n");
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        irq_state flags=arch_irq_save();
        struct block_device *d=block_at(i);
        if (!d || d->parent || d->name[0]!='u' || d->name[1]!='s' || d->name[2]!='b' || !block_retain(d)) { arch_irq_restore(flags); continue; }
        arch_irq_restore(flags);
        text("  "); text(d->name); text(" logical block bytes: "); number(d->sector_size);
        text(" blocks: "); number(d->blocks); text(usb_storage_online(d->context) ? " read-only online\n" : " read-only OFFLINE (retained)\n");
        unsigned int children=0;
        for (unsigned int j=0;j<BLOCK_LIMIT;++j) { struct block_device *p=block_at(j); if (p && p->parent==d) { ++children; text("    "); text(p->name); text("\n"); } }
        text("GPT partitions: "); number(children); text("\n");
        flags=arch_irq_save(); block_release(d); arch_irq_restore(flags);
    }
}
void storage_report(void) { nvme_report(); ahci_report(); usb_storage_report(); }
static const char *status(enum block_result r)
{
    switch (r) {
    case BLOCK_OK: return "BLOCK_OK";
    case BLOCK_INVALID: return "BLOCK_INVALID";
    case BLOCK_RANGE: return "BLOCK_RANGE";
    case BLOCK_UNSUPPORTED: return "BLOCK_UNSUPPORTED";
    case BLOCK_BUSY: return "BLOCK_BUSY";
    case BLOCK_IO: return "BLOCK_IO";
    case BLOCK_TIMEOUT: return "BLOCK_TIMEOUT";
    } return "UNKNOWN";
}
static bool read_one(struct block_device *d,uint64_t lba,uint32_t count,uint8_t *buffer)
{
    size_t bytes=(size_t)count*d->sector_size;
    enum block_result r=block_read(d,lba,count,buffer,bytes);
    text("Read: device="); text(d->name); text(" LBA="); number(lba); text(" blocks="); number(count);
    text(" bytes="); number(bytes); text(" completion="); text(status(r));
    if (r==BLOCK_OK) {
        uint64_t hash=UINT64_C(14695981039346656037);
        for (size_t i=0;i<bytes;++i) { hash=(hash^buffer[i])*UINT64_C(1099511628211); }
        char hex[18]={'0','x'}; const char *digits="0123456789abcdef";
        for (unsigned int i=0;i<16;++i) { hex[17-i]=digits[hash&15]; hash>>=4; }
        text(" FNV1a64="); tty_write(hex,18);
    }
    text("\n"); return r==BLOCK_OK;
}
bool storage_readtest(void)
{
    static uint8_t first[4096],second[8193]; bool found=false;
    if (!arch_irq_enabled() || irq_in_dispatch()) { text("READ TEST FAIL: requires interrupt-enabled worker context\n"); return false; }
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        irq_state flags=arch_irq_save();
        struct block_device *d=block_at(i);
        if (!d || d->parent || !block_retain(d)) { arch_irq_restore(flags); continue; }
        found=true; arch_irq_restore(flags);
        text("READ TEST: read-only production block path: "); text(d->name); text("\n");
        if (!read_one(d,0,1,first) || !read_one(d,0,1,second+1)) { text("READ TEST FAIL: production read failed\n"); goto failed; }
        if (memcmp(first,second+1,d->sector_size)) { text("READ TEST FAIL: repeated LBA 0 bytes differ\n"); goto failed; }
        text("Repeated LBA 0 bytes: IDENTICAL\n");
        if (d->blocks>=2) {
            if (!read_one(d,0,2,second+1) || memcmp(first,second+1,d->sector_size)) { text("READ TEST FAIL: multi-block read/prefix differs\n"); goto failed; }
        }
        if (!read_one(d,d->blocks-1,1,second+1)) { text("READ TEST FAIL: last LBA read failed\n"); goto failed; }
        text("READ TEST PASS: "); text(d->name); text("\n");
        flags=arch_irq_save(); block_release(d); arch_irq_restore(flags); continue;
failed:
        flags=arch_irq_save(); block_release(d); arch_irq_restore(flags); return false;
    }
    if (!found) { text("READ TEST FAIL: no registered root block device\n"); return false; }
    text("READ TEST PASS\n"); return true;
}
