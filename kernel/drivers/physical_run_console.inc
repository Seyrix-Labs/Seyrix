/* Interactive evidence/approval records are operator attestations, never an
 * automatic grant from zero-filled space or an unmeasured displayed hash. */
#include <seyrix/physical_run.h>
#include <seyrix/physical_acceptance.h>
static size_t run_string_length(const char *s) { size_t n=0;while (n<512 && s[n]) { ++n; }return n; }
static void run_show_hash(const char *label,const uint8_t *p,size_t n)
{ char hex[417];if (n>208) { return; }run_hex_print(p,n,hex);physical_text(label);physical_text(hex);physical_text("\n"); }
static bool run_input_hex(const char *verb,uint8_t *out,size_t n)
{
    char line[512];if (!tty_runbound_line(line,sizeof(line))) { return false; }
    size_t z=run_string_length(verb),bytes=run_string_length(line);
    return bytes==z+1+2*n && !memcmp(line,verb,z) && line[z]==' ' && run_hex_parse(line+z+1,2*n,out,n);
}
static bool run_nonce(uint8_t out[16])
{
    uint32_t a=1,b,c,d;__asm__ volatile("cpuid" : "+a"(a),"=b"(b),"=c"(c),"=d"(d));
    if (!(c&(1u<<30))) { return false; } /* No timestamp/nonrandom fallback. */
    for (unsigned int i=0;i<2;++i) {
        uint64_t value=0;unsigned char ok=0;
        for (unsigned int tries=0;tries<64 && !ok;++tries) { __asm__ volatile("rdrand %0; setc %1" : "=r"(value),"=qm"(ok)); }
        if (!ok || !value || value==UINT64_MAX || (i && !memcmp(out,&value,8))) { return false; }memcpy(out+8*i,&value,8);
    }
    return true;
}
struct run_inventory { unsigned int seen;bool valid; };
static bool run_inventory_visit(struct pci_device d,uint32_t code,void *v)
{
    struct run_inventory *s=v;if (code!=0x010601) { return true; }++s->seen;
    bool known=false;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        struct hba *h=&hbas[i];
        if (h->used && h->enabled && !h->failed && !h->stopping && !h->cleaned && d.segment==h->pci.segment && d.bus==h->pci.bus && d.device==h->pci.device && d.function==h->pci.function && d.vendor_id==h->pci.vendor_id && d.device_id==h->pci.device_id) { known=true; }
    }
    if (!known) { s->valid=false; }return true;
}
static bool run_inventory_refresh(void)
{
    struct run_inventory s={.valid=true};pci_enumerate(run_inventory_visit,&s);unsigned int known=0;
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) { if (hbas[i].used) { ++known; } }
    if (!s.valid || s.seen!=known) { return false; }
    for (unsigned int i=0;i<AHCI_CONTROLLERS;++i) {
        struct hba *h=&hbas[i];if (!h->used) { continue; }if (rd(h,0x0c)!=h->caps.ports) { return false; }
        for (unsigned int j=0;j<AHCI_PORTS;++j) {
            if (!(h->caps.ports&(1u<<j))) { continue; }struct sata_port *p=&h->port[j];bool present=ahci_sata_present(prd(p,0x28),prd(p,0x24));
            if (!present && !p->block) { continue; }
            if (!present || !p->block || p->block->offline || p->failed || !p->running || p->busy || p->outstanding) { return false; }
            irq_state f=arch_irq_save();p->busy=true;arch_irq_restore(f);struct ata_identity id;
            enum block_result r=submit(p,0xec,0,0,512);
            bool same=r==BLOCK_OK && ata_identify_parse(p->bounce.address,&id) && !memcmp(id.model,p->identity.model,sizeof(id.model)) && !memcmp(id.serial,p->identity.serial,sizeof(id.serial)) && id.blocks==p->identity.blocks && id.sector_size==p->identity.sector_size && id.wwn_present==p->identity.wwn_present && id.wwn==p->identity.wwn && id.flush_ext==p->identity.flush_ext;
            f=arch_irq_save();p->busy=false;arch_irq_restore(f);if (!same) { return false; }
        }
    }
    return true;
}
static bool run_live_clearance(struct sata_port *p,uint8_t id[32],uint8_t layout[32],uint8_t baseline[32])
{
    struct sata_port *unique=0;static struct gpt_table table;struct gpt_scratch_evidence evidence;static uint8_t scratch[4096];
    if (!p || !run_inventory_refresh() || physical_match_count(&unique)!=1 || unique!=p || !physical_matches(p) || gpt_scratch_inspect(p->block,ACCEPTANCE_FIRST,8,&table,&evidence)!=GPT_OK || (evidence.signatures&(GPT_SIGNATURE_RAID|GPT_SIGNATURE_LVM)) || gpt_scratch_fingerprint(p->block,ACCEPTANCE_FIRST,8,layout)!=GPT_OK || block_read(p->block,ACCEPTANCE_FIRST,8,scratch,sizeof(scratch))!=BLOCK_OK || gpt_storage_signatures(scratch,sizeof(scratch)) || acceptance_gpt_marker(scratch,sizeof(scratch))) { return false; }
    run_identity_hash(p->hba->pci.vendor_id,p->hba->pci.device_id,p->hba->caps.ports,id);run_hash(scratch,sizeof(scratch),baseline);return true;
}
#ifdef SEYRIX_4K_RUNBOUND_VERIFY
static void run_persistence_verifier(void)
{
    struct sata_port *p=0;uint8_t boot[16],id[32],layout[32],baseline[32],token[32];struct run_record record;static uint8_t actual[4096];
    physical_text(RUN_ARTIFACT_ROLE " SEYRIX-RUNBOUND-VERIFIER\n");
    physical_text("RUNBOUND READ-ONLY VERIFIER " ACCEPTANCE_BUILD "; target serial " ACCEPTANCE_SERIAL "\n");
    if (!run_nonce(boot) || physical_match_count(&p)!=1 || !p || !block_retain(p->block)) { goto stop; }
    struct block_device *d=p->block;uint64_t retained=d->id;
    if (!run_live_clearance(p,id,layout,baseline)) { goto release; }
    run_show_hash("VERIFIER BOOT ",boot,16);
    physical_text("Enter COMMIT4K followed by the exact captured successful-run record. No record means no persistence claim.\n");
    if (!run_input_hex("COMMIT4K",(uint8_t *)&record,sizeof(record))) { goto release; }
    run_show_hash("ATTEST4K ",record.seal,32);
    physical_text("Attest this off-disk record came from the matching completed WRITE/FLUSH/READBACK run; digest is integrity, not a signature.\n");
    if (!run_input_hex("ATTEST4K",token,32) || memcmp(token,record.seal,32) || d!=p->block || d->id!=retained || !run_live_clearance(p,id,layout,baseline) || block_read(d,ACCEPTANCE_FIRST,8,actual,4096)!=BLOCK_OK || !run_record_verify(&record,boot,id,layout,actual)) { goto release; }
    physical_text("RUNBOUND READ-ONLY PERSISTENCE MATCH -- matching operator-attested commitment, distinct boot, all 4096 bytes; ZERO WRITE/FLUSH\n");
    block_release(d);return;
release:
    block_release(d);
stop:
    physical_text("RUNBOUND VERIFIER REJECTED/INCONCLUSIVE; ZERO WRITE/FLUSH\n");
}
#endif
