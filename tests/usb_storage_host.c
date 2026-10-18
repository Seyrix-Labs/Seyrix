#include <seyrix/usb_storage.h>
#include <seyrix/mbr.h>
#include <seyrix/memory.h>
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
static uint32_t getle(const uint8_t *p) { return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void le(uint8_t *p,uint32_t v) { for (unsigned int i=0;i<4;++i) { p[i]=(uint8_t)v; v>>=8; } }
static void big(uint8_t *p,uint64_t v,unsigned int n) { while (n) { p[--n]=(uint8_t)v; v>>=8; } }
struct mock {
    unsigned int stage, calls, resets, clears, commands, tur, fault_stage, ready_after, delays;
    enum usb_bulk_result fault;
    bool injected, reset_fails, wrong_tag, phase, residue, malformed, short_data, fail_ready, absent, large, fourk, unsupported, malformed_sense, becoming_ready;
    uint8_t cdb[16]; uint32_t tag, bytes;
};
static enum usb_bulk_result bulk(void *ctx,bool in,void *buffer,size_t length,size_t *actual)
{
    struct mock *m=ctx; uint8_t *p=buffer; *actual=0; ++m->calls;
    if (m->fault && !m->injected && m->stage==m->fault_stage) {
        m->injected=true;
        if (m->stage==1 && m->fault==USB_BULK_STALL) { m->stage=2; }
        return m->fault;
    }
    if (!m->stage) {
        if (in || length!=31 || getle(p)!=0x43425355 || p[13] || p[14]>16 || p[14]<1 || p[12]!=(getle(p+8) ? 128 : 0)) { return USB_BULK_IO; }
        m->tag=getle(p+4); m->bytes=getle(p+8); memcpy(m->cdb,p+15,16);
        m->stage=m->bytes ? 1 : 2; ++m->commands;
        if (!m->cdb[0]) { ++m->tur; }
        *actual=31; return USB_BULK_OK;
    }
    if (!in) { return USB_BULK_IO; }
    if (m->stage==1) {
        if (length!=m->bytes) { return USB_BULK_IO; }
        if (in) { memset(p,0,length); }
        switch (m->cdb[0]) {
        case 0x12: p[0]=m->unsupported ? 5 : 0; p[1]=128; p[4]=31; memcpy(p+8,"QEMU    ",8); memcpy(p+16,"Disposable Disk ",16); memcpy(p+32,"1.0 ",4); break;
        case 3: p[0]=m->malformed_sense ? 0 : 0x70; p[2]=m->absent || m->becoming_ready ? 2 : 6; p[7]=10; p[12]=m->absent ? 0x3a : m->becoming_ready ? 4 : 0x29; p[13]=m->becoming_ready ? 1 : 0; break;
        case 0x25: big(p,m->large ? UINT32_MAX : 32767,4); big(p+4,m->fourk ? 4096 : 512,4); break;
        case 0x9e: big(p,UINT64_C(0x100000007),8); big(p+8,m->fourk ? 4096 : 512,4); break;
        case 0x28: case 0x88: for (size_t i=0;i<length;++i) { p[i]=(uint8_t)i; } break;
        default: return USB_BULK_IO;
        }
        m->stage=2; *actual=m->short_data ? length-1 : length; return USB_BULK_OK;
    }
    if (length!=13) { return USB_BULK_IO; }
    memset(p,0,13); le(p,m->malformed ? 0 : 0x53425355); le(p+4,m->tag+(m->wrong_tag ? 1 : 0));
    le(p+8,m->residue ? 1 : 0); p[12]=m->phase ? 2 : (!m->cdb[0] && m->fail_ready && (!m->ready_after || m->tur<=m->ready_after) ? 1 : 0);
    *actual=13; m->stage=0; return USB_BULK_OK;
}
static bool clear(void *ctx,bool in) { struct mock *m=ctx; if (!in) { return false; } ++m->clears; return true; }
static bool reset(void *ctx) { struct mock *m=ctx; ++m->resets; m->stage=0; return !m->reset_fails; }
static void delay(void *ctx) { ++((struct mock *)ctx)->delays; }
static struct usb_bot bot(struct mock *m) { return (struct usb_bot){.context=m,.bulk=bulk,.clear=clear,.reset=reset,.delay=delay,.online=true}; }
__declspec(dllexport) int validate_usb_storage(void)
{
    uint8_t cfg[]={9,2,32,0,1,1,0,128,50,9,4,0,0,2,8,6,0x50,0,7,5,0x81,2,0,2,0,7,5,2,2,0,2,0};
    struct usb_storage_interface s;
    CHECK(usb_storage_configuration(cfg,sizeof(cfg),&s) && s.in==0x81 && s.out==2 && s.in_packet==512 &&
        s.class_code==8 && s.subclass==6 && s.protocol==0x50);
    CHECK(!usb_storage_configuration(cfg,sizeof(cfg)-1,&s));
    cfg[14]=3; CHECK(usb_storage_configuration(cfg,sizeof(cfg),&s) && !s.in); cfg[14]=8;
    cfg[15]=5; CHECK(usb_storage_configuration(cfg,sizeof(cfg),&s) && !s.in); cfg[15]=6;
    cfg[16]=0x62;
    CHECK(usb_storage_configuration(cfg,sizeof(cfg),&s) && !s.in && !s.out && !s.protocol);
    cfg[16]=0x50;
    cfg[27]=0x82; CHECK(!usb_storage_configuration(cfg,sizeof(cfg),&s)); cfg[27]=2;
    cfg[27]=0; CHECK(!usb_storage_configuration(cfg,sizeof(cfg),&s)); cfg[27]=2;
    cfg[28]=3; CHECK(!usb_storage_configuration(cfg,sizeof(cfg),&s)); cfg[28]=2;
    cfg[29]=1; CHECK(!usb_storage_configuration(cfg,sizeof(cfg),&s)); cfg[29]=0;
    cfg[13]=1; CHECK(!usb_storage_configuration(cfg,sizeof(cfg),&s)); cfg[13]=2;
    cfg[18]=0; CHECK(!usb_storage_configuration(cfg,sizeof(cfg),&s)); cfg[18]=7;
    uint8_t ss[]={9,2,44,0,1,1,0,128,50,9,4,0,0,2,8,6,0x50,0,
        7,5,0x81,2,0,4,0,6,0x30,15,0,0,0,7,5,2,2,0,4,0,6,0x30,0,0,0,0};
    CHECK(usb_storage_configuration(ss,sizeof(ss),&s) && s.in_companion && s.out_companion && s.in_burst==15 && s.in_packet==1024);
    ss[28]=1; CHECK(!usb_storage_configuration(ss,sizeof(ss),&s)); ss[28]=0;
    ss[27]=16; CHECK(!usb_storage_configuration(ss,sizeof(ss),&s)); ss[27]=15;
    ss[39]=5; CHECK(!usb_storage_configuration(ss,sizeof(ss),&s)); ss[39]=6;
    uint8_t cdb[16],cbw[31],csw[13]={0}; unsigned int n;
    CHECK(usb_read_cdb(cdb,&n,UINT32_MAX,1,UINT64_C(0x100000008)) && n==10 && cdb[0]==0x28 && cdb[5]==255 && cdb[8]==1);
    CHECK(usb_cbw(cbw,7,cdb,n,512) && getle(cbw)==0x43425355 && getle(cbw+4)==7 && getle(cbw+8)==512 && cbw[12]==128 && cbw[13]==0 && cbw[14]==10);
    CHECK(usb_read_cdb(cdb,&n,UINT32_MAX,2,UINT64_C(0x100000008)) && n==16 && cdb[0]==0x88 && cdb[13]==2);
    CHECK(usb_read_cdb(cdb,&n,0,65536,65536) && n==16);
    CHECK(!usb_read_cdb(cdb,&n,UINT64_MAX,1,UINT64_MAX));
    CHECK(!usb_read_cdb(cdb,&n,UINT64_MAX-1,2,UINT64_MAX));
    CHECK(!usb_read_cdb(cdb,&n,0,0,1)); CHECK(!usb_read_cdb(cdb,&n,0,2,1));
    uint8_t prohibited[]={4,0x2a,0x35,0x42,0x85,0x8a,0x91,0x93};
    for (unsigned int i=0;i<sizeof(prohibited);++i) { cdb[0]=prohibited[i]; CHECK(!usb_cbw(cbw,7,cdb,prohibited[i]==4?6:prohibited[i]==0x8a||prohibited[i]==0x91||prohibited[i]==0x93?16:10,512)); }
    cdb[0]=0x28; CHECK(!usb_cbw(cbw,0,cdb,10,512));
    le(csw,0x53425355); le(csw+4,7);
    CHECK(usb_csw(csw,13,7,512,512)==USB_SCSI_OK);
    CHECK(usb_csw(csw,12,7,512,512)==USB_SCSI_TRANSPORT);
    CHECK(usb_csw(csw,13,8,512,512)==USB_SCSI_TRANSPORT);
    csw[0]=0; CHECK(usb_csw(csw,13,7,512,512)==USB_SCSI_TRANSPORT); csw[0]=0x55;
    le(csw+8,513); CHECK(usb_csw(csw,13,7,512,512)==USB_SCSI_TRANSPORT);
    le(csw+8,1); CHECK(usb_csw(csw,13,7,512,512)==USB_SCSI_TRANSPORT); le(csw+8,0);
    csw[12]=1; CHECK(usb_csw(csw,13,7,512,512)==USB_SCSI_FAILED);
    csw[12]=2; CHECK(usb_csw(csw,13,7,512,512)==USB_SCSI_TRANSPORT);
    uint8_t sense[18]={0x70,0,2,0,0,0,0,10,0,0,0,0,0x3a,0}; struct usb_sense parsed;
    CHECK(usb_sense_parse(sense,18,&parsed) && parsed.key==2 && parsed.asc==0x3a);
    CHECK(!usb_sense_parse(sense,13,&parsed)); sense[7]=255; CHECK(!usb_sense_parse(sense,18,&parsed));
    sense[0]=0x72; sense[1]=6; sense[2]=0x29; sense[3]=1; sense[7]=0;
    CHECK(usb_sense_parse(sense,8,&parsed) && parsed.key==6 && parsed.asc==0x29 && parsed.ascq==1);
    uint8_t cap[32]={0}; uint64_t blocks; uint32_t sector;
    big(cap,99,4); big(cap+4,512,4); CHECK(usb_capacity(cap,8,false,&blocks,&sector) && blocks==100 && sector==512);
    big(cap+4,4096,4); CHECK(usb_capacity(cap,8,false,&blocks,&sector) && sector==4096);
    big(cap+4,1024,4); CHECK(!usb_capacity(cap,8,false,&blocks,&sector));
    big(cap,UINT32_MAX,4); CHECK(!usb_capacity(cap,8,false,&blocks,&sector));
    big(cap,UINT64_C(0x100000007),8); big(cap+8,4096,4); CHECK(usb_capacity(cap,32,true,&blocks,&sector) && blocks==UINT64_C(0x100000008));
    big(cap,UINT64_MAX,8); CHECK(!usb_capacity(cap,32,true,&blocks,&sector));
    big(cap,UINT64_MAX/512,8); big(cap+8,512,4); CHECK(!usb_capacity(cap,32,true,&blocks,&sector));
    for (unsigned int large=0;large<2;++large) { for (unsigned int fourk=0;fourk<2;++fourk) {
        struct mock m={.large=large!=0,.fourk=fourk!=0}; struct usb_bot b=bot(&m);
        CHECK(usb_scsi_discover(&b) && b.removable && b.sector==(fourk ? 4096u : 512u) && b.blocks==(large ? UINT64_C(0x100000008) : 32768));
        CHECK(b.discovery_failure==USB_SCSI_DISCOVERY_NO_FAILURE && b.discovery_stage==USB_SCSI_DISCOVERY_NONE);
        CHECK(!memcmp(b.vendor,"QEMU",4) && b.vendor[4]==0 && !memcmp(b.product,"Disposable Disk",15) && b.product[15]==0 && !memcmp(b.revision,"1.0",3) && b.revision[3]==0);
        uint8_t read[4096]; CHECK(usb_read_cdb(cdb,&n,b.blocks-1,1,b.blocks) && n==(large ? 16u : 10u));
        CHECK(usb_bot_command(&b,cdb,n,read,b.sector)==USB_SCSI_OK && m.cdb[0]==(large ? 0x88 : 0x28));
        for (unsigned int i=0;i<b.sector;++i) { CHECK(read[i]==(uint8_t)i); }
        unsigned int calls=m.calls; CHECK(usb_bot_command(&b,cdb,n,read,b.sector-1)==USB_SCSI_TRANSPORT && m.calls==calls);
    } }
    struct mock m={.fail_ready=true,.absent=true}; struct usb_bot b=bot(&m);
    CHECK(!usb_scsi_discover(&b) && b.sense.key==2 && b.sense.asc==0x3a && m.tur==1);
    CHECK(b.discovery_failure==USB_SCSI_DISCOVERY_COMMAND_REJECTED && b.discovery_stage==USB_SCSI_DISCOVERY_TEST_UNIT_READY);
    m=(struct mock){.fail_ready=true}; b=bot(&m); CHECK(!usb_scsi_discover(&b) && m.tur==20 && b.sense.key==6);
    CHECK(b.discovery_failure==USB_SCSI_DISCOVERY_DEVICE_NOT_READY && b.discovery_stage==USB_SCSI_DISCOVERY_TEST_UNIT_READY);
    m=(struct mock){.fail_ready=true,.becoming_ready=true}; b=bot(&m); CHECK(!usb_scsi_discover(&b) && m.tur==20 && b.sense.key==2 && b.sense.asc==4 && b.sense.ascq==1 && m.delays==19);
    CHECK(b.discovery_failure==USB_SCSI_DISCOVERY_DEVICE_NOT_READY);
    m=(struct mock){.fail_ready=true,.becoming_ready=true,.ready_after=2}; b=bot(&m); CHECK(usb_scsi_discover(&b) && m.tur==3 && m.delays==2);
    m=(struct mock){.unsupported=true}; b=bot(&m); CHECK(!usb_scsi_discover(&b) && m.commands==1);
    CHECK(b.discovery_failure==USB_SCSI_DISCOVERY_INVALID_RESPONSE && b.discovery_stage==USB_SCSI_DISCOVERY_INQUIRY);
    m=(struct mock){.fail_ready=true,.malformed_sense=true}; b=bot(&m); CHECK(!usb_scsi_discover(&b) && b.sense.key==255);
    uint8_t inquiry[6]={0x12,0,0,0,36,0},data[36];
    for (unsigned int kind=0;kind<5;++kind) {
        m=(struct mock){0}; if (!kind) { m.wrong_tag=true; } if (kind==1) { m.phase=true; } if (kind==2) { m.residue=true; } if (kind==3) { m.malformed=true; } if (kind==4) { m.short_data=true; }
        b=bot(&m); CHECK(usb_bot_command(&b,inquiry,6,data,36)==USB_SCSI_TRANSPORT && m.resets==1);
    }
    for (unsigned int stage=0;stage<3;++stage) {
        for (unsigned int fault=USB_BULK_STALL;fault<=USB_BULK_IO;++fault) {
            m=(struct mock){.fault_stage=stage,.fault=(enum usb_bulk_result)fault}; b=bot(&m);
            enum usb_scsi_result r=usb_bot_command(&b,inquiry,6,data,36);
            if (fault==USB_BULK_TIMEOUT) { CHECK(r==USB_SCSI_TIMEOUT && !b.online && !m.resets); }
            else if (fault==USB_BULK_GONE) { CHECK(r==USB_SCSI_GONE && !b.online && !m.resets); }
            else if (fault==USB_BULK_STALL && stage==2) { CHECK(r==USB_SCSI_OK && m.clears==1 && !m.resets); }
            else { CHECK(r==USB_SCSI_TRANSPORT && m.resets==1); }
        }
    }
    m=(struct mock){.wrong_tag=true,.reset_fails=true}; b=bot(&m); CHECK(usb_bot_command(&b,inquiry,6,data,36)==USB_SCSI_TRANSPORT && !b.online);
    m=(struct mock){0}; b=bot(&m); b.tag=UINT32_MAX; CHECK(usb_bot_command(&b,inquiry,6,data,36)==USB_SCSI_TRANSPORT && !m.calls);
    return 0;
}

__declspec(dllexport) int validate_usb_writes(void)
{
    const uint8_t opcodes[]={0x04,0x2a,0x35,0x41,0x42,0x85,0x8a,0x91,0x93,0xaa};
    for (unsigned int i=0;i<sizeof(opcodes);++i) {
        struct mock m={0}; struct usb_bot b=bot(&m); b.sector=512; b.blocks=8192;
        uint8_t c[16]={0},data[512]={0},cbw[31]; c[0]=opcodes[i];
        unsigned int n=opcodes[i]==0x04?6:(opcodes[i]==0x8a||opcodes[i]==0x91||opcodes[i]==0x93)?16:10;
        c[n-2]=0; c[n-1]=0;
        CHECK(!usb_cbw(cbw,1,c,n,opcodes[i]==0x35?0:512));
        CHECK(usb_bot_command(&b,c,n,data,opcodes[i]==0x35?0:512)==USB_SCSI_TRANSPORT);
        CHECK(!m.calls && !m.commands);
    }
    return 0;
}

#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
__declspec(dllexport) int validate_usb_physical_preflight(void)
{
    uint8_t cdb[16]={0},cbw[31],data[512]={0};
    const uint8_t prohibited[]={0x04,0x2a,0x35,0x41,0x42,0x85,0x8a,0x91,0x93,0xaa};
    for (size_t i=0;i<sizeof(prohibited);++i) {
        struct mock m={0}; struct usb_bot b=bot(&m); b.sector=512; b.blocks=8;
        memset(cdb,0,sizeof(cdb)); cdb[0]=prohibited[i];
        unsigned int length=(prohibited[i]==0x85 || prohibited[i]==0x8a || prohibited[i]==0x91 || prohibited[i]==0x93) ? 16 :
            (prohibited[i]==0x04 ? 6 : prohibited[i]==0xaa ? 12 : 10);
        CHECK(usb_bot_command(&b,cdb,length,data,prohibited[i]==0x35 ? 0 : 512)==USB_SCSI_TRANSPORT);
        CHECK(!m.calls && !m.commands && !m.resets);
    }
    /* Only the two explicitly supported read-only identity VPD pages are
     * admitted; these checks stop at CDB validation and issue no transport. */
    for (uint8_t page=0x80;page<=0x83;page=(uint8_t)(page==0x80 ? 0x83 : 0x84)) {
        cdb[0]=0x12; cdb[1]=1; cdb[2]=page; cdb[4]=4; cdb[5]=0;
        CHECK(usb_cbw(cbw,7,cdb,6,4));
    }
    cdb[0]=0x28; cdb[1]=0; cdb[2]=0; cdb[3]=0; cdb[4]=0; cdb[5]=1; cdb[6]=0; cdb[7]=0; cdb[8]=1; cdb[9]=0;
    struct mock m={0}; struct usb_bot b=bot(&m); b.sector=512; b.blocks=8;
    CHECK(usb_bot_command(&b,cdb,10,data,sizeof(data))==USB_SCSI_OK && !m.resets);
    cdb[5]=8;
    m=(struct mock){0}; b=bot(&m); b.sector=512; b.blocks=8;
    CHECK(usb_bot_command(&b,cdb,10,data,sizeof(data))==USB_SCSI_TRANSPORT && !m.calls && !m.resets);
    cdb[5]=1;
    m=(struct mock){.fault_stage=0,.fault=USB_BULK_IO}; b=bot(&m); b.sector=512; b.blocks=8;
    CHECK(usb_bot_command(&b,cdb,10,data,sizeof(data))==USB_SCSI_TRANSPORT && !b.online && !m.resets);
    for (enum usb_bulk_result fault=USB_BULK_TIMEOUT;fault<=USB_BULK_GONE;fault=(enum usb_bulk_result)(fault+1)) {
        m=(struct mock){.fault_stage=0,.fault=fault}; b=bot(&m); b.sector=512; b.blocks=8;
        enum usb_scsi_result result=usb_bot_command(&b,cdb,10,data,sizeof(data));
        CHECK((fault==USB_BULK_TIMEOUT && result==USB_SCSI_TIMEOUT) || (fault==USB_BULK_GONE && result==USB_SCSI_GONE));
        CHECK(!b.online && !m.resets && m.calls==1);
        m=(struct mock){.fault_stage=0,.fault=fault}; b=bot(&m);
        CHECK(!usb_scsi_discover(&b) && b.discovery_failure==USB_SCSI_DISCOVERY_TRANSPORT_FAILURE &&
            b.discovery_stage==USB_SCSI_DISCOVERY_INQUIRY &&
            b.discovery_result==(fault==USB_BULK_TIMEOUT ? USB_SCSI_TIMEOUT : USB_SCSI_GONE));
    }
    return 0;
}
#endif

static uint8_t mbr_disk[4096u*128u];
struct mbr_mock { uint8_t *bytes; uint32_t sector; uint64_t blocks; };
static enum block_result mbr_read(void *context,uint64_t lba,uint32_t count,void *buffer,size_t length)
{
    struct mbr_mock *m=context;
    if (!count || lba>=m->blocks || count>m->blocks-lba || count>SIZE_MAX/m->sector || length!=(size_t)count*m->sector) { return BLOCK_RANGE; }
    memcpy(buffer,m->bytes+(size_t)lba*m->sector,length); return BLOCK_OK;
}
static void mbr_entry(uint8_t *sector,unsigned int index,uint8_t boot,uint8_t type,uint32_t first,uint32_t count)
{
    uint8_t *e=sector+446+index*16; e[0]=boot; e[4]=type; le(e+8,first); le(e+12,count);
}
__declspec(dllexport) int validate_usb_mbr(void)
{
    uint8_t sector[4096]={0}; struct mbr_table table;
    CHECK(mbr_parse(sector,512,512,128,&table)==MBR_NONE);
    sector[510]=0x55;sector[511]=0xaa;
    CHECK(mbr_parse(sector,512,512,128,&table)==MBR_NONE);
    mbr_entry(sector,0,0x80,0x07,8,32);
    CHECK(mbr_parse(sector,512,512,128,&table)==MBR_OK && table.count==1 && table.partitions[0].first==8 && table.partitions[0].blocks==32 && table.partitions[0].index==1);
    mbr_entry(sector,1,0,0x0c,16,8);
    CHECK(mbr_parse(sector,512,512,128,&table)==MBR_INVALID && !table.count);
    mbr_entry(sector,1,0,0,0,0); mbr_entry(sector,0,0x7f,0x07,8,32);
    CHECK(mbr_parse(sector,512,512,128,&table)==MBR_INVALID);
    mbr_entry(sector,0,0,0x07,127,2); CHECK(mbr_parse(sector,512,512,128,&table)==MBR_INVALID);
    mbr_entry(sector,0,0,0x07,8,0); CHECK(mbr_parse(sector,512,512,128,&table)==MBR_INVALID);
    mbr_entry(sector,0,0,0xee,1,127); CHECK(mbr_parse(sector,512,512,128,&table)==MBR_UNSUPPORTED);
    mbr_entry(sector,0,0,0x0f,8,32); CHECK(mbr_parse(sector,512,512,128,&table)==MBR_UNSUPPORTED);

    memset(sector,0,sizeof(sector)); sector[510]=0x55;sector[511]=0xaa; mbr_entry(sector,0,0,0x07,16,24);
    CHECK(mbr_parse(sector,4096,4096,128,&table)==MBR_OK && table.partitions[0].first==2 && table.partitions[0].blocks==3);
    mbr_entry(sector,0,0,0x07,17,24); CHECK(mbr_parse(sector,4096,4096,128,&table)==MBR_INVALID);
    mbr_entry(sector,0,0,0x07,16,23); CHECK(mbr_parse(sector,4096,4096,128,&table)==MBR_INVALID);
    CHECK(mbr_parse(sector,4096,4096,UINT64_MAX,&table)==MBR_INVALID);

    memset(mbr_disk,0,sizeof(mbr_disk)); struct mbr_mock disk={mbr_disk,512,128};
    uint8_t *m=mbr_disk; m[510]=0x55;m[511]=0xaa;mbr_entry(m,0,0,0x07,8,32);
    memset(mbr_disk+8*512,0x6d,512);
    struct block_device *root=block_register("mbrfixture",512,128,mbr_read,&disk); CHECK(root);
    CHECK(mbr_scan(root,&table)==MBR_OK && table.count==1);
    struct block_device *collision=block_register("mbrfixturep1",512,1,mbr_read,&disk); CHECK(collision);
    CHECK(mbr_publish(root,&table)==MBR_LIMIT && block_unregister(collision));
    CHECK(mbr_publish(root,&table)==MBR_OK);
    struct block_device *part=0;
    for (unsigned int i=0;i<BLOCK_LIMIT;++i) { struct block_device *candidate=block_at(i); if (candidate && candidate->parent==root) { part=candidate; break; } }
    CHECK(part && !part->writable && !part->flushable && !part->write && !part->flush);
    uint8_t read[512]; CHECK(block_read(part,0,1,read,sizeof(read))==BLOCK_OK && read[0]==0x6d);
    CHECK(block_write(part,0,1,read,sizeof(read))==BLOCK_UNSUPPORTED && block_flush(part)==BLOCK_UNSUPPORTED);
    CHECK(block_unregister(part) && block_unregister(root));
    return 0;
}
