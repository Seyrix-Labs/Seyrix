/* Isolated acceptance entry point, sharing the production AHCI internals above.
 * This is not the older physical writer or a filesystem authorization policy. */
#include <seyrix/physical_acceptance.h>
_Static_assert(SEYRIX_PHYSICAL_PORT==ACCEPTANCE_PORT,"fixed port");
_Static_assert(ACCEPTANCE_LAST-ACCEPTANCE_FIRST+1==ACCEPTANCE_COUNT &&
    ACCEPTANCE_BYTES==ACCEPTANCE_COUNT*ACCEPTANCE_SECTOR_BYTES &&
    SEYRIX_PHYSICAL_WWN_PRESENT==ACCEPTANCE_WWN_PRESENT &&
    SEYRIX_PHYSICAL_WWN==ACCEPTANCE_WWN && ACCEPTANCE_FLUSH_CACHE_EXT_REQUIRED &&
    ACCEPTANCE_MATCHING_DEVICES==1,"fixed extent and capability policy");
_Static_assert(SEYRIX_PHYSICAL_PINNED && SEYRIX_PHYSICAL_PORT_STABLE &&
    !SEYRIX_PHYSICAL_WWN_PRESENT && SEYRIX_PHYSICAL_SEGMENT==0 &&
    SEYRIX_PHYSICAL_BUS==2 && SEYRIX_PHYSICAL_DEVICE==0 && SEYRIX_PHYSICAL_FUNCTION==1,"fixed topology and WWN");
static struct block_device *acceptance_target;
static uint64_t acceptance_target_id;
static uint8_t acceptance_audit_bytes[ACCEPTANCE_BYTES];
static void acceptance_report(const char *stage,uint64_t value)
{ physical_text(stage); physical_text(": "); report_number(value); physical_text("\n"); }
struct acceptance_inventory { unsigned int seen; bool valid; };
static bool acceptance_controller_visit(struct pci_device d,uint32_t code,void *context)
{
    struct acceptance_inventory *inventory=context;
    if (code!=0x010601) { return true; }
    ++inventory->seen;
    bool known=false;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        const struct hba *h=&hbas[i];
        if (h->used && h->enabled && !h->failed && !h->stopping && !h->cleaned &&
            d.segment==h->pci.segment && d.bus==h->pci.bus && d.device==h->pci.device &&
            d.function==h->pci.function && d.vendor_id==h->pci.vendor_id && d.device_id==h->pci.device_id) { known=true; }
    }
    if (!known) { inventory->valid=false; }
    return true;
}
static bool acceptance_rediscover(void)
{
    struct acceptance_inventory inventory={.valid=true};
    pci_enumerate(acceptance_controller_visit,&inventory);
    unsigned int known=0;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) { if (hbas[i].used) { ++known; } }
    if (!inventory.valid || inventory.seen!=known) { return false; }
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        struct hba *h=&hbas[i]; if (!h->used) { continue; }
        if (rd(h,0x0c)!=h->caps.ports) { return false; }
        for (unsigned int j=0;j<AHCI_PORTS;++j) {
            if (!(h->caps.ports & (1u<<j))) { continue; }
            struct sata_port *p=&h->port[j];
            bool present=ahci_sata_present(prd(p,0x28),prd(p,0x24));
            /* New, rejected, disappearing or offline SATA devices make this
             * inventory incomplete. Fail closed instead of resetting drivers. */
            if (!present && !p->block) { continue; }
            if (!present || !p->block || p->block->offline || p->failed || !p->running || p->busy || p->outstanding) { return false; }
            irq_state f=arch_irq_save(); p->busy=true; arch_irq_restore(f);
            enum block_result result=submit(p,0xec,0,0,512);
            struct ata_identity fresh;
            bool same=result==BLOCK_OK && ata_identify_parse(p->bounce.address,&fresh) &&
                !memcmp(fresh.model,p->identity.model,sizeof(fresh.model)) &&
                !memcmp(fresh.serial,p->identity.serial,sizeof(fresh.serial)) &&
                fresh.blocks==p->identity.blocks && fresh.sector_size==p->identity.sector_size &&
                fresh.wwn_present==p->identity.wwn_present && fresh.wwn==p->identity.wwn &&
                fresh.flush_ext==p->identity.flush_ext;
            f=arch_irq_save(); p->busy=false; arch_irq_restore(f);
            if (!same) { return false; }
        }
    }
    return true;
}
#ifdef SEYRIX_4K_RUNBOUND
static bool run_checked;
#endif
static bool acceptance_recheck(struct block_device *d)
{
    if (!acceptance_rediscover()) { physical_text("Fresh inventory/IDENTIFY FAIL\n"); return false; }
    struct sata_port *target=0;
    if (physical_match_count(&target)!=1 || !target || !physical_matches(target) ||
        d!=acceptance_target || d!=target->block || d->id!=acceptance_target_id ||
        !acceptance_bounds(ACCEPTANCE_FIRST,ACCEPTANCE_COUNT) ||
        d->blocks!=ACCEPTANCE_BLOCKS || d->sector_size!=512 ||
        ACCEPTANCE_COUNT>d->blocks-ACCEPTANCE_FIRST ||
        !ata_serial_compare(ACCEPTANCE_SERIAL,target->identity.serial).match) { physical_text("Unique retained identity/state/bounds FAIL\n"); return false; }
    static struct gpt_table layout;
    struct gpt_scratch_evidence evidence;
    enum gpt_result result=gpt_scratch_inspect(d,ACCEPTANCE_FIRST,ACCEPTANCE_COUNT,&layout,&evidence);
    acceptance_report("both GPT copies and scratch exclusion status",result);
    if (result!=GPT_OK) { return false; }
    for (unsigned int i=0;i<layout.count;++i) {
        acceptance_report("partition first",layout.partitions[i].first);
        acceptance_report("partition last",layout.partitions[i].last);
    }
    if (block_read(d,ACCEPTANCE_FIRST,ACCEPTANCE_COUNT,acceptance_audit_bytes,sizeof(acceptance_audit_bytes))!=BLOCK_OK) { return false; }
    uint32_t scratch=gpt_storage_signatures(acceptance_audit_bytes,sizeof(acceptance_audit_bytes));
    if (acceptance_gpt_marker(acceptance_audit_bytes,sizeof(acceptance_audit_bytes))) { scratch|=8u; }
    acceptance_report("sampled metadata signature mask",evidence.signatures);
    acceptance_report("contiguous scratch signature mask",scratch);
    /* Filesystems inside excluded partitions are expected. RAID/LVM signatures
     * anywhere sampled can describe whole-device ownership, so refuse them. */
    if (scratch || (evidence.signatures & (GPT_SIGNATURE_RAID|GPT_SIGNATURE_LVM))
#ifndef SEYRIX_PATRIOT_4K
        || !ACCEPTANCE_DISPOSABLE
#endif
        ) { return false; }
#ifdef SEYRIX_4K_RUNBOUND
    if (run_checked) {
        uint8_t id[32],layout_hash[32],baseline[32];
        if (!run_live_clearance(target,id,layout_hash,baseline) || !run_matches_clearance(id,layout_hash,baseline,kernel_ticks())) { return false; }
    }
#endif
    physical_text("Fresh identity, uniqueness, state, GPT, bounds PASS; ownership authorization still required\n");
    return true;
}
#ifndef SEYRIX_PATRIOT_4K
static void acceptance_phrase(char *out,const char *verb,uint64_t challenge)
{
    const char build[]=ACCEPTANCE_BUILD;
    size_t n=0; while (*verb) { out[n++]=*verb++; } out[n++]=' ';
    for (size_t i=0;i<sizeof(build)-1;++i) { out[n++]=build[i]; } out[n++]=' ';
    for (unsigned int i=0;i<16;++i) { out[n++]="0123456789abcdef"[(challenge>>(60-4*i))&15]; } out[n]=0;
}
static uint64_t acceptance_challenge(void)
{
    /* Fresh per-prompt cycle value, not a predictable repeated boot-tick token.
     * This is deliberate-interaction freshness, not cryptographic identity. */
    uint32_t low,high;
    __asm__ volatile("rdtsc" : "=a"(low),"=d"(high) : : "memory");
    return (((uint64_t)high<<32)|low)^kernel_ticks()^acceptance_target_id;
}
#endif
#ifdef SEYRIX_4K_RUNBOUND
static bool run_activate(struct sata_port *p)
{
    physical_text(RUN_ARTIFACT_ROLE " SEYRIX-RUNBOUND-WRITER\n");
    uint64_t captured=kernel_ticks();
    struct run_record record={0};uint8_t reply[32];
    if (!run_nonce(record.nonce) || !run_live_clearance(p,record.identity,record.layout,record.baseline)) { return false; }
    run_show_hash("BOOT4K ",record.nonce,16);run_show_hash("IDENTITY4K ",record.identity,32);run_show_hash("GPT4K ",record.layout,32);run_show_hash("BASELINE4K ",record.baseline,32);
    physical_text("IMAGE4K: enter IMAGE4K followed by the lowercase SHA256 of the exact image independently hash-verified before this boot. This is operator attestation, not kernel media measurement.\n");
    if (!run_input_hex("IMAGE4K",record.image,32)) { return false; }
    uint64_t period=timer_period_ns();if (!period || period>UINT64_C(300000000000)) { return false; }
    if (!run_begin(p->block,&record,captured,UINT64_C(300000000000)/period)) { return false; }
    run_checked=true;
    if (!acceptance_recheck(p->block)) { return false; }
    physical_text("EXCLUSIVE RESERVATION ATTESTATION: " ACCEPTANCE_RESERVATION "; " ACCEPTANCE_SERIAL "; ONLY 468861000..468861007. Own this extent exclusively through the verification boot; no partitions/GPT may change. Unknown ownership MUST CANCEL.\n");
    physical_text("RESERVE4K approval required: use the off-disk approval tool and its independently hashed image, current BOOT4K/IDENTITY4K/GPT4K/BASELINE4K fields.\n");
    if (!run_input_hex("RESERVE4K",reply,32) || !run_reserve(reply,kernel_ticks()) || !acceptance_recheck(p->block)) { return false; }
    run_show_hash("IMAGE BOUND ",record.image,32);
    physical_text("FINAL OPERATOR APPROVAL: exactly one 4096-byte overwrite, one FLUSH CACHE EXT, one readback. No restoration. Five-minute boot-run approval window; any refusal is terminal.\n");
    physical_text("WRITE4K approval required: enter the separately generated final write approval; Enter/CANCEL/stale tokens refuse.\n");
    if (!run_input_hex("WRITE4K",reply,32) || !run_approve(reply,kernel_ticks()) || !acceptance_recheck(p->block)) { return false; }
    irq_state f=arch_irq_save();bool armed=block_physical_authorize(p->block);arch_irq_restore(f);
    if (!armed) { return false; }
    bool success=acceptance_execute(p->block,acceptance_recheck,acceptance_report);
    if (success && run_commit(&record)) { run_show_hash("COMMIT4K ",(const uint8_t *)&record,sizeof(record));physical_text("RUNBOUND WRITE/FLUSH/READBACK COMPLETE; save off-disk commitment; reboot persistence PENDING.\n"); }
    else { physical_text("RUNBOUND STOPPED: outcome may be UNKNOWN; NO RETRY, restoration or further destructive I/O; NO SUCCESS COMMITMENT.\n"); }
    block_physical_disarm();return success;
}
#endif
void ahci_physical_acceptance(void)
{
    framebuffer_boot_trace(32);
    block_physical_disarm();
    physical_text("ISOLATED PHASE 7D ACCEPTANCE " ACCEPTANCE_BUILD " / " ACCEPTANCE_TEST "\nDISARMED AT BOOT; no automatic writes; no restoration.\n");
    physical_text("Target: AHCI/SATA Patriot Burst; serial " ACCEPTANCE_SERIAL "\nPCI " ACCEPTANCE_CONTROLLER "; port 4; WWN absent; FLUSH CACHE EXT required\n468862128 sectors x 512 bytes; overwrite ONLY "
#ifdef SEYRIX_PATRIOT_4K
    "468861000..468861007 (4096 bytes)"
#else
    "468861000..468861031 (16384 bytes)"
#endif
    "\n");
    physical_text("All other disks PROTECTED: Windows NVMe, Toshiba, boot USB.\nCompiled operations: " ACCEPTANCE_OPERATIONS "\n");
    framebuffer_boot_trace(33);
    struct sata_port *target=0;
    if (physical_match_count(&target)!=1 || !target || !acceptance_rediscover()) { goto rejected; }
    irq_state f=arch_irq_save(); bool retained=block_retain(target->block); arch_irq_restore(f);
    if (!retained) { goto rejected; }
    acceptance_target=target->block; acceptance_target_id=target->block->id;
    if (!acceptance_recheck(acceptance_target)) { goto release; }
    framebuffer_boot_trace(35);
#ifdef SEYRIX_4K_RUNBOUND
    (void)run_activate(target);
    goto release;
#elif defined(SEYRIX_PATRIOT_4K)
    physical_text("4 KiB CANDIDATE BLOCKED: reservation " ACCEPTANCE_RESERVATION " INACTIVE; fresh clearance and separate explicit approval required. NO ARMING OR PHYSICAL EXECUTION.\n");
    goto release;
#else
    physical_text("READ-ONLY REBOOT VERIFICATION -- reconstructing immutable profile pattern\n");
    bool persisted=acceptance_verify(acceptance_target,acceptance_report);
    physical_text(persisted ? "READ-ONLY PATTERN MATCH; persistence PASS only if this is a separate boot after recorded successful write run.\n" : "READ-ONLY PATTERN NOT PRESENT; reboot persistence NOT ESTABLISHED.\n");
    physical_text("For verification-only boot, stop here; no input is required. Page Up/Page Down/End review.\n");
    framebuffer_boot_trace(36);
    char phrase[96];
    acceptance_phrase(phrase,"PREPARE DISPOSABLE",acceptance_challenge());
    if (!tty_acceptance_confirmation(phrase)) { goto release; }
    if (!acceptance_recheck(acceptance_target)) { goto release; }
    physical_text("DISPOSABLE POLICY: unknown historical ownership acknowledged. Recognized scratch/RAID/LVM structures rejected.\nFinal displayed target " ACCEPTANCE_SERIAL " PCI " ACCEPTANCE_CONTROLLER " port 4\nOVERWRITE 468861000..468861031 ONLY. Original data will NOT be restored.\n");
    acceptance_phrase(phrase,"OVERWRITE DISPOSABLE",acceptance_challenge());
    if (!tty_acceptance_confirmation(phrase) || !acceptance_recheck(acceptance_target)) { goto release; }
    f=arch_irq_save(); bool armed=block_physical_authorize(acceptance_target); arch_irq_restore(f);
    if (!armed) { goto release; }
    bool success=acceptance_execute(acceptance_target,acceptance_recheck,acceptance_report);
    block_physical_disarm();
    physical_text(success ? "IMMEDIATE WRITE/FLUSH/READBACK PASS; REBOOT PERSISTENCE PENDING; NO RESTORATION\n" : "ACCEPTANCE STOPPED: outcome may be UNKNOWN; no retry, restoration or further destructive I/O\n");
#endif
release:
    block_physical_disarm();
    f=arch_irq_save(); block_release(acceptance_target); arch_irq_restore(f);
    acceptance_target=0;
rejected:
    framebuffer_boot_trace(35);
    physical_text("ACCEPTANCE DISARMED; REVIEW READY; rejected/cancel paths issue zero writes.\n");
}
