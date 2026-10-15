#include <seyrix/storage.h>
#include <seyrix/block.h>
#include <seyrix/nvme.h>
#include <seyrix/ahci.h>
#include <seyrix/virtio_block.h>
#include <seyrix/usb_storage.h>
#include <seyrix/tty.h>
#include <seyrix/sync.h>
#include <seyrix/irq.h>
#include <seyrix/memory.h>
static void text(const char *s) { size_t n=0; while (s[n]) { ++n; } tty_write(s,n); }
static void number(uint64_t value) { char d[20]; unsigned int n=0; do { d[n++]=(char)('0'+value%10); value/=10; } while (value); while (n) { tty_write(&d[--n],1); } }
#ifndef SEYRIX_STORAGE_IDENTITY
void usb_storage_report(void)
{
    text("USB:\n");
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        irq_state flags=arch_irq_save();
        struct block_device *d=block_at(i);
        if (!d || d->parent || d->name[0]!='u' || d->name[1]!='s' || d->name[2]!='b' || !block_retain(d)) { arch_irq_restore(flags); continue; }
        arch_irq_restore(flags);
        text("  "); text(d->name); text(" logical block bytes: "); number(d->sector_size);
        text(" blocks: "); number(d->blocks); text(usb_storage_online(d->context) ? " online\n" : " OFFLINE (retained)\n");
        unsigned int children=0;
        for (unsigned int j=0;j<BLOCK_LIMIT;++j) { struct block_device *p=block_at(j); if (p && p->parent==d) { ++children; text("    "); text(p->name); text("\n"); } }
        text("Partitions: "); number(children); text("\n");
        flags=arch_irq_save(); block_release(d); arch_irq_restore(flags);
    }
}
#endif
void storage_report(void)
{
#ifdef SEYRIX_USB_STORAGE_READONLY_DIAGNOSTIC
    text("USB-only read-only diagnostic build; other storage controllers are disabled.\n");
    usb_storage_report();
#else
#ifdef SEYRIX_STORAGE_IDENTITY
    ahci_identity_report();
#else
    nvme_report(); ahci_report(); usb_storage_report(); virtio_block_report();
#endif
#endif
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *d=block_at(i); if (!d) { continue; }
        text(d->name); text(d->readable ? " read=yes" : " read=no");
        text(d->writable ? " write=yes" : " write=no"); text(d->flushable ? " flush=yes\n" : " flush=no\n");
    }
}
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
    case BLOCK_WRITE_UNKNOWN: return "WRITE OUTCOME UNKNOWN";
    case BLOCK_OFFLINE: return "BLOCK_OFFLINE";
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

#if defined(SEYRIX_PHASE7D) || defined(SEYRIX_PHYSICAL_WRITE)
#include <seyrix/memory.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
/* This test build accepts only the 8192-sector disposable fixture with an
 * explicit reservation token at LBA 6000. No normal-shell entry point. */
static uint8_t original[131072],pattern[131073],verify[131073];
#ifdef SEYRIX_PHASE7D
static const char reservation[]="SEYRIX PHASE7D DISPOSABLE SCRATCH 6000..6255";
#endif
#ifdef SEYRIX_PHASE7D
static void write_check_line(bool ok,unsigned int line) { if (!ok) { log_hex("Phase7D assertion line: ",line); kernel_panic("Phase7D write validation failed; preserve fixture for diagnosis"); } }
#define write_check(x) write_check_line((x),__LINE__)
#endif
/* tty_write already mirrors the exact bytes to serial. */
static void write_message(const char *s) { text(s); }
static void write_number(uint64_t n)
{
    char digits[21]; unsigned int k=0;
    do { digits[k++]=(char)('0'+n%10); n/=10; } while (n);
    char out[21]; for (unsigned int i=0;i<k;++i) { out[i]=digits[k-1-i]; } out[k]=0; write_message(out);
}
static void scratch_fail(const char *stage,enum block_result result,bool saved,bool requested,bool restore_accepted,size_t mismatch)
{
#ifdef SEYRIX_PHYSICAL_WRITE
    block_physical_disarm();
#endif
    write_message("PHYSICAL/SCRATCH WRITE TEST STOPPED\nStage: "); write_message(stage);
    write_message("\nResult: "); write_message(status(result));
    if (mismatch!=SIZE_MAX) { write_message("\nFirst mismatching byte: "); write_number(mismatch); }
    write_message(saved ? "\nOriginal snapshot: SAVED IN RAM\n" : "\nOriginal snapshot: NOT SAVED\n");
    write_message(!requested ? "Scratch state: UNCHANGED; NO WRITE REQUESTED\n" :
        restore_accepted ? "Scratch state: RESTORE WRITE ACCEPTED; RESTORATION NOT VERIFIED\n" :
        "Scratch state: WRITE REQUESTED; ORIGINAL DATA RESTORATION NOT VERIFIED\n");
    write_message("STOPPED: no retry, no further write or flush.\n");
    kernel_panic("Scratch acceptance stopped; see exact stage/result above");
}
bool storage_write_scratch(struct block_device *d,uint64_t lba,uint32_t count)
{
    bool saved=false,requested=false,restore_accepted=false;
    if (!d || !count || !d->sector_size || count>sizeof(original)/d->sector_size) {
        scratch_fail("VALIDATE SCRATCH RANGE",BLOCK_INVALID,false,false,false,SIZE_MAX); return false;
    }
#ifdef SEYRIX_PHYSICAL_WRITE
    if (d->parent || lba!=UINT64_C(468861000) || count!=32 || d->sector_size!=512 || !d->writable || !d->flushable) {
        scratch_fail("PHYSICAL SCRATCH ALLOWLIST",BLOCK_INVALID,false,false,false,SIZE_MAX); return false;
    }
#endif
    size_t bytes=(size_t)count*d->sector_size;
    const char *stage="READ ORIGINAL SCRATCH";
    enum block_result r=block_read(d,lba,count,original,bytes);
    if (r!=BLOCK_OK) { scratch_fail(stage,r,false,false,false,SIZE_MAX); return false; }
    saved=true; write_message("Original scratch bytes saved in RAM.\n");
    for (unsigned int pass=0;pass<2;++pass) {
        for (size_t i=0;i<bytes;++i) { pattern[i+1]=(uint8_t)(i*13+(i/d->sector_size)*37+pass*71+0x5d); }
        stage=pass ? "WRITE PATTERN B" : "WRITE PATTERN A"; requested=true;
        r=block_write(d,lba,count,pattern+1,bytes);
        if (r!=BLOCK_OK) { scratch_fail(stage,r,saved,requested,false,SIZE_MAX); return false; }
        if (d->flushable) {
            stage=pass ? "FLUSH PATTERN B" : "FLUSH PATTERN A"; r=block_flush(d);
            if (r!=BLOCK_OK) { scratch_fail(stage,r,saved,requested,false,SIZE_MAX); return false; }
        }
        stage=pass ? "READ BACK PATTERN B" : "READ BACK PATTERN A";
        r=block_read(d,lba,count,verify+1,bytes);
        if (r!=BLOCK_OK) { scratch_fail(stage,r,saved,requested,false,SIZE_MAX); return false; }
        stage=pass ? "COMPARE PATTERN B" : "COMPARE PATTERN A";
        for (size_t i=0;i<bytes;++i) { if (pattern[i+1]!=verify[i+1]) { scratch_fail(stage,BLOCK_IO,saved,requested,false,i); return false; } }
        write_message(pass ? "Pattern B: WRITE / FLUSH / READBACK VERIFIED.\n" : "Pattern A: WRITE / FLUSH / READBACK VERIFIED.\n");
    }
    stage="RESTORE ORIGINAL SCRATCH"; r=block_write(d,lba,count,original,bytes);
    if (r!=BLOCK_OK) { scratch_fail(stage,r,saved,requested,false,SIZE_MAX); return false; }
    restore_accepted=true;
    if (d->flushable) {
        stage="FLUSH RESTORED SCRATCH"; r=block_flush(d);
        if (r!=BLOCK_OK) { scratch_fail(stage,r,saved,requested,restore_accepted,SIZE_MAX); return false; }
    }
    stage="READ BACK RESTORED SCRATCH"; r=block_read(d,lba,count,verify+1,bytes);
    if (r!=BLOCK_OK) { scratch_fail(stage,r,saved,requested,restore_accepted,SIZE_MAX); return false; }
    for (size_t i=0;i<bytes;++i) {
        if (original[i]!=verify[i+1]) { scratch_fail("COMPARE ORIGINAL RESTORATION",BLOCK_IO,saved,requested,restore_accepted,i); return false; }
    }
    write_message("Original scratch bytes: EXACT RESTORATION VERIFIED.\n");
    return true;
}
#ifdef SEYRIX_PHASE7D
void storage_writetest(void)
{
    unsigned int tested=0;
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
        struct block_device *d=block_at(i);
        if (!d || d->parent) { continue; }
        /* Fail closed on every unexpected root, rather than picking a disk. */
        write_check(d->blocks==8192 && (d->sector_size==512 || d->sector_size==4096) && d->writable);
        write_check(block_read(d,6000,1,verify,d->sector_size)==BLOCK_OK);
        write_check(!memcmp(verify,reservation,sizeof(reservation)));
        log_text("Phase7D reserved write/readback/restore: "); log_text(d->name); log_text(d->flushable ? " flush=yes\n" : " flush=unsupported\n");
        storage_write_scratch(d,6000,1); storage_write_scratch(d,6255,1); storage_write_scratch(d,6000,2);
        storage_write_scratch(d,6000,131072/d->sector_size);
        struct block_device *p=block_partition(d,"scratch",6000,256); write_check(p!=0);
        storage_write_scratch(p,0,1); storage_write_scratch(p,255,1); storage_write_scratch(p,0,2);
        write_check(block_write(p,255,2,pattern+1,2*d->sector_size)==BLOCK_RANGE);
        write_check(block_write(p,UINT64_MAX,1,pattern+1,d->sector_size)==BLOCK_RANGE);
        write_check(block_write(p,0,0,pattern,0)==BLOCK_INVALID);
        write_check(block_write(p,0,1,pattern,d->sector_size-1)==BLOCK_INVALID);
        p->writable=false;
        write_check(block_write(p,0,1,pattern,d->sector_size)==BLOCK_UNSUPPORTED);
        write_check(block_unregister(p)); ++tested;
    }
    write_check(tested==4);
    log_text("PASS: Phase7D four backends write/readback/exact restoration.\n");
}
#endif


#endif
