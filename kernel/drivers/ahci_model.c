#include <seyrix/ahci.h>
#include <seyrix/memory.h>
_Static_assert(sizeof(struct ahci_header)==32,"AHCI header");
_Static_assert(sizeof(struct ahci_prdt)==16,"AHCI PRDT");
_Static_assert(offsetof(struct ahci_table,prdt)==128,"AHCI table");
bool ahci_validate(uint32_t cap,uint32_t version,uint32_t pi,uint64_t bytes,struct ahci_caps *out)
{
    unsigned int speed=(cap>>20)&15;
    uint32_t minor=version&65535;
    if (!out || cap==UINT32_MAX || !speed || speed>3 || (cap&(1u<<19)) ||
        ((cap&(1u<<16)) && !(cap&(1u<<17))) || (version>>16)!=1 ||
        (minor!=0 && minor!=0x100 && minor!=0x200 && minor!=0x300 && minor!=0x301) ||
        !pi || bytes<0x180) { return false; }
    unsigned int count=0,last=0;
    for (unsigned int i=0;i<32;++i) { if (pi&(1u<<i)) { ++count; last=i; } }
    uint64_t length=0x100ull+0x80ull*(last+1);
    if (count>(cap&31)+1 || length>bytes) { return false; }
    *out=(struct ahci_caps){.ports=pi,.slots=((cap>>8)&31)+1,.address64=(cap>>31)!=0,.length=length}; return true;
}
static uint16_t word(const uint8_t *p,unsigned int n) { return (uint16_t)(p[2*n]|((uint16_t)p[2*n+1]<<8)); }
static void ata_text(const uint8_t *p,unsigned int first,unsigned int words,char *text)
{
    unsigned int at=0;
    for (unsigned int i=0;i<words;++i) {
        uint16_t w=word(p,first+i); uint8_t chars[2]={(uint8_t)(w>>8),(uint8_t)w};
        for (unsigned int j=0;j<2;++j) { text[at++]=chars[j]>=32 && chars[j]<=126 ? (char)chars[j] : '?'; }
    }
    while (at && text[at-1]==' ') { --at; } text[at]=0;
}
bool ata_identify_parse(const uint8_t *p,struct ata_identity *out)
{
    if (!p || !out || (word(p,0)&0x8004) || !word(p,0) || word(p,0)==0xffff ||
        (word(p,49)&0x300)!=0x300 || (word(p,83)&0xc400)!=0x4400 || !(word(p,86)&0x400)) { return false; }
    if (p[510]==0xa5) { unsigned int sum=0; for (unsigned int i=0;i<512;++i) { sum+=p[i]; } if (sum&255) { return false; } }
    uint64_t blocks=0; for (unsigned int i=0;i<4;++i) { blocks|=(uint64_t)word(p,100+i)<<(16*i); }
    if (!blocks || blocks>UINT64_C(0x1000000000000)) { return false; }
    uint32_t size=512; uint16_t geometry=word(p,106);
    if ((geometry&0xc000)==0x4000 && (geometry&0x1000)) {
        uint32_t words=word(p,117)|((uint32_t)word(p,118)<<16);
        if (words!=2048) { return false; } size=4096;
    }
    if (blocks>UINT64_MAX/size) { return false; }
    *out=(struct ata_identity){.blocks=blocks,.sector_size=size,.flush_ext=(word(p,83)&0xc000)==0x4000 && (word(p,83)&0x2000)!=0};
    out->wwn_present=(word(p,84)&0xc100)==0x4100;
    if (out->wwn_present) { for (unsigned int i=108;i<112;++i) { out->wwn=(out->wwn<<16)|word(p,i); } }
    ata_text(p,27,20,out->model); ata_text(p,10,10,out->serial); return true;
}
bool ahci_sata_present(uint32_t ssts,uint32_t signature)
{
    return (ssts&0xf)==3 && ((ssts>>8)&0xf)==1 && signature==0x00000101;
}
bool ahci_build(struct ahci_header *h,struct ahci_table *t,uint64_t table,uint64_t data,size_t bytes,bool wide,uint8_t opcode,uint64_t lba,uint32_t sectors)
{
#if defined(SEYRIX_STORAGE_IDENTITY) && !defined(SEYRIX_PHYSICAL_ACCEPTANCE)
#ifdef SEYRIX_PARTITION_PREFLIGHT
    if (opcode!=0xec && opcode!=0x25) { return false; }
#else
    if (opcode!=0xec) { return false; }
#endif
#endif
#ifdef SEYRIX_PATRIOT_4K
    /* Independent command construction fence, beyond block and submission. */
    if (opcode==0x35 && (lba!=UINT64_C(468861000) || sectors!=8 || bytes!=4096)) { return false; }
#endif
    if (!h || !t || !table || (table&127) || !data || (data&1) || (!bytes && opcode!=0xea) || bytes>AHCI_TRANSFER || (bytes&1) ||
        table>UINT64_MAX-sizeof(*t) || (bytes && data>UINT64_MAX-(bytes-1)) ||
        (!wide && (table+sizeof(*t)-1>UINT32_MAX || data+bytes-1>UINT32_MAX))) { return false; }
    if (opcode==0xec) { if (lba || sectors || bytes!=512) { return false; } }
    else if (opcode==0xea) { if (bytes || lba || sectors) { return false; } }
    else if ((opcode!=0x25 && opcode!=0x35) || !sectors || sectors>65536 || lba>=UINT64_C(0x1000000000000) || sectors>UINT64_C(0x1000000000000)-lba) { return false; }
    memset(h,0,sizeof(*h)); memset(t,0,sizeof(*t));
    h->flags=5|(opcode==0x35 ? 64 : 0); h->prdt_count=bytes ? 1 : 0; h->table_low=(uint32_t)table; h->table_high=(uint32_t)(table>>32);
    t->fis[0]=0x27; t->fis[1]=0x80; t->fis[2]=opcode; t->fis[7]=0x40;
    t->fis[4]=(uint8_t)lba; t->fis[5]=(uint8_t)(lba>>8); t->fis[6]=(uint8_t)(lba>>16);
    t->fis[8]=(uint8_t)(lba>>24); t->fis[9]=(uint8_t)(lba>>32); t->fis[10]=(uint8_t)(lba>>40);
    t->fis[12]=(uint8_t)sectors; t->fis[13]=(uint8_t)(sectors>>8);
    if (bytes) { t->prdt[0]=(struct ahci_prdt){.low=(uint32_t)data,.high=(uint32_t)(data>>32),.count=(uint32_t)(bytes-1)}; }
    return true;
}


/* Positive allowlist for the isolated physical test. Never infer identity
 * from enumeration order, capacity ranking, or a boot-local device name. */
struct ata_serial_comparison ata_serial_compare(const char *serial,const char observed[21])
{
    struct ata_serial_comparison r={0};
    r.input_present=serial && observed;
    if (!r.input_present) { return r; }
    while (r.expected_length<21 && serial[r.expected_length]) { ++r.expected_length; }
    while (r.observed_length<21 && observed[r.observed_length]) { ++r.observed_length; }
    r.lengths_equal=r.expected_length<21 && r.observed_length<21 && r.expected_length==r.observed_length;
    r.nonempty=*serial!=0;
    unsigned int n=0; while (n<21 && serial[n] && serial[n]==observed[n]) { ++n; }
    r.stop_index=n; r.within_capacity=n<21;
    r.expected_nul=r.within_capacity && !serial[n];
    r.observed_nul=r.within_capacity && !observed[n];
    r.stop_expected_nonzero=r.within_capacity && serial[n]!=0;
    r.stop_bytes_equal=r.within_capacity && serial[n]==observed[n];
    r.match=r.input_present && r.nonempty && r.within_capacity && r.expected_nul && r.observed_nul;
    return r;
}
struct ata_physical_predicates ata_physical_write_predicates(const struct ata_identity *id,const char *serial,bool wwn_present,uint64_t wwn)
{
    static const char model[]="Patriot Burst";
    struct ata_physical_predicates result={0};
    if (!id || !serial || !*serial) { return result; }
    result.serial=ata_serial_compare(serial,id->serial).match;
    result.model=!memcmp(id->model,model,sizeof(model));
    result.blocks=id->blocks==UINT64_C(468862128); result.sector_size=id->sector_size==512;
    result.flush_ext=id->flush_ext;
    result.wwn=id->wwn_present==wwn_present && (!wwn_present || (wwn && wwn!=UINT64_MAX && id->wwn==wwn));
    return result;
}
bool ata_physical_predicates_match(struct ata_physical_predicates p)
{ return p.model && p.serial && p.blocks && p.sector_size && p.flush_ext && p.wwn; }
bool ata_physical_write_target_valid(const struct ata_identity *id,const char *serial,bool wwn_present,uint64_t wwn)
{
    return ata_physical_predicates_match(ata_physical_write_predicates(id,serial,wwn_present,wwn));
}
