#include <seyrix/usb_storage.h>
#include <seyrix/usb.h>
#include <seyrix/memory.h>
#include <seyrix/log.h>
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
#include <usb_storage_write_config.h>
#endif
static uint32_t le32(const uint8_t *p) { return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static void putle(uint8_t *p,uint32_t v) { for (unsigned int i=0;i<4;++i) { p[i]=(uint8_t)v; v>>=8; } }
static uint64_t be(const uint8_t *p,unsigned int n) { uint64_t v=0; while (n--) { v=(v<<8)|*p++; } return v; }
static void putbe(uint8_t *p,uint64_t v,unsigned int n) { while (n) { p[--n]=(uint8_t)v; v>>=8; } }
static bool zero(const uint8_t *p,unsigned int n) { for (unsigned int i=0;i<n;++i) { if (p[i]) { return false; } } return true; }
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
            endpoints=0; s=(struct usb_storage_interface){.configuration=d[5],.interface=d[at+2],
                .class_code=d[at+5],.subclass=d[at+6],.protocol=d[at+7]};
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
    case 0: return n==6 && !bytes && zero(c+1,5);
    case 0x12:
        if (n!=6 || c[3] || c[5]) { return false; }
        if (!c[1]) { return c[2]==0 && c[4]==36 && bytes==36; }
#if defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) || defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) || defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
        return c[1]==1 && (c[2]==0x80 || c[2]==0x83) && c[4] && bytes==c[4];
#else
        return false;
#endif
    case 3: return n==6 && bytes==18 && c[1]==0 && c[2]==0 && c[3]==0 && c[4]==18 && c[5]==0;
    case 0x25: return n==10 && bytes==8 && zero(c+1,9);
    case 0x9e: return n==16 && c[1]==0x10 && zero(c+2,8) && be(c+10,4)==32 && c[14]==0 && c[15]==0 && bytes==32;
    case 0x28: return n==10 && c[1]==0 && be(c+7,2) && c[6]==0 && c[9]==0 && bytes;
    case 0x88: return n==16 && c[1]==0 && be(c+10,4) && c[14]==0 && c[15]==0 && bytes;
    default: return false;
    }
}
bool usb_cbw(uint8_t out[31],uint32_t tag,const uint8_t *c,unsigned int n,uint32_t bytes)
{
    if (!out || !tag || !command_allowed(c,n,bytes)) { return false; }
    memset(out,0,31); putle(out,UINT32_C(0x43425355)); putle(out+4,tag); putle(out+8,bytes);
    out[12]=bytes ? 0x80 : 0; out[14]=(uint8_t)n; memcpy(out+15,c,n); return true;
}
enum usb_scsi_result usb_csw(const uint8_t *d,size_t n,uint32_t tag,uint32_t bytes,uint32_t actual)
{
    if (!d || n!=13 || le32(d)!=UINT32_C(0x53425355) || le32(d+4)!=tag ||
        actual>bytes || le32(d+8)>bytes || d[12]>1) { return USB_SCSI_TRANSPORT; }
    if (le32(d+8)!=bytes-actual) { return USB_SCSI_TRANSPORT; }
    /* A failed command may have transported bytes it did not process. The
     * valid CSW is useful evidence, but it does not prove that WRITE changed
     * no media blocks. */
    if (d[12]) { return USB_SCSI_FAILED; }
    if (actual!=bytes) { return USB_SCSI_TRANSPORT; }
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
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    /* A physical preflight classifies transport failures and stops. It never
     * issues BOT reset recovery or retries after an uncertain transfer. */
    b->online=false;
    return USB_SCSI_TRANSPORT;
#else
    if (!b->reset(b->context)) { b->online=false; }
    return USB_SCSI_TRANSPORT;
#endif
}
enum usb_scsi_result usb_bot_command(struct usb_bot *b,const uint8_t *c,unsigned int n,void *data,size_t length)
{
    uint8_t cbw[31],csw[13]; size_t actual=0, received=0;
    if (!b || !b->online) { return USB_SCSI_GONE; }
    if (c && n && ((c[0]==0x28 && n==10) || (c[0]==0x88 && n==16))) {
        uint64_t count=be(c+(n==10 ? 7 : 10),n==10 ? 2 : 4);
        uint64_t lba=be(c+2,n==10 ? 4 : 8);
        if (!b->sector || !count || count>UINT32_MAX/b->sector || length!=count*b->sector ||
            lba>=b->blocks || count>b->blocks-lba) { return USB_SCSI_TRANSPORT; }
    }
    if (!b->bulk || !b->clear || !b->reset || length>
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
        16384 ||
#else
        4096 ||
#endif
        (length && !data) || b->tag==UINT32_MAX ||
        !usb_cbw(cbw,++b->tag,c,n,(uint32_t)length)) { return USB_SCSI_TRANSPORT; }
    enum usb_bulk_result r=b->bulk(b->context,false,cbw,31,&actual);
    if (r!=USB_BULK_OK || actual!=31) { return transport_error(b,r); }
    if (length) {
        size_t offset=0;
        while (offset<length) {
            size_t chunk=length-offset>4096 ? 4096 : length-offset, piece=0;
            r=b->bulk(b->context,true,(uint8_t *)data+offset,chunk,&piece);
            if (r==USB_BULK_STALL) {
                if (!b->clear(b->context,true)) { return transport_error(b,r); }
                break;
            }
            if (r!=USB_BULK_OK) { return transport_error(b,r); }
            if (piece>chunk || piece>length-offset) { return transport_error(b,USB_BULK_IO); }
            received+=piece; offset+=piece;
            if (piece!=chunk) { break; }
        }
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
static void inquiry_text(char *out,size_t capacity,const uint8_t *source,size_t length)
{
    size_t n=length<capacity-1?length:capacity-1;
    while (n && source[n-1]==' ') { --n; }
    for (size_t i=0;i<n;++i) { uint8_t c=source[i]; out[i]=(char)(c>=32 && c<=126 ? c : '?'); }
    out[n]=0;
}
const char *usb_scsi_result_name(enum usb_scsi_result result)
{
    switch (result) {
    case USB_SCSI_OK: return "OK";
    case USB_SCSI_FAILED: return "SCSI_COMMAND_FAILED";
    case USB_SCSI_TRANSPORT: return "USB_BOT_PROTOCOL_OR_TRANSFER_FAILURE";
    case USB_SCSI_TIMEOUT: return "USB_TRANSPORT_TIMEOUT";
    case USB_SCSI_GONE: return "USB_DEVICE_GONE";
    }
    return "UNKNOWN";
}
const char *usb_scsi_discovery_stage_name(enum usb_scsi_discovery_stage stage)
{
    switch (stage) {
    case USB_SCSI_DISCOVERY_NONE: return "NONE";
    case USB_SCSI_DISCOVERY_INQUIRY: return "SCSI_INQUIRY";
    case USB_SCSI_DISCOVERY_TEST_UNIT_READY: return "SCSI_TEST_UNIT_READY";
    case USB_SCSI_DISCOVERY_READ_CAPACITY10: return "SCSI_READ_CAPACITY_10";
    case USB_SCSI_DISCOVERY_READ_CAPACITY16: return "SCSI_READ_CAPACITY_16";
    }
    return "UNKNOWN";
}
const char *usb_scsi_discovery_failure_name(enum usb_scsi_discovery_failure failure)
{
    switch (failure) {
    case USB_SCSI_DISCOVERY_NO_FAILURE: return "NONE";
    case USB_SCSI_DISCOVERY_TRANSPORT_FAILURE: return "USB_TRANSPORT_FAILURE";
    case USB_SCSI_DISCOVERY_COMMAND_REJECTED: return "SCSI_COMMAND_REJECTED";
    case USB_SCSI_DISCOVERY_DEVICE_NOT_READY: return "SCSI_DEVICE_NOT_READY";
    case USB_SCSI_DISCOVERY_INVALID_RESPONSE: return "INVALID_SCSI_RESPONSE";
    }
    return "UNKNOWN";
}
const char *usb_storage_identity_failure_name(enum usb_storage_identity_failure failure)
{
    switch (failure) {
    case USB_STORAGE_IDENTITY_NO_FAILURE: return "NONE";
    case USB_STORAGE_IDENTITY_TRANSPORT_FAILURE: return "USB_TRANSPORT_FAILURE";
    case USB_STORAGE_IDENTITY_COMMAND_REJECTED: return "SCSI_COMMAND_REJECTED";
    case USB_STORAGE_IDENTITY_INVALID_RESPONSE: return "INVALID_VPD_RESPONSE";
    }
    return "UNKNOWN";
}
static void discovery_failed(struct usb_bot *b,enum usb_scsi_discovery_stage stage,
    enum usb_scsi_discovery_failure failure,enum usb_scsi_result result)
{
    b->discovery_stage=stage; b->discovery_failure=failure; b->discovery_result=result;
}
static enum usb_scsi_discovery_failure discovery_command_failure(struct usb_bot *b,enum usb_scsi_result result)
{
    return result==USB_SCSI_FAILED && b->online ? USB_SCSI_DISCOVERY_COMMAND_REJECTED : USB_SCSI_DISCOVERY_TRANSPORT_FAILURE;
}
bool usb_scsi_discover(struct usb_bot *b)
{
    uint8_t data[36],inquiry[6]={0x12,0,0,0,36,0},tur[6]={0};
    if (!b) { return false; }
    b->discovery_stage=USB_SCSI_DISCOVERY_NONE;
    b->discovery_failure=USB_SCSI_DISCOVERY_NO_FAILURE;
    b->discovery_result=USB_SCSI_OK;
    b->inquiry_valid=false; b->geometry_valid=false; b->blocks=0; b->sector=0;
    enum usb_scsi_result result=usb_scsi_command(b,inquiry,6,data,36);
    if (result!=USB_SCSI_OK) {
        discovery_failed(b,USB_SCSI_DISCOVERY_INQUIRY,discovery_command_failure(b,result),result);
        return false;
    }
    if (data[0]!=0 || data[4]<31 || (data[1]&0x7f)) {
        discovery_failed(b,USB_SCSI_DISCOVERY_INQUIRY,USB_SCSI_DISCOVERY_INVALID_RESPONSE,USB_SCSI_OK);
        return false;
    }
    b->inquiry_valid=true;
    b->removable=(data[1]&128)!=0;
    inquiry_text(b->vendor,sizeof(b->vendor),data+8,8);
    inquiry_text(b->product,sizeof(b->product),data+16,16);
    inquiry_text(b->revision,sizeof(b->revision),data+32,4);
    bool ready=false;
    for (unsigned int attempt=0;attempt<20;++attempt) {
        result=usb_scsi_command(b,tur,6,0,0);
        if (result==USB_SCSI_OK) { ready=true; break; }
        if (result!=USB_SCSI_FAILED || !b->online) {
            discovery_failed(b,USB_SCSI_DISCOVERY_TEST_UNIT_READY,USB_SCSI_DISCOVERY_TRANSPORT_FAILURE,result);
            return false;
        }
        if (b->sense.key!=6 && !(b->sense.key==2 && b->sense.asc==4)) {
            discovery_failed(b,USB_SCSI_DISCOVERY_TEST_UNIT_READY,USB_SCSI_DISCOVERY_COMMAND_REJECTED,result);
            return false;
        }
        if (attempt<19 && b->delay) { b->delay(b->context); }
    }
    if (!ready) {
        discovery_failed(b,USB_SCSI_DISCOVERY_TEST_UNIT_READY,USB_SCSI_DISCOVERY_DEVICE_NOT_READY,USB_SCSI_FAILED);
        return false;
    }
    uint8_t capacity[10]={0x25};
    result=usb_scsi_command(b,capacity,10,data,8);
    if (result!=USB_SCSI_OK) {
        discovery_failed(b,USB_SCSI_DISCOVERY_READ_CAPACITY10,discovery_command_failure(b,result),result);
        return false;
    }
    if (be(data,4)==UINT32_MAX) {
        uint8_t large[16]={0x9e,0x10}; large[13]=32;
        result=usb_scsi_command(b,large,16,data,32);
        if (result!=USB_SCSI_OK) {
            discovery_failed(b,USB_SCSI_DISCOVERY_READ_CAPACITY16,discovery_command_failure(b,result),result);
            return false;
        }
        b->geometry_valid=usb_capacity(data,32,true,&b->blocks,&b->sector);
        if (!b->geometry_valid) { discovery_failed(b,USB_SCSI_DISCOVERY_READ_CAPACITY16,USB_SCSI_DISCOVERY_INVALID_RESPONSE,USB_SCSI_OK); }
        return b->geometry_valid;
    }
    b->geometry_valid=usb_capacity(data,8,false,&b->blocks,&b->sector);
    if (!b->geometry_valid) { discovery_failed(b,USB_SCSI_DISCOVERY_READ_CAPACITY10,USB_SCSI_DISCOVERY_INVALID_RESPONSE,USB_SCSI_OK); }
    return b->geometry_valid;
}

#if defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) || defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) || defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
static bool identity_inquiry_page(struct usb_bot *b,uint8_t page,uint8_t out[255],size_t *length)
{
    uint8_t cdb[6]={0x12,1,page,0,4,0},header[4];
    if (!b || !out || !length || (page!=0x80 && page!=0x83)) { return false; }
    *length=0;
    enum usb_scsi_result result=usb_scsi_command(b,cdb,6,header,sizeof(header));
    /* VPD support is optional. Treat only an explicit ILLEGAL REQUEST for an
     * unsupported command/field as absence; transport and other target errors
     * still reject the identity probe. */
    if (result==USB_SCSI_FAILED && b->sense.key==5 &&
        (b->sense.asc==0x20 || b->sense.asc==0x24)) { *length=0; return true; }
    if (result!=USB_SCSI_OK) {
        b->identity_failure=(result==USB_SCSI_FAILED && b->online) ? USB_STORAGE_IDENTITY_COMMAND_REJECTED : USB_STORAGE_IDENTITY_TRANSPORT_FAILURE;
        b->identity_result=result; b->identity_failure_page=page;
        log_hex("USB VPD query result: ",result);
        log_hex("USB VPD page: ",page);
        log_hex("USB VPD sense key: ",b->sense.key);
        log_hex("USB VPD sense ASC: ",b->sense.asc);
        log_hex("USB VPD sense ASCQ: ",b->sense.ascq);
        return false;
    }
    if (header[1]!=page || header[0]!=0) {
        b->identity_failure=USB_STORAGE_IDENTITY_INVALID_RESPONSE; b->identity_result=USB_SCSI_OK; b->identity_failure_page=page;
        log_hex("USB VPD header peripheral type: ",header[0]);
        log_hex("USB VPD header page: ",header[1]);
        return false;
    }
    size_t payload=((size_t)header[2]<<8)|header[3];
    if (!payload || payload>251) {
        b->identity_failure=USB_STORAGE_IDENTITY_INVALID_RESPONSE; b->identity_result=USB_SCSI_OK; b->identity_failure_page=page;
        log_hex("USB VPD page length rejected: ",payload);
        log_hex("USB VPD page: ",page);
        return false;
    }
    size_t total=payload+4;
    cdb[4]=(uint8_t)total;
    result=usb_scsi_command(b,cdb,6,out,total);
    if (result!=USB_SCSI_OK) {
        b->identity_failure=(result==USB_SCSI_FAILED && b->online) ? USB_STORAGE_IDENTITY_COMMAND_REJECTED : USB_STORAGE_IDENTITY_TRANSPORT_FAILURE;
        b->identity_result=result; b->identity_failure_page=page;
        return false;
    }
    if (out[0]!=0 || out[1]!=page || ((((size_t)out[2]<<8)|out[3])+4)!=total) {
        b->identity_failure=USB_STORAGE_IDENTITY_INVALID_RESPONSE; b->identity_result=USB_SCSI_OK; b->identity_failure_page=page;
        return false;
    }
    *length=total; return true;
}
bool usb_storage_identity_vpd(struct usb_bot *b,uint8_t page80[255],size_t *length80,
                              uint8_t page83[255],size_t *length83)
{
    if (!b || !page80 || !length80 || !page83 || !length83) { return false; }
    b->identity_failure=USB_STORAGE_IDENTITY_NO_FAILURE; b->identity_result=USB_SCSI_OK; b->identity_failure_page=0;
    return identity_inquiry_page(b,0x80,page80,length80) &&
        identity_inquiry_page(b,0x83,page83,length83);
}
#endif

#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
static void log_experimental_cdb(const char *label,const uint8_t *cdb,size_t length)
{
    static const char digits[]="0123456789abcdef";
    char text[33];
    if (!cdb || !length || length>16) { return; }
    for (size_t i=0;i<length;++i) { text[i*2]=digits[cdb[i]>>4]; text[i*2+1]=digits[cdb[i]&15]; }
    text[length*2]='\n'; text[length*2+1]=0; log_text(label); log_text(text);
}

static enum usb_storage_experiment_transport experiment_bulk_failure(enum usb_bulk_result result)
{
    if (result==USB_BULK_TIMEOUT) { return USB_STORAGE_TRANSPORT_XHCI_COMPLETION_UNCERTAIN; }
    if (result==USB_BULK_GONE) { return USB_STORAGE_TRANSPORT_DEVICE_GONE; }
    return USB_STORAGE_TRANSPORT_BULK_ERROR_COMPLETED;
}
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
static enum usb_storage_experiment_fault_point experiment_fault_point(enum usb_storage_experiment_operation op,unsigned int stage)
{
    if (op==USB_STORAGE_EXPERIMENT_OP_WRITE) {
        return stage==0 ? USB_STORAGE_FAULT_POINT_WRITE_CBW : stage==1 ? USB_STORAGE_FAULT_POINT_WRITE_DATA_OUT : USB_STORAGE_FAULT_POINT_WRITE_CSW;
    }
    if (op==USB_STORAGE_EXPERIMENT_OP_FLUSH) {
        return stage==0 ? USB_STORAGE_FAULT_POINT_FLUSH_CBW : USB_STORAGE_FAULT_POINT_FLUSH_CSW;
    }
    if (op==USB_STORAGE_EXPERIMENT_OP_READBACK) {
        return stage==0 ? USB_STORAGE_FAULT_POINT_READBACK_CBW : stage==1 ? USB_STORAGE_FAULT_POINT_READBACK_DATA_IN : USB_STORAGE_FAULT_POINT_READBACK_CSW;
    }
    return USB_STORAGE_FAULT_POINT_NONE;
}
#endif
static enum usb_storage_experiment_transport_stage experiment_stage(enum usb_storage_experiment_operation op,unsigned int stage)
{
    if (op==USB_STORAGE_EXPERIMENT_OP_PREWRITE_READ) { return USB_STORAGE_STAGE_PREWRITE_READ; }
    if (op==USB_STORAGE_EXPERIMENT_OP_WRITE) {
        return stage==0 ? USB_STORAGE_STAGE_WRITE_CBW : stage==1 ? USB_STORAGE_STAGE_WRITE_DATA_OUT : USB_STORAGE_STAGE_WRITE_CSW;
    }
    if (op==USB_STORAGE_EXPERIMENT_OP_FLUSH) {
        return stage==0 ? USB_STORAGE_STAGE_FLUSH_CBW : USB_STORAGE_STAGE_FLUSH_CSW;
    }
    return stage==0 ? USB_STORAGE_STAGE_READBACK_CBW : stage==1 ? USB_STORAGE_STAGE_READBACK_DATA_IN : USB_STORAGE_STAGE_READBACK_CSW;
}
const char *usb_storage_experiment_transport_name(enum usb_storage_experiment_transport value)
{
    switch (value) {
    case USB_STORAGE_TRANSPORT_OK: return "ok";
    case USB_STORAGE_TRANSPORT_DEVICE_FAILED: return "device_failed_valid_csw";
    case USB_STORAGE_TRANSPORT_BULK_ERROR_COMPLETED: return "bulk_error_completion_known";
    case USB_STORAGE_TRANSPORT_DEVICE_GONE: return "device_gone";
    case USB_STORAGE_TRANSPORT_XHCI_COMPLETION_UNCERTAIN: return "xhci_completion_uncertain";
    case USB_STORAGE_TRANSPORT_BOT_PROTOCOL_ERROR: return "bot_protocol_error";
    case USB_STORAGE_TRANSPORT_FAULT_GATE_FAILED: return "fault_gate_failed";
    }
    return "invalid";
}
const char *usb_storage_experiment_stage_name(enum usb_storage_experiment_transport_stage value)
{
    switch (value) {
    case USB_STORAGE_STAGE_NONE: return "none";
    case USB_STORAGE_STAGE_PREWRITE_READ: return "prewrite_read";
    case USB_STORAGE_STAGE_WRITE_CBW: return "write_cbw";
    case USB_STORAGE_STAGE_WRITE_DATA_OUT: return "write_data_out";
    case USB_STORAGE_STAGE_WRITE_CSW: return "write_csw";
    case USB_STORAGE_STAGE_FLUSH_CBW: return "flush_cbw";
    case USB_STORAGE_STAGE_FLUSH_CSW: return "flush_csw";
    case USB_STORAGE_STAGE_READBACK_CBW: return "readback_cbw";
    case USB_STORAGE_STAGE_READBACK_DATA_IN: return "readback_data_in";
    case USB_STORAGE_STAGE_READBACK_CSW: return "readback_csw";
    }
    return "invalid";
}
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
const char *usb_storage_experiment_fault_point_name(enum usb_storage_experiment_fault_point value)
{
    switch (value) {
    case USB_STORAGE_FAULT_POINT_NONE: return "none";
    case USB_STORAGE_FAULT_POINT_WRITE_CBW: return "write_cbw";
    case USB_STORAGE_FAULT_POINT_WRITE_DATA_OUT: return "write_data_out";
    case USB_STORAGE_FAULT_POINT_WRITE_CSW: return "write_csw";
    case USB_STORAGE_FAULT_POINT_FLUSH_CBW: return "flush_cbw";
    case USB_STORAGE_FAULT_POINT_FLUSH_CSW: return "flush_csw";
    case USB_STORAGE_FAULT_POINT_READBACK_CBW: return "readback_cbw";
    case USB_STORAGE_FAULT_POINT_READBACK_DATA_IN: return "readback_data_in";
    case USB_STORAGE_FAULT_POINT_READBACK_CSW: return "readback_csw";
    case USB_STORAGE_FAULT_POINT_AFTER_WRITE_DATA: return "after_write_data_before_csw";
    case USB_STORAGE_FAULT_POINT_BEFORE_READBACK: return "before_readback_cbw";
    }
    return "invalid";
}
#endif
static enum usb_storage_experiment_transport experimental_exchange(struct usb_bot *b,const uint8_t *c,unsigned int n,
    void *data,size_t length,bool input,enum usb_storage_experiment_operation op,
    enum usb_storage_experiment_transport_stage *failed_stage)
{
    if (failed_stage) { *failed_stage=USB_STORAGE_STAGE_NONE; }
    if (!b || !b->online || !b->bulk || !c || (n!=10 && n!=16) || length>4096 ||
        (length && !data) || b->tag==UINT32_MAX) { return USB_STORAGE_TRANSPORT_BOT_PROTOCOL_ERROR; }
    uint8_t cbw[31]={0},csw[13]={0}; size_t actual=0,transferred=0;
    uint32_t tag=++b->tag;
    putle(cbw,UINT32_C(0x43425355)); putle(cbw+4,tag); putle(cbw+8,(uint32_t)length);
    cbw[12]=length && input ? 0x80 : 0; cbw[14]=(uint8_t)n; memcpy(cbw+15,c,n);
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    enum usb_storage_experiment_fault_point point=experiment_fault_point(op,0);
    b->fault_point=(uint8_t)point;
#endif
    enum usb_bulk_result bulk_result=b->bulk(b->context,false,cbw,sizeof(cbw),&actual);
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    b->fault_point=USB_STORAGE_FAULT_POINT_NONE;
#endif
    if (bulk_result!=USB_BULK_OK) {
        if (failed_stage) { *failed_stage=experiment_stage(op,0); }
        return experiment_bulk_failure(bulk_result);
    }
    if (actual!=sizeof(cbw)) {
        if (failed_stage) { *failed_stage=experiment_stage(op,0); }
        return USB_STORAGE_TRANSPORT_BULK_ERROR_COMPLETED;
    }
    if (length) {
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
        point=experiment_fault_point(op,1);
        b->fault_point=(uint8_t)point;
#endif
        bulk_result=b->bulk(b->context,input,data,length,&transferred);
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
        b->fault_point=USB_STORAGE_FAULT_POINT_NONE;
#endif
        if (bulk_result!=USB_BULK_OK) {
            if (failed_stage) { *failed_stage=experiment_stage(op,1); }
            return experiment_bulk_failure(bulk_result);
        }
        if (transferred!=length) {
            if (!input) {
                if (failed_stage) { *failed_stage=experiment_stage(op,1); }
                return USB_STORAGE_TRANSPORT_BULK_ERROR_COMPLETED;
            }
            /* BOT permits a short data-IN stage. Read its CSW before deciding
             * whether the target reported a clean SCSI failure or a protocol
             * inconsistency. */
        }
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
        if (op==USB_STORAGE_EXPERIMENT_OP_WRITE && b->fault_gate &&
            !b->fault_gate(b->context,USB_STORAGE_FAULT_POINT_AFTER_WRITE_DATA)) {
            if (failed_stage) { *failed_stage=USB_STORAGE_STAGE_WRITE_CSW; }
            return USB_STORAGE_TRANSPORT_FAULT_GATE_FAILED;
        }
#endif
    }
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    point=experiment_fault_point(op,length ? 2u : 1u);
    b->fault_point=(uint8_t)point;
#endif
    bulk_result=b->bulk(b->context,true,csw,sizeof(csw),&actual);
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    b->fault_point=USB_STORAGE_FAULT_POINT_NONE;
#endif
    if (bulk_result!=USB_BULK_OK) {
        if (failed_stage) { *failed_stage=experiment_stage(op,length ? 2u : 1u); }
        return experiment_bulk_failure(bulk_result);
    }
    if (actual!=sizeof(csw)) {
        if (failed_stage) { *failed_stage=experiment_stage(op,length ? 2u : 1u); }
        return USB_STORAGE_TRANSPORT_BOT_PROTOCOL_ERROR;
    }
    enum usb_scsi_result csw_result=usb_csw(csw,sizeof(csw),tag,(uint32_t)length,(uint32_t)transferred);
    if (csw_result==USB_SCSI_FAILED) {
        if (failed_stage) { *failed_stage=experiment_stage(op,length ? 2u : 1u); }
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
        bool expected_fault=(USBW_FAULT_TYPE==USB_STORAGE_FAULT_BACKEND_WRITE_ERROR && op==USB_STORAGE_EXPERIMENT_OP_WRITE) ||
            (USBW_FAULT_TYPE==USB_STORAGE_FAULT_BACKEND_FLUSH_ERROR && op==USB_STORAGE_EXPERIMENT_OP_FLUSH) ||
            (USBW_FAULT_TYPE==USB_STORAGE_FAULT_BACKEND_READBACK_ERROR && op==USB_STORAGE_EXPERIMENT_OP_READBACK);
        if (expected_fault) {
            b->fault_fired=true;
            log_text("USB_FAULT_GUEST_OBSERVED {\"fault_id\":\""); log_text(USBW_FAULT_ID);
            log_text("\",\"point\":\""); log_text(usb_storage_experiment_fault_point_name(point));
            log_text("\",\"transport\":\"device_failed_valid_csw\"}\n");
        }
#endif
        return USB_STORAGE_TRANSPORT_DEVICE_FAILED;
    }
    if (csw_result!=USB_SCSI_OK) {
        if (failed_stage) { *failed_stage=experiment_stage(op,length ? 2u : 1u); }
        return USB_STORAGE_TRANSPORT_BOT_PROTOCOL_ERROR;
    }
    return USB_STORAGE_TRANSPORT_OK;
}

static bool experimental_write_cdb(uint8_t out[16],unsigned int *size,uint8_t opcode)
{
    if (!out || !size || (opcode!=0x2a && opcode!=0x8a) || !USBW_COUNT ||
        USBW_LBA>=USBW_BLOCKS || USBW_COUNT>USBW_BLOCKS-USBW_LBA ||
        USBW_COUNT>UINT32_MAX/USBW_SECTOR || (uint64_t)USBW_COUNT*USBW_SECTOR!=4096) { return false; }
    memset(out,0,16);
    if (opcode==0x2a) {
        if (USBW_LBA>UINT32_MAX || USBW_COUNT>65535 || USBW_COUNT-1>UINT32_MAX-USBW_LBA) { return false; }
        out[0]=opcode; putbe(out+2,USBW_LBA,4); putbe(out+7,USBW_COUNT,2); *size=10;
    } else {
        out[0]=opcode; putbe(out+2,USBW_LBA,8); putbe(out+10,USBW_COUNT,4); *size=16;
    }
    return true;
}

enum usb_storage_experiment_result usb_storage_experimental_transaction(struct usb_bot *b,struct block_device *device,const void *owner,
    enum usb_storage_experiment_failure *failure,enum usb_storage_experiment_transport *transport,
    enum usb_storage_experiment_transport_stage *stage)
{
    static const uint8_t snapshot[4096]=USBW_SNAPSHOT;
    static const uint8_t pattern[4096]=USBW_PATTERN;
    static uint8_t baseline_a[4096],baseline_b[4096],readback[4096];
    uint8_t read_cdb[16],write_cdb[16],sync_cdb[10]={0x35};
    unsigned int read_n=0,write_n=0;
    if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_PREFLIGHT_INVALID; }
    if (transport) { *transport=USB_STORAGE_TRANSPORT_OK; }
    if (stage) { *stage=USB_STORAGE_STAGE_NONE; }
    if (!b || !device || !owner || !block_usb_experiment_owns(device,owner,USBW_LBA,USBW_COUNT) ||
        b->experiment_used || !b->online || b->blocks!=USBW_BLOCKS ||
        b->sector!=USBW_SECTOR || USBW_COUNT>UINT32_MAX/b->sector ||
        (size_t)USBW_COUNT*b->sector!=sizeof(baseline_a) ||
        !usb_read_cdb(read_cdb,&read_n,USBW_LBA,USBW_COUNT,b->blocks) ||
        !experimental_write_cdb(write_cdb,&write_n,USBW_OPCODE)) { return USB_STORAGE_EXPERIMENT_REJECTED; }
    /* A transaction object can be attempted once, including rejected
     * preflight. It cannot turn a failed run into a second authorization. */
    b->experiment_used=true;
    log_experimental_cdb("USB experimental WRITE CDB: ",write_cdb,write_n);
    log_experimental_cdb("USB experimental SYNCHRONIZE CACHE(10) CDB: ",sync_cdb,sizeof(sync_cdb));
    enum usb_storage_experiment_transport exchange;
    enum usb_storage_experiment_transport_stage failed_stage=USB_STORAGE_STAGE_NONE;
    exchange=experimental_exchange(b,read_cdb,read_n,baseline_a,sizeof(baseline_a),true,
        USB_STORAGE_EXPERIMENT_OP_PREWRITE_READ,&failed_stage);
    if (exchange!=USB_STORAGE_TRANSPORT_OK) {
        if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_PREWRITE_READ; }
        if (transport) { *transport=exchange; }
        if (stage) { *stage=failed_stage; }
        log_text("USB write transaction rejected: first pre-write read failed before WRITE submission.\n");
        return USB_STORAGE_EXPERIMENT_PREFLIGHT_FAILED;
    }
    exchange=experimental_exchange(b,read_cdb,read_n,baseline_b,sizeof(baseline_b),true,
        USB_STORAGE_EXPERIMENT_OP_PREWRITE_READ,&failed_stage);
    if (exchange!=USB_STORAGE_TRANSPORT_OK) {
        if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_PREWRITE_READ; }
        if (transport) { *transport=exchange; }
        if (stage) { *stage=failed_stage; }
        log_text("USB write transaction rejected: second pre-write read failed before WRITE submission.\n");
        return USB_STORAGE_EXPERIMENT_PREFLIGHT_FAILED;
    }
    if (memcmp(baseline_a,baseline_b,sizeof(baseline_a)) || memcmp(baseline_a,snapshot,sizeof(baseline_a))) {
        log_text("USB write transaction rejected: two pre-write reads did not match the external snapshot.\n");
        if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_SNAPSHOT_MISMATCH; }
        return USB_STORAGE_EXPERIMENT_PREFLIGHT_FAILED;
    }
    log_text("USB write transaction: two pre-write reads matched the external snapshot.\n");
    /* From this point a submitted WRITE may have changed media even if a
     * callback reports an error. The caller quarantines the lease on failure. */
    exchange=experimental_exchange(b,write_cdb,write_n,(void *)pattern,sizeof(pattern),false,
        USB_STORAGE_EXPERIMENT_OP_WRITE,&failed_stage);
    if (exchange!=USB_STORAGE_TRANSPORT_OK) {
        if (failure) {
            *failure=exchange==USB_STORAGE_TRANSPORT_DEVICE_FAILED ? USB_STORAGE_EXPERIMENT_FAILURE_WRITE_DEVICE_ERROR :
                exchange==USB_STORAGE_TRANSPORT_XHCI_COMPLETION_UNCERTAIN ? USB_STORAGE_EXPERIMENT_FAILURE_WRITE_XHCI_COMPLETION :
                USB_STORAGE_EXPERIMENT_FAILURE_WRITE_TRANSPORT_OR_CSW;
        }
        if (transport) { *transport=exchange; }
        if (stage) { *stage=failed_stage; }
        log_text("WRITE_OUTCOME_UNKNOWN: WRITE result uncertain; no retry, reset, flush or restore. Transport: ");
        log_text(usb_storage_experiment_transport_name(exchange)); log_text(".\n");
        return USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN;
    }
    log_text("USB write transaction: WRITE CSW passed; issuing one SYNCHRONIZE CACHE(10).\n");
    exchange=experimental_exchange(b,sync_cdb,sizeof(sync_cdb),0,0,false,
        USB_STORAGE_EXPERIMENT_OP_FLUSH,&failed_stage);
    if (exchange!=USB_STORAGE_TRANSPORT_OK) {
        if (transport) { *transport=exchange; }
        if (stage) { *stage=failed_stage; }
        log_text("WRITE_OUTCOME_UNKNOWN: cache synchronization failed; no retry or restore. Transport: ");
        log_text(usb_storage_experiment_transport_name(exchange)); log_text(".\n");
        if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_SYNCHRONIZE_CACHE; }
        return USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN;
    }
    log_text("USB write transaction: cache synchronization passed; reading exact scratch interval.\n");
 #ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    if (b->fault_gate && !b->fault_gate(b->context,USB_STORAGE_FAULT_POINT_BEFORE_READBACK)) {
        if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_READBACK; }
        if (transport) { *transport=USB_STORAGE_TRANSPORT_FAULT_GATE_FAILED; }
        if (stage) { *stage=USB_STORAGE_STAGE_READBACK_CBW; }
        log_text("WRITE_OUTCOME_UNKNOWN: readback fault gate failed; no retry or restore.\n");
        return USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN;
    }
 #endif
    exchange=experimental_exchange(b,read_cdb,read_n,readback,sizeof(readback),true,
        USB_STORAGE_EXPERIMENT_OP_READBACK,&failed_stage);
    if (exchange!=USB_STORAGE_TRANSPORT_OK || memcmp(readback,pattern,sizeof(readback))) {
        if (exchange!=USB_STORAGE_TRANSPORT_OK) {
            if (transport) { *transport=exchange; }
            if (stage) { *stage=failed_stage; }
        }
        log_text("WRITE_OUTCOME_UNKNOWN: readback failed or mismatched; no retry or restore. Transport: ");
        log_text(usb_storage_experiment_transport_name(exchange)); log_text(".\n");
        if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_READBACK; }
        return USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN;
    }
    if (failure) { *failure=USB_STORAGE_EXPERIMENT_FAILURE_NONE; }
    log_text("USB_WRITE_PASS: exact pattern readback verified; reboot verification/restoration not performed.\n");
    return USB_STORAGE_EXPERIMENT_PATTERN_VERIFIED;
}
#endif
