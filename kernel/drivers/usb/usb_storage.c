#include <seyrix/usb_storage.h>
#include <seyrix/usb.h>
#include <seyrix/memory.h>
static uint32_t le32(const uint8_t *p) { return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void putle(uint8_t *p,uint32_t v) { for (unsigned int i=0;i<4;++i) { p[i]=(uint8_t)v; v>>=8; } }
static uint64_t be(const uint8_t *p,unsigned int n) { uint64_t v=0; while (n--) { v=(v<<8)|*p++; } return v; }
static void putbe(uint8_t *p,uint64_t v,unsigned int n) { while (n) { p[--n]=(uint8_t)v; v>>=8; } }
bool usb_storage_configuration(const uint8_t *d,size_t n,struct usb_storage_interface *out)
{
    /* Reuse the common structural validator, including interface/alternate
     * uniqueness and endpoint counts; select BOT separately from HID. */
    struct usb_keyboard_interface ignored;
    if (!out || !usb_configuration(d,n,8,&ignored)) { return false; }
    *out=(struct usb_storage_interface){0};
    bool candidate=false, found=false;
    unsigned int endpoints=0; uint8_t last_endpoint=0;
    struct usb_storage_interface s={0};
    for (size_t at=9;at<n;at+=d[at]) {
        if (d[at+1]==4) {
            if (candidate) {
                if (endpoints!=2 || !s.in || !s.out) { return false; }
                if (!found) { *out=s; found=true; }
            }
            candidate=!d[at+3] && d[at+5]==8 && d[at+6]==6 && d[at+7]==0x50;
            last_endpoint=0;
            endpoints=0; s=(struct usb_storage_interface){.configuration=d[5],.interface=d[at+2]};
        } else if (d[at+1]==5 && candidate) {
            uint16_t packet=(uint16_t)(d[at+4]|(uint16_t)d[at+5]<<8);
            if (d[at+3]!=2 || packet<8 || packet>1024 || (packet&(packet-1))) { return false; }
            ++endpoints;
            last_endpoint=d[at+2];
            if (d[at+2]&128) { if (s.in) { return false; } s.in=d[at+2]; s.in_packet=packet; }
            else { if (s.out) { return false; } s.out=d[at+2]; s.out_packet=packet; }
        } else if (d[at+1]==0x30 && candidate) {
            if (d[at]!=6 || !last_endpoint || d[at+2]>15 || d[at+3] || d[at+4] || d[at+5]) { return false; }
            if (last_endpoint&128) { if (s.in_companion) { return false; } s.in_companion=true; s.in_burst=d[at+2]; }
            else { if (s.out_companion) { return false; } s.out_companion=true; s.out_burst=d[at+2]; }
            last_endpoint=0;
        } else { last_endpoint=0; }
    }
    if (candidate) {
        if (endpoints!=2 || !s.in || !s.out) { return false; }
        if (!found) { *out=s; }
    }
    return true;
}
static bool command_allowed(const uint8_t *c,unsigned int n,uint32_t bytes)
{
    if (!c || !n || n>16) { return false; }
    switch (c[0]) {
    case 0: return n==6 && !bytes;
    case 0x12: return n==6 && bytes==36 && c[4]==36 && !c[1];
    case 3: return n==6 && bytes==18 && c[4]==18 && !c[1];
    case 0x25: return n==10 && bytes==8;
    case 0x9e: return n==16 && c[1]==0x10 && bytes==32 && be(c+10,4)==32;
    case 0x1a: return n==6 && bytes==4 && c[4]==4 && c[2]==0x3f;
    case 0xa3: return n==12 && c[1]==0x0c && c[2]==1 && c[3]==0x35 && bytes==4 && be(c+6,4)==4;
    case 0x35: return n==10 && !bytes && !c[1];
    case 0x2a:
    case 0x28: return n==10 && bytes && be(c+7,2);
    case 0x8a:
    case 0x88: return n==16 && bytes && be(c+10,4);
    default: return false;
    }
}
bool usb_cbw(uint8_t out[31],uint32_t tag,const uint8_t *c,unsigned int n,uint32_t bytes)
{
    if (!out || !tag || !command_allowed(c,n,bytes)) { return false; }
    memset(out,0,31); putle(out,UINT32_C(0x43425355)); putle(out+4,tag); putle(out+8,bytes);
    out[12]=bytes && c[0]!=0x2a && c[0]!=0x8a ? 0x80 : 0; out[14]=(uint8_t)n; memcpy(out+15,c,n); return true;
}
enum usb_scsi_result usb_csw(const uint8_t *d,size_t n,uint32_t tag,uint32_t bytes,uint32_t actual)
{
    if (!d || n!=13 || le32(d)!=UINT32_C(0x53425355) || le32(d+4)!=tag ||
        actual>bytes || le32(d+8)>bytes || d[12]>1) { return USB_SCSI_TRANSPORT; }
    /* A failed command may have transported bytes it did not process. */
    if (d[12]) { return USB_SCSI_FAILED; }
    if (le32(d+8)!=bytes-actual || actual!=bytes) { return USB_SCSI_TRANSPORT; }
    return USB_SCSI_OK;
}
bool usb_sense_parse(const uint8_t *d,size_t n,struct usb_sense *s)
{
    if (!d || !s || n<8) { return false; }
    if ((d[0]&0x7f)==0x70 || (d[0]&0x7f)==0x71) {
        if (n<14 || d[7]<6 || (size_t)d[7]+8>n) { return false; }
        *s=(struct usb_sense){(uint8_t)(d[2]&15),d[12],d[13]}; return true;
    }
    if (d[0]==0x72 || d[0]==0x73) {
        if ((size_t)d[7]+8>n) { return false; }
        *s=(struct usb_sense){(uint8_t)(d[1]&15),d[2],d[3]}; return true;
    }
    return false;
}
bool usb_capacity(const uint8_t *d,size_t n,bool large,uint64_t *blocks,uint32_t *sector)
{
    if (!d || !blocks || !sector || n!=(large ? 32u : 8u)) { return false; }
    uint64_t last=be(d,large ? 8 : 4); uint32_t size=(uint32_t)be(d+(large ? 8 : 4),4);
    if ((!large && last==UINT32_MAX) || last==UINT64_MAX || (size!=512 && size!=4096) || last+1>UINT64_MAX/size) { return false; }
    *blocks=last+1; *sector=size; return true;
}
bool usb_read_cdb(uint8_t c[16],unsigned int *n,uint64_t lba,uint32_t count,uint64_t blocks)
{
    if (!c || !n || !count || lba>=blocks || count>blocks-lba) { return false; }
    memset(c,0,16);
    if (lba<=UINT32_MAX && count<=65535 && count-1<=UINT32_MAX-lba) {
        c[0]=0x28; putbe(c+2,lba,4); putbe(c+7,count,2); *n=10;
    } else { c[0]=0x88; putbe(c+2,lba,8); putbe(c+10,count,4); *n=16; }
    return true;
}
static enum usb_scsi_result transport_error(struct usb_bot *b,enum usb_bulk_result r)
{
    if (r==USB_BULK_GONE || r==USB_BULK_TIMEOUT) { b->online=false; return r==USB_BULK_TIMEOUT ? USB_SCSI_TIMEOUT : USB_SCSI_GONE; }
    if (!b->reset(b->context)) { b->online=false; }
    return USB_SCSI_TRANSPORT;
}
enum usb_scsi_result usb_bot_command(struct usb_bot *b,const uint8_t *c,unsigned int n,void *data,size_t length)
{
    uint8_t cbw[31],csw[13]; size_t actual=0, received=0;
    if (!b || !b->online) { return USB_SCSI_GONE; }
    if (c && n && (((c[0]==0x28 || c[0]==0x2a) && n==10) || ((c[0]==0x88 || c[0]==0x8a) && n==16))) {
        uint64_t count=be(c+(n==10 ? 7 : 10),n==10 ? 2 : 4);
        uint64_t lba=be(c+2,n==10 ? 4 : 8);
        if (!b->sector || !count || count>UINT32_MAX/b->sector || length!=count*b->sector ||
            lba>=b->blocks || count>b->blocks-lba) { return USB_SCSI_TRANSPORT; }
    }
    if (!b->bulk || !b->clear || !b->reset || length>4096 || (length && !data) || b->tag==UINT32_MAX ||
        !usb_cbw(cbw,++b->tag,c,n,(uint32_t)length)) { return USB_SCSI_TRANSPORT; }
    enum usb_bulk_result r=b->bulk(b->context,false,cbw,31,&actual);
    if (r!=USB_BULK_OK || actual!=31) { return transport_error(b,r); }
    if (length) {
        bool input=c[0]!=0x2a && c[0]!=0x8a;
        r=b->bulk(b->context,input,data,length,&received);
        if (r==USB_BULK_STALL) { if (!b->clear(b->context,input)) { return transport_error(b,r); } }
        else if (r!=USB_BULK_OK) { return transport_error(b,r); }
        if (received>length) { return transport_error(b,USB_BULK_IO); }
    }
    r=b->bulk(b->context,true,csw,13,&actual);
    if (r==USB_BULK_STALL && b->clear(b->context,true)) { r=b->bulk(b->context,true,csw,13,&actual); }
    if (r!=USB_BULK_OK) { return transport_error(b,r); }
    enum usb_scsi_result result=usb_csw(csw,actual,b->tag,(uint32_t)length,(uint32_t)received);
    if (result==USB_SCSI_TRANSPORT) { return transport_error(b,USB_BULK_IO); }
    return result;
}
enum usb_scsi_result usb_scsi_command(struct usb_bot *b,const uint8_t *c,unsigned int n,void *data,size_t length)
{
    enum usb_scsi_result r=usb_bot_command(b,c,n,data,length);
    if (r==USB_SCSI_FAILED) {
        uint8_t sense[18],request[6]={3,0,0,0,18,0};
        if (usb_bot_command(b,request,6,sense,18)!=USB_SCSI_OK || !usb_sense_parse(sense,18,&b->sense)) { b->sense=(struct usb_sense){0xff,0,0}; }
    }
    return r;
}
enum block_result usb_scsi_sync_cache(struct usb_bot *b)
{
    uint8_t command[10]={0x35}; enum usb_scsi_result r=usb_scsi_command(b,command,10,0,0);
    if(r==USB_SCSI_OK)return BLOCK_OK;
    if(r==USB_SCSI_FAILED&&b->sense.key==5&&(b->sense.asc==0x20||b->sense.asc==0x24))return BLOCK_UNSUPPORTED;
    if(r==USB_SCSI_TIMEOUT)return BLOCK_TIMEOUT;
    if(r==USB_SCSI_GONE)return BLOCK_OFFLINE;
    return r==USB_SCSI_FAILED?BLOCK_IO:BLOCK_WRITE_UNKNOWN;
}
bool usb_scsi_discover(struct usb_bot *b)
{
    uint8_t data[36],inquiry[6]={0x12,0,0,0,36,0},tur[6]={0};
    if (usb_scsi_command(b,inquiry,6,data,36)!=USB_SCSI_OK || data[0]!=0 || data[4]<31 || (data[1]&0x7f)) { return false; }
    b->removable=(data[1]&128)!=0;
    bool ready=false;
    for (unsigned int attempt=0;attempt<20;++attempt) {
        enum usb_scsi_result r=usb_scsi_command(b,tur,6,0,0);
        if (r==USB_SCSI_OK) { ready=true; break; }
        if (r!=USB_SCSI_FAILED || (b->sense.key!=6 && !(b->sense.key==2 && b->sense.asc==4))) { return false; }
        if (attempt<19 && b->delay) { b->delay(b->context); }
    }
    if (!ready) { return false; }
    uint8_t mode[6]={0x1a,0,0x3f,0,4,0};
    b->writable=usb_scsi_command(b,mode,6,data,4)==USB_SCSI_OK && data[0]>=3 && !(data[2]&0x80);
    uint8_t supported[12]={0xa3,0x0c,1,0x35,0,0,0,0,0,4,0,0};
    b->flushable=usb_scsi_command(b,supported,12,data,4)==USB_SCSI_OK && ((data[1]&7)==3 || (data[1]&7)==5) && be(data+2,2)==10;
    /* Older SBC devices may lack REPORT SUPPORTED OPERATION CODES. A
     * successful non-data, non-IMMED synchronization proves support. This
     * probe is never sent to a write-protected/unknown-protection device. */
#ifndef SEYRIX_PHYSICAL_WRITE
    if (b->writable && !b->flushable && b->online) {
        b->flushable=usb_scsi_sync_cache(b)==BLOCK_OK;
    }
#endif
    uint8_t capacity[10]={0x25};
    if (usb_scsi_command(b,capacity,10,data,8)!=USB_SCSI_OK) { return false; }
    if (be(data,4)==UINT32_MAX) {
        uint8_t large[16]={0x9e,0x10}; large[13]=32;
        if (usb_scsi_command(b,large,16,data,32)!=USB_SCSI_OK) { return false; }
        return usb_capacity(data,32,true,&b->blocks,&b->sector);
    }
    return usb_capacity(data,8,false,&b->blocks,&b->sector);
}
