#include "xhci_internal.h"
#include <seyrix/sync.h>
#include <seyrix/keyboard.h>
#include <seyrix/graphics.h>
#include <seyrix/time.h>
#include <seyrix/log.h>
#include <seyrix/pmm.h>
#include <seyrix/panic.h>
#include <seyrix/scheduler.h>
#include <seyrix/gpt.h>
#include <seyrix/mbr.h>
#include <seyrix/memory.h>
#include <seyrix/tty.h>
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
#include <seyrix/usb_preflight.h>
#endif
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
#include <seyrix/arch.h>
#endif
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
#include <usb_storage_write_config.h>
#endif
#ifdef SEYRIX_USB_STORAGE_REBOOT_VERIFIER
#include <seyrix/usb_reboot_verify.h>
#endif

static void usb_reject_append(char *text,unsigned int capacity,unsigned int *length,char value)
{
    if (*length+1u<capacity) { text[(*length)++]=value; }
}
static void usb_reject_append_text(char *text,unsigned int capacity,unsigned int *length,const char *value)
{
    while (*value) { usb_reject_append(text,capacity,length,*value++); }
}
static void usb_enumeration_reject_summary(const struct xhci_device *d,const char *reason)
{
    static const char prefix[]="USB: device rejected";
    static const char digits[]="0123456789abcdef";
    char text[128]; unsigned int length=0;
    usb_reject_append_text(text,sizeof(text),&length,prefix);
    if (d && d->diagnostic_device_descriptor_valid) {
        usb_reject_append_text(text,sizeof(text),&length,", VID 0x");
        for (int shift=12;shift>=0;shift-=4) { usb_reject_append(text,sizeof(text),&length,digits[(d->vid>>shift)&15u]); }
    }
    usb_reject_append_text(text,sizeof(text),&length,": ");
    while (*reason) {
        char value=*reason++;
        if (value=='_') { value=' '; }
        else if (value>='A' && value<='Z') { value=(char)(value+('a'-'A')); }
        usb_reject_append(text,sizeof(text),&length,value);
    }
    usb_reject_append(text,sizeof(text),&length,'.');
    usb_reject_append(text,sizeof(text),&length,'\n');
    text[length]=0;
    xhci_warn(text);
}
static bool usb_enumeration_reject(struct xhci_device *d,const char *stage,const char *reason)
{
    if (!d || !d->rejection_logged) {
        if (d) { d->rejection_logged=true; }
        usb_enumeration_reject_summary(d,reason);
        log_debug("USB_ENUM_REJECT=YES\n");
        log_debug("USB_ENUM_REJECT_STAGE="); log_debug(stage); log_debug("\n");
        log_debug("USB_ENUM_REJECT_REASON="); log_debug(reason); log_debug("\n");
        if (d) {
            log_debug_hex("USB_ENUM_REJECT_ROOT_PORT=",d->port);
            log_debug_hex("USB_ENUM_REJECT_SLOT=",d->slot);
            log_debug_hex("USB_ENUM_REJECT_ROUTE=",d->route);
            if (d->diagnostic_device_descriptor_valid) {
                log_debug_hex("USB_ENUM_REJECT_VID=",d->vid);
                log_debug_hex("USB_ENUM_REJECT_PID=",d->pid);
                log_debug_hex("USB_ENUM_REJECT_DEVICE_CLASS=",d->diagnostic_device_class);
                log_debug_hex("USB_ENUM_REJECT_DEVICE_SUBCLASS=",d->diagnostic_device_subclass);
                log_debug_hex("USB_ENUM_REJECT_DEVICE_PROTOCOL=",d->diagnostic_device_protocol);
                log_debug_hex("USB_ENUM_REJECT_DEVICE_CLASS_SUBCLASS_PROTOCOL=",
                    ((uint32_t)d->diagnostic_device_class<<16)|((uint32_t)d->diagnostic_device_subclass<<8)|d->diagnostic_device_protocol);
            } else { log_debug("USB_ENUM_REJECT_USB_IDENTITY=UNAVAILABLE_DEVICE_DESCRIPTOR_NOT_VALIDATED\n"); }
            if (d->diagnostic_interface_descriptor_valid) {
                log_debug_hex("USB_ENUM_REJECT_INTERFACE_NUMBER=",d->diagnostic_interface_number);
                log_debug_hex("USB_ENUM_REJECT_INTERFACE_ALTERNATE=",d->diagnostic_interface_alternate);
                log_debug_hex("USB_ENUM_REJECT_INTERFACE_CLASS=",d->diagnostic_interface_class);
                log_debug_hex("USB_ENUM_REJECT_INTERFACE_SUBCLASS=",d->diagnostic_interface_subclass);
                log_debug_hex("USB_ENUM_REJECT_INTERFACE_PROTOCOL=",d->diagnostic_interface_protocol);
                log_debug_hex("USB_ENUM_REJECT_INTERFACE_CLASS_SUBCLASS_PROTOCOL=",
                    ((uint32_t)d->diagnostic_interface_class<<16)|((uint32_t)d->diagnostic_interface_subclass<<8)|d->diagnostic_interface_protocol);
            } else { log_debug("USB_ENUM_REJECT_INTERFACE_IDENTITY=UNAVAILABLE_INTERFACE_DESCRIPTOR_NOT_PARSED\n"); }
        }
    }
    return false;
}

#ifdef SEYRIX_USB_STORAGE_REBOOT_VERIFIER
_Static_assert(sizeof(struct usb_reboot_verify_manifest)<UINT32_MAX,"USB verifier manifest size");
_Static_assert(sizeof(struct usb_reboot_verify_manifest)==8938,"USB verifier manifest ABI size");
enum usbv_target_result { USBV_TARGET_MATCH, USBV_TARGET_MISMATCH, USBV_TARGET_IO_ERROR };
static bool descriptor(struct xhci_device *,unsigned int,uint16_t,size_t *);
static bool storage_connected(struct xhci_device *);
static bool usb_string_ascii(struct xhci_device *,uint8_t,char *,size_t,size_t *);
static bool usb_text_equal(const char *,const char *);
static bool vpd83_well_formed(const uint8_t *,size_t);
static enum block_result storage_read_transport(struct xhci_device *,uint64_t,uint32_t,void *,size_t);

static uint32_t usbv_crc32(const uint8_t *data,size_t length)
{
    uint32_t crc=UINT32_C(0xffffffff);
    for (size_t i=0;i<length;++i) {
        crc^=data[i];
        for (unsigned int bit=0;bit<8;++bit) { crc=(crc>>1)^(UINT32_C(0xedb88320)&(uint32_t)-(int32_t)(crc&1u)); }
    }
    return ~crc;
}

static bool usbv_hex_run_id(const char id[USBV_RUN_ID_BYTES])
{
    for (size_t i=0;i<USBV_RUN_ID_BYTES;++i) {
        if (!((id[i]>='0' && id[i]<='9') || (id[i]>='a' && id[i]<='f'))) { return false; }
    }
    return true;
}

static bool usbv_manifest_valid(const void *data,size_t length,const struct usb_reboot_verify_manifest **out,const char **reason)
{
    if (out) { *out=0; }
    if (reason) { *reason="invalid_manifest"; }
    if (!data || !out || length!=sizeof(struct usb_reboot_verify_manifest)) { if (reason) { *reason="manifest_size"; } return false; }
    const struct usb_reboot_verify_manifest *m=data;
    if (memcmp(m->magic,USBV_MANIFEST_MAGIC,8) || m->version!=USBV_MANIFEST_VERSION ||
        m->size!=sizeof(*m) || m->flags || m->crc32!=usbv_crc32(data,length-sizeof(m->crc32))) { if (reason) { *reason="manifest_header_or_crc"; } return false; }
    if (!m->created_unix || m->expires_unix<=m->created_unix || m->expires_unix-m->created_unix>1800) { if (reason) { *reason="manifest_time_window"; } return false; }
    if (!usbv_hex_run_id(m->run_id) || m->serial_length!=20 || m->serial[20] ||
        memcmp(m->serial,"SYR-",4) || memcmp(m->serial+4,m->run_id,16)) { if (reason) { *reason="manifest_run_identity"; } return false; }
    if (!usb_text_equal(m->inquiry_vendor,"QEMU") || !usb_text_equal(m->inquiry_product,"QEMU HARDDISK") ||
        !usb_text_equal(m->inquiry_revision,"2.5+")) { if (reason) { *reason="manifest_inquiry"; } return false; }
    if (m->controller_vendor!=UINT16_C(0x1b36) || m->controller_device!=UINT16_C(0x000d) ||
        m->controller_segment || m->controller_bus || m->controller_slot!=3 || m->controller_function) { if (reason) { *reason="manifest_controller"; } return false; }
    if (m->usb_vid!=UINT16_C(0x46f4) || m->usb_pid!=1 || m->usb_bcd_device || m->root_port!=1 || m->depth || m->route) { if (reason) { *reason="manifest_usb_topology"; } return false; }
    if (m->storage_configuration!=1 || m->storage_interface || m->storage_in_endpoint!=0x81 ||
        m->storage_out_endpoint!=0x02 || m->storage_in_packet!=1024 || m->storage_out_packet!=1024 ||
        m->storage_in_burst!=15 || m->storage_out_burst!=15 || m->storage_companion_flags!=3) { if (reason) { *reason="manifest_storage_descriptors"; } return false; }
    if (m->vpd80_length!=24 || m->vpd83_length!=28) { if (reason) { *reason="manifest_vpd_lengths"; } return false; }
    if ((m->sector_size!=512 && m->sector_size!=4096) || m->target_bytes!=UINT64_C(16777216) ||
        m->block_count!=m->target_bytes/m->sector_size ||
        m->scratch_count!=USBV_SCRATCH_BYTES/m->sector_size || !m->scratch_lba ||
        m->scratch_lba>=m->block_count || m->scratch_count>m->block_count-m->scratch_lba) { if (reason) { *reason="manifest_geometry"; } return false; }
    if (!memcmp(m->snapshot,m->pattern,USBV_SCRATCH_BYTES)) { if (reason) { *reason="manifest_states_identical"; } return false; }
    *out=m; return true;
}

static void usbv_append(char *out,size_t capacity,size_t *used,const char *text)
{
    while (*text && *used+1<capacity) { out[(*used)++]=*text++; }
    out[*used]=0;
}

static void usbv_append_u64(char *out,size_t capacity,size_t *used,uint64_t value)
{
    char digits[20]; size_t count=0;
    do { digits[count++]=(char)('0'+value%10); value/=10; } while (value && count<sizeof(digits));
    while (count && *used+1<capacity) { out[(*used)++]=digits[--count]; }
    out[*used]=0;
}

static void usbv_result(const struct usb_reboot_verify_manifest *m,const char *classification,
                        const char *reason,bool snapshot_match,bool pattern_match,
                        uint32_t actual_sector,uint64_t actual_blocks)
{
    char line[512]={0}; size_t at=0;
    usbv_append(line,sizeof(line),&at,"USB_REBOOT_VERIFY_RESULT {\"schema\":1,\"run_id\":\"");
    if (m) { for (size_t i=0;i<USBV_RUN_ID_BYTES;++i) { if (at+1<sizeof(line)) { line[at++]=m->run_id[i]; } } }
    line[at]=0;
    usbv_append(line,sizeof(line),&at,"\",\"classification\":\""); usbv_append(line,sizeof(line),&at,classification);
    usbv_append(line,sizeof(line),&at,"\",\"reason\":\""); usbv_append(line,sizeof(line),&at,reason);
    usbv_append(line,sizeof(line),&at,"\",\"lba\":"); usbv_append_u64(line,sizeof(line),&at,m ? m->scratch_lba : 0);
    usbv_append(line,sizeof(line),&at,",\"count\":"); usbv_append_u64(line,sizeof(line),&at,m ? m->scratch_count : 0);
    usbv_append(line,sizeof(line),&at,",\"bytes\":"); usbv_append_u64(line,sizeof(line),&at,m ? USBV_SCRATCH_BYTES : 0);
    usbv_append(line,sizeof(line),&at,",\"target_sector_size\":"); usbv_append_u64(line,sizeof(line),&at,actual_sector);
    usbv_append(line,sizeof(line),&at,",\"target_block_count\":"); usbv_append_u64(line,sizeof(line),&at,actual_blocks);
    usbv_append(line,sizeof(line),&at,",\"snapshot_match\":"); usbv_append(line,sizeof(line),&at,snapshot_match ? "true" : "false");
    usbv_append(line,sizeof(line),&at,",\"pattern_match\":"); usbv_append(line,sizeof(line),&at,pattern_match ? "true" : "false");
    usbv_append(line,sizeof(line),&at,"}\n"); log_text(line);
}

static bool usbv_interface_matches(const struct usb_storage_interface *s,const struct usb_reboot_verify_manifest *m)
{
    uint8_t companion_flags=(uint8_t)((s->in_companion ? 1u : 0u)|(s->out_companion ? 2u : 0u));
    return s->configuration==m->storage_configuration && s->interface==m->storage_interface &&
        s->in==m->storage_in_endpoint && s->out==m->storage_out_endpoint &&
        s->in_packet==m->storage_in_packet && s->out_packet==m->storage_out_packet &&
        s->in_burst==m->storage_in_burst && s->out_burst==m->storage_out_burst &&
        companion_flags==m->storage_companion_flags;
}

static enum usbv_target_result usbv_revalidate(struct xhci_device *d,const struct usb_reboot_verify_manifest *m)
{
    uint16_t packet=0; size_t actual=0,serial_length=0,vpd80_length=0,vpd83_length=0;
    char serial[USBV_SERIAL_BYTES]; uint8_t vpd80[USBV_VPD_BYTES],vpd83[USBV_VPD_BYTES];
    struct usb_storage_interface storage={0};
    if (!d || !storage_connected(d) || d->controller->failed) { return USBV_TARGET_IO_ERROR; }
    if (!descriptor(d,1,18,&actual) || !usb_device_descriptor(d->buffer,actual,d->speed,&packet)) { return USBV_TARGET_IO_ERROR; }
    if ((uint16_t)(d->buffer[8]|(uint16_t)d->buffer[9]<<8)!=m->usb_vid ||
        (uint16_t)(d->buffer[10]|(uint16_t)d->buffer[11]<<8)!=m->usb_pid ||
        (uint16_t)(d->buffer[12]|(uint16_t)d->buffer[13]<<8)!=m->usb_bcd_device) { return USBV_TARGET_MISMATCH; }
    if (!usb_string_ascii(d,d->buffer[16],serial,sizeof(serial),&serial_length)) { return USBV_TARGET_IO_ERROR; }
    if (serial_length!=m->serial_length || memcmp(serial,m->serial,serial_length)) { return USBV_TARGET_MISMATCH; }
    if (!descriptor(d,2,9,&actual) || actual!=9 || d->buffer[0]!=9) { return USBV_TARGET_IO_ERROR; }
    size_t total=(size_t)d->buffer[2]|(size_t)d->buffer[3]<<8;
    if (total<9 || total>USB_CONFIG_MAX || !descriptor(d,2,(uint16_t)total,&actual) || actual!=total) { return USBV_TARGET_IO_ERROR; }
    if (!usb_storage_configuration(d->buffer,actual,&storage)) { return USBV_TARGET_IO_ERROR; }
    if (!usbv_interface_matches(&storage,m)) { return USBV_TARGET_MISMATCH; }
    if (!usb_scsi_discover(&d->bot)) { return USBV_TARGET_IO_ERROR; }
    if (d->bot.blocks!=m->block_count || d->bot.sector!=m->sector_size ||
        !usb_text_equal(d->bot.vendor,m->inquiry_vendor) || !usb_text_equal(d->bot.product,m->inquiry_product) ||
        !usb_text_equal(d->bot.revision,m->inquiry_revision)) { return USBV_TARGET_MISMATCH; }
    if (!usb_storage_identity_vpd(&d->bot,vpd80,&vpd80_length,vpd83,&vpd83_length)) { return USBV_TARGET_IO_ERROR; }
    if (!storage_connected(d)) { return USBV_TARGET_IO_ERROR; }
    if (vpd80_length!=m->vpd80_length || vpd83_length!=m->vpd83_length ||
        memcmp(vpd80,m->vpd80,vpd80_length) || memcmp(vpd83,m->vpd83,vpd83_length) ||
        !vpd83_well_formed(vpd83,vpd83_length)) { return USBV_TARGET_MISMATCH; }
    return USBV_TARGET_MATCH;
}

bool xhci_storage_reboot_verify_controller(struct xhci_controller *c,const void *manifest,size_t length)
{
    const struct usb_reboot_verify_manifest *m=0; const char *manifest_reason=0;
    if (!usbv_manifest_valid(manifest,length,&m,&manifest_reason)) {
        usbv_result(m,"VERIFICATION_ERROR",manifest_reason ? manifest_reason : "invalid_manifest",false,false,
            m ? m->sector_size : 0,m ? m->block_count : 0); return false;
    }
    if (!c || c->failed || c->quarantined) {
        usbv_result(m,"VERIFICATION_ERROR","controller_unavailable",false,false,0,0); return false;
    }
    if (c->pci.vendor_id!=m->controller_vendor ||
        c->pci.device_id!=m->controller_device || c->pci.segment!=m->controller_segment ||
        c->pci.bus!=m->controller_bus || c->pci.device!=m->controller_slot || c->pci.function!=m->controller_function) {
        usbv_result(m,"TARGET_MISMATCH","controller_identity_mismatch",false,false,0,0); return false;
    }
    struct xhci_device *target=0; unsigned int serial_matches=0,storage_count=0;
    for (unsigned int i=0;i<XHCI_DEVICES;++i) {
        struct xhci_device *d=&c->devices[i];
        if (!d->occupied || !d->storage) { continue; }
        ++storage_count;
        if (d->usb_serial_length==m->serial_length && !memcmp(d->usb_serial,m->serial,m->serial_length)) {
            ++serial_matches; target=d;
        }
    }
    if (!storage_count || !serial_matches) {
        usbv_result(m,"TARGET_MISMATCH","target_identity_missing",false,false,0,0); return false;
    }
    if (serial_matches!=1 || !target) {
        usbv_result(m,"TARGET_MISMATCH","target_identity_ambiguous",false,false,0,0); return false;
    }
    uint32_t actual_sector=target->bot.sector; uint64_t actual_blocks=target->bot.blocks;
    if (!target->active || target->retiring || target->parent || target->vid!=m->usb_vid || target->pid!=m->usb_pid ||
        target->bcd_device!=m->usb_bcd_device || target->port!=m->root_port || target->route!=m->route ||
        target->depth!=m->depth || target->bot.blocks!=m->block_count || target->bot.sector!=m->sector_size ||
        !usb_text_equal(target->bot.vendor,m->inquiry_vendor) || !usb_text_equal(target->bot.product,m->inquiry_product) ||
        !usb_text_equal(target->bot.revision,m->inquiry_revision) || !usbv_interface_matches(&target->storage_interface,m)) {
        usbv_result(m,"TARGET_MISMATCH","target_identity_or_geometry_mismatch",false,false,actual_sector,actual_blocks); return false;
    }
    enum usbv_target_result identity=usbv_revalidate(target,m);
    if (identity!=USBV_TARGET_MATCH) {
        usbv_result(m,identity==USBV_TARGET_MISMATCH ? "TARGET_MISMATCH" : "VERIFICATION_ERROR",
            identity==USBV_TARGET_MISMATCH ? "identity_revalidation_mismatch" : "identity_revalidation_failed",
            false,false,target->bot.sector,target->bot.blocks); return false;
    }
    static uint8_t observed[USBV_SCRATCH_BYTES];
    enum block_result read=storage_read_transport(target,m->scratch_lba,m->scratch_count,observed,sizeof(observed));
    if (read!=BLOCK_OK) {
        usbv_result(m,"VERIFICATION_ERROR","scratch_read_failed",false,false,target->bot.sector,target->bot.blocks); return false;
    }
    bool snapshot_match=!memcmp(observed,m->snapshot,sizeof(observed));
    bool pattern_match=!memcmp(observed,m->pattern,sizeof(observed));
    const char *classification=pattern_match ? "EXPECTED_PATTERN" : snapshot_match ? "ORIGINAL_SNAPSHOT" : "UNKNOWN_CONTENT";
    const char *reason=pattern_match ? "matched_expected_pattern" : snapshot_match ? "matched_original_snapshot" : "matched_neither_complete_state";
    usbv_result(m,classification,reason,snapshot_match,pattern_match,target->bot.sector,target->bot.blocks);
    return true;
}
#endif
static bool enumerate_device(struct xhci_device *d);
static void attach(struct xhci_controller *c, struct xhci_device *parent, unsigned int port, unsigned int speed, unsigned int speed_id);
static void detach(struct xhci_device *d);
static uint32_t *input_context(struct xhci_device *d, unsigned int index)
{
    return d->input+index*(d->controller->context_size/4);
}
static void clear_input(struct xhci_device *d)
{
    for (unsigned int i = 0; i < 4096/4; ++i) { d->input[i] = 0; }
}
static void copy_slot(struct xhci_device *d, uint32_t *slot)
{
    /* Hardware address/state and opaque output words are not input fields. */
    slot[0] = d->output[0] & ~(1u << 24);
    slot[1] = d->output[1]; slot[2] = d->output[2] & UINT32_C(0xffc3ffff);
}
static void endpoint_context(uint32_t *ep, unsigned int type, unsigned int packet,
                             unsigned int interval, uint64_t ring)
{
    ep[0] = interval << 16; ep[1] = (3u << 1) | (type << 3) | (packet << 16);
    ep[2] = (uint32_t)ring | 1; ep[3] = (uint32_t)(ring >> 32);
    /* Bulk has no ESIT payload; average TRB length is only a scheduling hint. */
    ep[4] = type == 4 ? 8u : (type==2 || type==6) ? 4096u : (8u | (packet << 16));
}
static bool control_transfer(struct xhci_device *d, uint8_t type, uint8_t request,
                             uint16_t value, uint16_t index, uint16_t length, size_t *actual)
{
    struct xhci_controller *c = d->controller;
    if (c->failed || length > USB_CONFIG_MAX) { return false; }
    uint64_t setup = (uint64_t)type | (uint64_t)request << 8 | (uint64_t)value << 16 |
        (uint64_t)index << 32 | (uint64_t)length << 48;
    bool in = (type & 128) != 0;
    irq_state flags = arch_irq_save();
    if ((c->servicing && c->topology_owner!=thread_current_id()+1) ||
        (c->preflight_busy && c->preflight_owner!=thread_current_id()+1)) { arch_irq_restore(flags); return false; }
    c->request = (struct xhci_request){.slot=d->slot,.endpoint=1};
    /* Keep a complete control TD within one segment. Padding No-op Transfer
     * TRBs avoids splitting Setup/Data/Status across the Link TRB. */
    unsigned int needed = length ? 3u : 2u;
    while (d->control.next < XHCI_TRBS-1 && d->control.next+needed > XHCI_TRBS-1) {
        (void)xhci_ring_push(&d->control,0,0,8u << 10);
    }
    uint32_t transfer = !length ? 0u : in ? 3u : 2u;
    c->request.setup = xhci_ring_push(&d->control,setup,8,(2u << 10) | (1u << 6) | (transfer << 16));
    if (length) {
        for (unsigned int i = 0; i < length; ++i) { d->buffer[i] = 0; }
        c->request.data = xhci_ring_push(&d->control,d->buffer_device_address,length,
            (3u << 10) | (1u << 2) | (in ? 1u << 16 : 0));
    }
    c->request.expected = xhci_ring_push(&d->control,0,0,(4u << 10) | (1u << 5) |
        ((!length || !in) ? 1u << 16 : 0));
    xhci_doorbell(c,d->slot,1); arch_irq_restore(flags);
    if (!xhci_request_wait(c) || c->request.remaining > length) { return false; }
    if (actual) { *actual = length-c->request.remaining; }
    return true;
}
static bool descriptor(struct xhci_device *d, unsigned int type, uint16_t size, size_t *actual)
{
    return control_transfer(d,128,6,(uint16_t)(type << 8),0,size,actual);
}
#if defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) || defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) || defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
static bool usb_string_ascii(struct xhci_device *d,uint8_t index,char *out,size_t capacity,size_t *length)
{
    size_t actual=0;
    if (!index || !out || capacity<2 || !length ||
        !control_transfer(d,0x80,6,(uint16_t)(0x0300u|index),0x0409,128,&actual) ||
        actual<2 || d->buffer[1]!=3 || d->buffer[0]<2 || d->buffer[0]>actual ||
        (d->buffer[0]&1) || (d->buffer[0]-2)/2>=capacity) { return false; }
    size_t n=(d->buffer[0]-2)/2;
    for (size_t i=0;i<n;++i) {
        uint8_t low=d->buffer[2+i*2],high=d->buffer[3+i*2];
        if (high || low<33 || low>126) { return false; }
        out[i]=(char)low;
    }
    out[n]=0; *length=n; return n!=0;
}
#if !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
static bool usb_text_equal(const char *a,const char *b)
{
    if (!a || !b) { return false; }
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static bool vpd83_well_formed(const uint8_t *p,size_t n)
{
    if (!n) { return true; }
    if (!p || n<8 || p[0]!=0 || p[1]!=0x83 || (((size_t)p[2]<<8)|p[3])+4!=n) { return false; }
    bool logical_unit=false; size_t at=4;
    while (at<n) {
        if (n-at<4 || !p[at+3] || p[at+3]>n-at-4 || (p[at+1]&0x40)) { return false; }
        unsigned int association=(p[at+1]>>4)&3u, type=p[at+1]&15u;
        if (association==0 && (type==0 || type==1 || type==2 || type==3 || type==8)) { logical_unit=true; }
        at+=4u+p[at+3];
    }
    return at==n && logical_unit;
}
#endif
static void log_vpd(const char *label,const uint8_t *p,size_t n)
{
    static const char digits[]="0123456789abcdef";
    char out[2*255+2]; size_t at=0;
    if (!n) { log_text(label); log_text("unavailable (target reports unsupported VPD page)\n"); return; }
    for (size_t i=0;i<n && at+2<sizeof(out);++i) { out[at++]=digits[p[i]>>4]; out[at++]=digits[p[i]&15]; }
    out[at++]='\n'; out[at]=0; log_text(label); log_text(out);
}
#endif
static bool allocate_device(struct xhci_controller *c, struct xhci_device *d)
{
    for (unsigned int i = 0; i < 6; ++i) {
        if (!d->dma_device_address[i]) { d->dma_device_address[i] = xhci_dma_page(c); }
        if (!d->dma_device_address[i]) { return false; }
        uint8_t *memory = xhci_dma_cpu_pointer(c, d->dma_device_address[i]);
        if (!memory) { return false; }
        for (unsigned int j = 0; j < 4096; ++j) { memory[j] = 0; }
    }
    d->input_device_address = d->dma_device_address[0]; d->output_device_address = d->dma_device_address[1];
    d->buffer_device_address = d->dma_device_address[2]; d->report_device_address = d->dma_device_address[3];
    uint64_t control = d->dma_device_address[4], interrupt = d->dma_device_address[5];
    d->input = xhci_dma_cpu_pointer(c, d->input_device_address); d->output = xhci_dma_cpu_pointer(c, d->output_device_address);
    d->buffer = xhci_dma_cpu_pointer(c, d->buffer_device_address); d->report = xhci_dma_cpu_pointer(c, d->report_device_address);
    if (!d->input || !d->output || !d->buffer || !d->report) { return false; }
    void *control_memory=xhci_dma_cpu_pointer(c, control), *interrupt_memory=xhci_dma_cpu_pointer(c, interrupt);
    if (!control_memory || !interrupt_memory) { return false; }
    xhci_ring_init(&d->control,control_memory,control);
    xhci_ring_init(&d->interrupt,interrupt_memory,interrupt); return true;
}
static struct xhci_device *pointer_device;
static void count_report(uint32_t *value) { if (*value != UINT32_MAX) { ++*value; } }
#if SEYRIX_LOG_LEVEL >= 4
static uint32_t mouse_trace_reports;
static uint32_t keyboard_trace_reports;
static uint8_t keyboard_trace_last_report[8];
static bool keyboard_trace_have_report;
static bool keyboard_report_active(const uint8_t report[8])
{
    for(unsigned int i=0;i<8u;++i) { if(report[i]) { return true; } }
    return false;
}
static void trace_append(char *text,size_t *at,const char *value)
{
    while (*value) { text[(*at)++]=*value++; }
}
static void trace_byte(char *text,size_t *at,uint8_t value)
{
    static const char digits[]="0123456789abcdef";
    text[(*at)++]=digits[value>>4]; text[(*at)++]=digits[value&15];
}
static void trace_signed(char *text,size_t *at,int8_t value)
{
    int number=value;
    if(number<0) { text[(*at)++]='-'; number=-number; }
    else { text[(*at)++]='+'; }
    bool hundreds=number>=100;
    if(hundreds) { text[(*at)++]=(char)('0'+number/100); number%=100; }
    if(number>=10 || hundreds) { text[(*at)++]=(char)('0'+number/10); }
    text[(*at)++]=(char)('0'+number%10);
}
static void trace_hid_report(const struct xhci_device *d,int8_t dx,int8_t dy,
                             uint8_t raw_x,uint8_t raw_y,uint8_t buttons,
                             const uint8_t keyboard_report[8])
{
    char text[112]; size_t at=0;
    if (d->mouse) {
        trace_append(text,&at,"USB TRACE: HID mouse dx="); trace_byte(text,&at,(uint8_t)dx);
        trace_append(text,&at," dy="); trace_byte(text,&at,(uint8_t)dy);
        trace_append(text,&at," raw_x="); trace_byte(text,&at,raw_x);
        trace_append(text,&at," raw_y="); trace_byte(text,&at,raw_y);
        trace_append(text,&at," signed=("); trace_signed(text,&at,dx);
        text[at++]=','; trace_signed(text,&at,dy); text[at++]=')';
        trace_append(text,&at," buttons="); trace_byte(text,&at,buttons);
    } else {
        trace_append(text,&at,"USB TRACE: HID keyboard report:");
        for (unsigned int i=0;i<8;++i) { text[at++]=' '; trace_byte(text,&at,keyboard_report[i]); }
    }
    text[at++]='\n'; text[at]=0; log_trace(text);
}
#endif
static void device_diagnostic(struct xhci_device *d)
{
    xhci_debug(d->mouse ? "USB DIAG: mouse\n" : d->hub ? "USB DIAG: hub\n" : d->storage ? "USB DIAG: storage\n" : "USB DIAG: keyboard/unsupported\n");
    xhci_debug_hex(" controller PCI: ",((uint64_t)d->controller->pci.bus<<16)|((uint64_t)d->controller->pci.device<<8)|d->controller->pci.function);
    xhci_debug_hex(" VID/PID: ",((uint32_t)d->vid<<16)|d->pid);
    xhci_debug_hex(" slot: ",d->slot); xhci_debug_hex(" root port: ",d->port);
    xhci_debug_hex(" route: ",d->route); xhci_debug_hex(" interface: ",d->interface.interface);
    xhci_debug_hex(" endpoint: ",d->interface.endpoint);
    xhci_debug_hex(" PORTSC: ",xhci_read(d->controller,d->controller->op+0x400+(d->port-1)*16));
    xhci_debug_hex(" active: ",d->active);
    xhci_debug_hex(" report completions: ",d->report_completions);
    xhci_debug_hex(" report valid: ",d->report_valid); xhci_debug_hex(" report invalid: ",d->report_invalid);
    xhci_debug_hex(" report arms: ",d->report_arms); xhci_debug_hex(" completion code: ",d->report_code);
    xhci_debug_hex(" residual bytes: ",d->report_remaining);
    xhci_debug_hex(" armed bytes: ",d->report_length);
    xhci_debug_hex(" last boot prefix (buttons/X/Y): ",d->report_prefix);
    xhci_debug_hex(" report intervals: ",d->report_intervals);
    xhci_debug_hex(" report interval min ns: ",d->report_interval_min_ns);
    xhci_debug_hex(" report interval max ns: ",d->report_interval_max_ns);
    xhci_debug_hex(" report parse/queue/rearm max ns: ",d->report_service_max_ns);
    if (d->slot && d->dci) { xhci_debug_hex(" endpoint state: ",d->output[d->dci*(d->controller->context_size/4)]&7u); }
    xhci_debug_hex(" ISR calls: ",d->controller->isr_calls); xhci_debug_hex(" polled events: ",d->controller->poll_events);
}
void xhci_mouse_diagnostics(struct xhci_controller *c)
{
    /* Called by the sleeping worker, never by the ISR. Three snapshots per
     * attachment, including a zero-report snapshot, bound output and cost. */
    for (unsigned int i=0;i<XHCI_DEVICES;++i) {
        struct xhci_device *d=&c->devices[i];
        if (d->occupied && d->mouse) {
            bool sample=d->diagnostic_samples<3;
            if (sample) { ++d->diagnostic_samples; }
            if (d->report_valid && !d->valid_logged) { d->valid_logged=true; sample=true; }
            if (d->report_invalid && !d->invalid_logged) { d->invalid_logged=true; sample=true; }
            if (sample) { device_diagnostic(d); }
        }
    }
}
static void submit_report(struct xhci_device *d)
{
    /* Exactly one outstanding report TD. Buffer owned by HC until its
     * matching Transfer Event; ISR copies/translates before submitting again. */
    unsigned int length = d->hub ? (d->hub_descriptor.ports+8u)/8u : d->mouse ? d->interface.packet : 8u;
    d->report_length=length; count_report(&d->report_arms);
    d->report_trb = xhci_ring_push(&d->interrupt,d->report_device_address,length,(1u << 10) | (1u << 5) | (1u << 2));
    xhci_doorbell(d->controller,d->slot,d->dci);
}
static bool hub_status(struct xhci_device *d, unsigned int port, uint16_t *status, uint16_t *change)
{
    size_t actual;
    if (!port || port > d->hub_descriptor.ports ||
        !control_transfer(d,0xa3,0,0,(uint16_t)port,4,&actual) || actual != 4) { return false; }
    *status = (uint16_t)(d->buffer[0] | (uint16_t)d->buffer[1] << 8);
    *change = (uint16_t)(d->buffer[2] | (uint16_t)d->buffer[3] << 8); return true;
}
static bool hub_feature(struct xhci_device *d, unsigned int port, unsigned int feature, bool set)
{
    return control_transfer(d,0x23,set ? 3 : 1,(uint16_t)feature,(uint16_t)port,0,0);
}
static bool configure_hub(struct xhci_device *d, unsigned int configuration, unsigned int protocol)
{
    struct xhci_controller *c = d->controller; size_t actual;
    if ((d->speed == 1 && d->interface.packet > 64) || d->speed == 2 || d->speed == 4 || d->depth >= USB_HUB_DEPTH || protocol > 2) {
        return usb_enumeration_reject(d,"HUB_INTERFACE_VALIDATION","UNSUPPORTED_HUB_SPEED_PROTOCOL_DEPTH_OR_ENDPOINT_PACKET_SIZE");
    }
    if (!control_transfer(d,0,9,(uint16_t)configuration,0,0,0)) {
        return usb_enumeration_reject(d,"HUB_SET_CONFIGURATION","USB_CONTROL_TRANSFER_FAILED");
    }
    if (!control_transfer(d,0xa0,6,0x2900,0,7,&actual)) {
        return usb_enumeration_reject(d,"HUB_DESCRIPTOR_HEADER","USB_CONTROL_TRANSFER_FAILED");
    }
    if (actual!=7 || d->buffer[0]>32) { return usb_enumeration_reject(d,"HUB_DESCRIPTOR_HEADER","SHORT_OR_INVALID_HUB_DESCRIPTOR_HEADER"); }
    unsigned int length = d->buffer[0];
    if (length<9) { return usb_enumeration_reject(d,"HUB_DESCRIPTOR","HUB_DESCRIPTOR_LENGTH_TOO_SMALL"); }
    if (!control_transfer(d,0xa0,6,0x2900,0,(uint16_t)length,&actual)) {
        return usb_enumeration_reject(d,"HUB_DESCRIPTOR","USB_CONTROL_TRANSFER_FAILED");
    }
    if (!usb_hub_descriptor(d->buffer,actual,&d->hub_descriptor)) {
        return usb_enumeration_reject(d,"HUB_DESCRIPTOR","MALFORMED_OR_UNSUPPORTED_HUB_DESCRIPTOR");
    }
    if (d->interface.packet < (d->hub_descriptor.ports+8u)/8u || (d->speed == 3 && d->interface.interval > 16)) {
        return usb_enumeration_reject(d,"HUB_INTERRUPT_ENDPOINT","PACKET_SIZE_OR_INTERVAL_INVALID");
    }
    d->hub = true; d->multi_tt = false; /* alternate zero: single-TT, including multi-TT capable hubs */
    d->dci = (d->interface.endpoint & 15u)*2u+1u;
    clear_input(d); d->input[1] = 1u | (1u << d->dci);
    uint32_t *slot = input_context(d,1);
    copy_slot(d,slot);
    slot[0] |= (1u << 26) | (d->multi_tt ? 1u << 25 : 0);
    slot[0] = (slot[0] & ~(31u << 27)) | (d->dci << 27);
    slot[1] |= (unsigned int)d->hub_descriptor.ports << 24;
    if (d->speed == 3) { slot[2] |= (unsigned int)d->hub_descriptor.tt_think << 16; }
    unsigned int interval = d->speed == 3 ? d->interface.interval-1u : 3u;
    if (d->speed != 3) { for (unsigned int frames = d->interface.interval; frames > 1; frames >>= 1) { ++interval; } }
    endpoint_context(input_context(d,d->dci+1),7,d->interface.packet,interval,d->interrupt.device_address);
    if (!xhci_command(c,d->input_device_address,(12u << 10) | (d->slot << 24),0)) {
        return usb_enumeration_reject(d,"HUB_ENDPOINT_CONFIGURATION","XHCI_CONFIGURE_ENDPOINT_COMMAND_FAILED");
    }
    for (unsigned int p = 1; p <= d->hub_descriptor.ports; ++p) {
        if ((d->hub_descriptor.characteristics & 3u) != 2u && !hub_feature(d,p,8,true)) {
            return usb_enumeration_reject(d,"HUB_PORT_POWER","HUB_PORT_POWER_CONTROL_TRANSFER_FAILED");
        }
    }
    xhci_delay(((unsigned int)d->hub_descriptor.power_ticks*2u+9u)/10u+2u);
    irq_state flags = arch_irq_save(); d->active = true; submit_report(d); arch_irq_restore(flags);
    xhci_diagnostic("USB PHASE: USB2 hub configured, bounded port polling.\n"); return true;
}
#ifndef SEYRIX_AUTH_DIAGNOSTIC
static bool storage_connected(struct xhci_device *d)
{
    if (!d->occupied || !d->active || d->retiring || d->suppressed || d->controller->failed ||
        !(xhci_read(d->controller,d->controller->op+0x400+(d->port-1)*16)&1u)) { return false; }
    for (struct xhci_device *p=d->parent;p;p=p->parent) {
        /* Hub IRQs suppress only the descendants of the changed port; an
         * unrelated port's pending notification must not offline this disk. */
        if (!p->active || p->suppressed) { return false; }
    }
    return true;
}
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
static bool storage_fault_gate(void *context,unsigned int raw_point)
{
    struct xhci_device *d=context;
    enum usb_storage_experiment_fault_point point=(enum usb_storage_experiment_fault_point)raw_point;
    bool disconnect_fault=(USBW_FAULT_TYPE==USB_STORAGE_FAULT_DISCONNECT_AFTER_WRITE_DATA &&
        point==USB_STORAGE_FAULT_POINT_AFTER_WRITE_DATA) ||
        (USBW_FAULT_TYPE==USB_STORAGE_FAULT_DISCONNECT_BEFORE_READBACK &&
        point==USB_STORAGE_FAULT_POINT_BEFORE_READBACK);
    if (!disconnect_fault || raw_point!=(unsigned int)USBW_FAULT_POINT) { return true; }
    static bool used;
    if (used) { log_text("USB_FAULT_GATE_REJECTED: one-shot gate reused.\n"); return false; }
    used=true;
    log_text("USB_FAULT_GATE_WAIT {\"fault_id\":\""); log_text(USBW_FAULT_ID);
    log_text("\",\"point\":\""); log_text(usb_storage_experiment_fault_point_name(point)); log_text("\"}\n");
    uint64_t deadline=kernel_ticks()+5000;
    bool acknowledged=false;
    for (unsigned int i=0;i<200000000u && kernel_ticks()<deadline;++i) {
        uint8_t value;
        if (arch_fault_control_read(&value)) {
            if (value!=0xa5u) { log_text("USB_FAULT_GATE_REJECTED: invalid host control byte.\n"); return false; }
            acknowledged=true; break;
        }
        __asm__ volatile ("pause" : : : "memory");
    }
    if (!acknowledged) { log_text("USB_FAULT_GATE_TIMEOUT: no host QMP completion acknowledgement.\n"); return false; }
    if (storage_connected(d)) { log_text("USB_FAULT_GATE_REJECTED: QMP acknowledgement arrived while target remained connected.\n"); return false; }
    log_text("USB_FAULT_FIRED {\"fault_id\":\""); log_text(USBW_FAULT_ID);
    log_text("\",\"fault_type\":\"");
    log_text(USBW_FAULT_TYPE==USB_STORAGE_FAULT_DISCONNECT_AFTER_WRITE_DATA ? "disconnect-after-write-data" : "disconnect-before-readback");
    log_text("\",\"point\":\""); log_text(usb_storage_experiment_fault_point_name(point));
    log_text("\",\"host_qmp_device_deleted\":true,\"guest_target_disconnected\":true}\n");
    d->controller->fault_gate_fired=true;
    return true;
}
#endif
bool usb_storage_online(void *context)
{
    struct xhci_device *d=context;
    return d && d->storage && d->occupied && d->active && !d->retiring && d->bot.online && !d->controller->failed;
}
static bool storage_topology_pending(const struct xhci_device *d)
{
    if (d->suppressed) { return true; }
    for (const struct xhci_device *p=d->parent;p;p=p->parent) { if (p->suppressed) { return true; } }
    return false;
}
static enum usb_bulk_result storage_bulk(void *context,bool in,void *data,size_t length,size_t *actual)
{
    struct xhci_device *d=context; struct xhci_controller *c=d->controller;
    *actual=0;
    if (!storage_connected(d)) { return USB_BULK_GONE; }
    if (!data || !length || length>4096) { return USB_BULK_IO; }
    /* Hardware sees only the page owned by this device, never a caller buffer. */
    if (!in) { memcpy(d->buffer,data,length); } else { memset(d->buffer,0,length); }
    unsigned int endpoint=in ? d->storage_interface.in : d->storage_interface.out;
    unsigned int dci=(endpoint&15u)*2u+(in ? 1u : 0u);
    struct xhci_ring *ring=in ? &d->interrupt : &d->bulk_out;
    irq_state flags=arch_irq_save();
    c->request=(struct xhci_request){.slot=d->slot,.endpoint=dci
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
        ,.fault_point=d->bot.fault_point
#endif
    };
    c->request.expected=xhci_ring_push(ring,d->buffer_device_address,(uint32_t)length,(1u<<10)|(1u<<5)|(1u<<2));
    xhci_doorbell(c,d->slot,dci); arch_irq_restore(flags);
    bool ok=xhci_request_wait(c);
    if (!c->request.done) { d->bot.online=false; return USB_BULK_TIMEOUT; }
    /* Completion transfers DMA-buffer ownership back to the CPU. x86 DMA is
     * cache coherent; this fence prevents CPU loads from crossing the event. */
    __asm__ volatile ("lfence" : : : "memory");
    if (!storage_connected(d)) { return USB_BULK_GONE; }
    if (c->request.remaining>length) { return USB_BULK_IO; }
    *actual=length-c->request.remaining;
    if (!ok) { if (c->request.code==6) { *actual=0; return USB_BULK_STALL; } return USB_BULK_IO; }
    if (in) { memcpy(data,d->buffer,*actual); }
    return USB_BULK_OK;
}
static bool storage_clear(void *context,bool in)
{
    struct xhci_device *d=context; struct xhci_controller *c=d->controller;
    unsigned int ep=in ? d->storage_interface.in : d->storage_interface.out;
    unsigned int dci=(ep&15u)*2u+(in ? 1u : 0u);
    struct xhci_ring *ring=in ? &d->interrupt : &d->bulk_out;
    if (!storage_connected(d) || !control_transfer(d,2,1,0,(uint16_t)ep,0,0)) { return false; }
    __asm__ volatile ("lfence" : : : "memory");
    unsigned int state=d->output[dci*(c->context_size/4)]&7u;
    if (state==2 && !xhci_command(c,0,(14u<<10)|(dci<<16)|(d->slot<<24),0)) { return false; }
    else if (state==1 && !xhci_command(c,0,(15u<<10)|(dci<<16)|(d->slot<<24),0)) { return false; }
    if (state!=1 && state!=2 && state!=3) { return false; }
    /* Set TR Dequeue discards the completed/stalled TD; preserve ring cycle. */
    return xhci_command(c,ring->device_address+(uint64_t)ring->next*16u+(ring->cycle ? 1u : 0u),
                        (16u<<10)|(dci<<16)|(d->slot<<24),0);
}
static bool storage_reset(void *context)
{
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    /* The preflight transport must stop on an uncertain BOT exchange. */
    (void)context;
    return false;
#else
    struct xhci_device *d=context;
    /* BOT 5.3.4 order: class reset, clear IN halt, clear OUT halt. */
    bool ok=storage_connected(d) && control_transfer(d,0x21,0xff,0,d->storage_interface.interface,0,0) &&
        storage_clear(d,true) && storage_clear(d,false);
    if (!ok) { d->bot.online=false; d->active=false; }
    return ok;
#endif
}
static enum block_result storage_read_transport(struct xhci_device *d,uint64_t lba,uint32_t count,void *buffer,size_t length)
{
    struct xhci_controller *c=d->controller;
    if (!buffer || !count || !d->bot.sector || count>SIZE_MAX/d->bot.sector || length!=(size_t)count*d->bot.sector) { return BLOCK_INVALID; }
    if (lba>=d->bot.blocks || count>d->bot.blocks-lba) { return BLOCK_RANGE; }
    if (!arch_irq_enabled() || irq_in_dispatch()) { return BLOCK_BUSY; }
    irq_state flags=arch_irq_save();
    if (c->storage_busy || (c->servicing && c->topology_owner!=thread_current_id()+1) ||
        (c->preflight_busy && c->preflight_owner!=thread_current_id()+1)) { arch_irq_restore(flags); return BLOCK_BUSY; }
    if (!d->bot.online) { d->active=false;
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
        if (d->block) { block_offline(d->block); }
#endif
        arch_irq_restore(flags); return BLOCK_OFFLINE; }
    if (storage_topology_pending(d)) { arch_irq_restore(flags); return BLOCK_BUSY; }
    if (!storage_connected(d)) { d->bot.online=false; d->active=false;
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
        if (d->block) { block_offline(d->block); }
#endif
        arch_irq_restore(flags); return BLOCK_OFFLINE; }
    c->storage_busy=true; arch_irq_restore(flags);
    enum block_result result=BLOCK_OK;
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    static uint8_t bounce[16384];
#else
    uint8_t bounce[4096];
#endif
    uint8_t cdb[16]; uint8_t *out=buffer;
    while (count) {
        if (!d->bot.online) { result=BLOCK_OFFLINE; break; }
        if (!storage_connected(d)) { d->bot.online=false; d->active=false; result=BLOCK_OFFLINE; break; }
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
        uint32_t max_blocks=16384/d->bot.sector;
#else
        uint32_t max_blocks=4096/d->bot.sector;
#endif
        uint32_t chunk=count>max_blocks ? max_blocks : count; unsigned int n;
        if (!usb_read_cdb(cdb,&n,lba,chunk,d->bot.blocks)) { result=BLOCK_RANGE; break; }
        size_t bytes=(size_t)chunk*d->bot.sector;
        enum usb_scsi_result r=usb_bot_command(&d->bot,cdb,n,bounce,bytes);
        if (r!=USB_SCSI_OK) {
            if (r==USB_SCSI_FAILED) {
                uint8_t sense[18],request[6]={3,0,0,0,18,0};
                enum usb_scsi_result sense_result=usb_bot_command(&d->bot,request,6,sense,18);
                if (sense_result!=USB_SCSI_OK || !usb_sense_parse(sense,18,&d->bot.sense)) {
                    d->bot.sense=(struct usb_sense){0xff,0,0}; d->bot.online=false;
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
                    if (d->block) { block_offline(d->block); }
#endif
                    result=sense_result==USB_SCSI_TIMEOUT ? BLOCK_TIMEOUT :
                        sense_result==USB_SCSI_GONE ? BLOCK_OFFLINE : BLOCK_IO;
                } else if (d->bot.sense.key==6 || (d->bot.sense.key==2 && d->bot.sense.asc==0x3a)) {
                    d->bot.online=false; d->active=false; result=BLOCK_OFFLINE;
                } else {
                    result=BLOCK_IO;
                }
            } else {
                result=r==USB_SCSI_TIMEOUT ? BLOCK_TIMEOUT : r==USB_SCSI_GONE ? BLOCK_OFFLINE : BLOCK_IO;
            }
            break;
        }
        memcpy(out,bounce,bytes); out+=bytes; lba+=chunk; count-=chunk;
    }
    flags=arch_irq_save(); if (!d->bot.online) { d->active=false;
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
        if (d->block) { block_offline(d->block); }
#endif
    } c->storage_busy=false; arch_irq_restore(flags); return result;
}
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
static enum block_result storage_read(void *context,uint64_t lba,uint32_t count,void *buffer,size_t length)
{ return storage_read_transport(context,lba,count,buffer,length); }
#endif
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
static unsigned int storage_number;
#endif
static void storage_ready_delay(void *context) { (void)context; xhci_delay(50); }
#if !defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) && !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
static const char *gpt_status(enum gpt_result result)
{
    switch (result) {
    case GPT_OK: return "valid";
    case GPT_NONE: return "absent";
    case GPT_INVALID: return "invalid";
    case GPT_IO: return "I/O error";
    case GPT_LIMIT: return "scan limit";
    }
    return "unknown";
}
static const char *mbr_status(enum mbr_result result)
{
    switch (result) {
    case MBR_NONE: return "none";
    case MBR_OK: return "valid";
    case MBR_INVALID: return "invalid";
    case MBR_UNSUPPORTED: return "unsupported";
    case MBR_IO: return "I/O error";
    case MBR_LIMIT: return "scan/publication limit";
    }
    return "unknown";
}
#endif
static bool configure_storage(struct xhci_device *d)
{
    struct xhci_controller *c=d->controller; struct usb_storage_interface *s=&d->storage_interface;
    if (d->speed==2 || (d->speed==1 && (s->in_packet>64 || s->out_packet>64)) ||
        (d->speed==3 && (s->in_packet!=512 || s->out_packet!=512)) ||
        (d->speed==4 && (s->in_packet!=1024 || s->out_packet!=1024 || !s->in_companion || !s->out_companion))) {
        return usb_enumeration_reject(d,"BOT_INTERFACE_VALIDATION","unsupported_device_speed_or_bulk_endpoint_packet_size");
    }
    if (!control_transfer(d,0,9,s->configuration,0,0,0)) {
        return usb_enumeration_reject(d,"BOT_SET_CONFIGURATION","USB_CONTROL_TRANSFER_FAILED");
    }
    unsigned int in=(s->in&15u)*2u+1u,out=(s->out&15u)*2u,top=in>out ? in : out;
    /* Reuse the HID report page for the OUT ring: storage has no report TD. */
    xhci_ring_init(&d->bulk_out,d->report,d->report_device_address);
    clear_input(d); d->input[1]=1u|(1u<<in)|(1u<<out);
    uint32_t *slot=input_context(d,1); copy_slot(d,slot); slot[0]=(slot[0]&~(31u<<27))|(top<<27);
    endpoint_context(input_context(d,in+1),6,s->in_packet,0,d->interrupt.device_address);
    endpoint_context(input_context(d,out+1),2,s->out_packet,0,d->bulk_out.device_address);
    if (d->speed==4) { input_context(d,in+1)[1]|=(uint32_t)s->in_burst<<8; input_context(d,out+1)[1]|=(uint32_t)s->out_burst<<8; }
    if (!xhci_command(c,d->input_device_address,(12u<<10)|(d->slot<<24),0)) {
        return usb_enumeration_reject(d,"BOT_ENDPOINT_CONFIGURATION","XHCI_CONFIGURE_ENDPOINT_COMMAND_FAILED");
    }
    d->storage=true; d->active=true;
    d->bot=(struct usb_bot){.context=d,.bulk=storage_bulk,.clear=storage_clear,.reset=storage_reset,.delay=storage_ready_delay,.online=true
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
        ,.fault_gate=storage_fault_gate
#endif
    };
    bool discovered=usb_scsi_discover(&d->bot);
    if (d->bot.inquiry_valid) {
        xhci_diagnostic("USB SCSI INQUIRY (device/bridge reported): ");
        xhci_diagnostic(d->bot.vendor); xhci_diagnostic(" | "); xhci_diagnostic(d->bot.product);
        xhci_diagnostic(" | "); xhci_diagnostic(d->bot.revision); xhci_diagnostic("\n");
    }
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    d->preflight_discovery_complete=discovered;
    d->preflight_inquiry_valid=d->bot.inquiry_valid;
#endif
    if (!discovered) {
        xhci_warn("USB_SCSI_DISCOVERY_FAILURE=");
        xhci_warn(usb_scsi_discovery_failure_name(d->bot.discovery_failure)); xhci_warn("\n");
        xhci_warn("USB_SCSI_DISCOVERY_STAGE="); xhci_warn(usb_scsi_discovery_stage_name(d->bot.discovery_stage)); xhci_warn("\n");
        xhci_warn("USB_SCSI_DISCOVERY_RESULT="); xhci_warn(usb_scsi_result_name(d->bot.discovery_result)); xhci_warn("\n");
        xhci_diagnostic_hex("USB_SCSI_SENSE_KEY=",d->bot.sense.key);
        xhci_diagnostic_hex("USB_SCSI_SENSE_ASC=",d->bot.sense.asc);
        xhci_diagnostic_hex("USB_SCSI_SENSE_ASCQ=",d->bot.sense.ascq);
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
        xhci_warn("USB_PREFLIGHT_DEVICE_DISCOVERY=");
        xhci_warn(d->bot.discovery_failure==USB_SCSI_DISCOVERY_TRANSPORT_FAILURE ? "USB_TRANSPORT_FAILURE\n" : "SCSI_RESPONSE_FAILURE\n");
        xhci_warn("USB_PREFLIGHT_SCSI_DISCOVERY_STAGE="); xhci_warn(usb_scsi_discovery_stage_name(d->bot.discovery_stage)); xhci_warn("\n");
        xhci_warn("USB_PREFLIGHT_SCSI_DISCOVERY_REASON="); xhci_warn(usb_scsi_discovery_failure_name(d->bot.discovery_failure)); xhci_warn("\n");
        xhci_warn("USB_PREFLIGHT_SCSI_DISCOVERY_RESULT="); xhci_warn(usb_scsi_result_name(d->bot.discovery_result)); xhci_warn("\n");
        xhci_diagnostic_hex("USB_PREFLIGHT_SCSI_SENSE_KEY=",d->bot.sense.key);
        xhci_diagnostic_hex("USB_PREFLIGHT_SCSI_SENSE_ASC=",d->bot.sense.asc);
        xhci_diagnostic_hex("USB_PREFLIGHT_SCSI_SENSE_ASCQ=",d->bot.sense.ascq);
        return true;
#endif
        d->active=false;
        return usb_enumeration_reject(d,"BOT_SCSI_DISCOVERY","SCSI_DISCOVERY_FAILED; SEE_USB_SCSI_DISCOVERY_FIELDS");
    }
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    log_hex("USB experimental storage configuration: ",s->configuration);
    log_hex("USB experimental storage interface: ",s->interface);
    log_hex("USB experimental bulk IN endpoint: ",s->in);
    log_hex("USB experimental bulk OUT endpoint: ",s->out);
    log_hex("USB experimental bulk packet sizes IN/OUT: ",((uint64_t)s->in_packet<<32)|s->out_packet);
    log_hex("USB experimental burst sizes IN/OUT: ",((uint64_t)s->in_burst<<32)|s->out_burst);
#endif
#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
    if (d->bot.blocks!=USBW_BLOCKS || d->bot.sector!=USBW_SECTOR) {
        log_hex("USB experimental geometry block count: ",d->bot.blocks);
        log_hex("USB experimental geometry sector size: ",d->bot.sector);
        d->active=false; log_text("USB experimental identity rejected: capacity mismatch.\n"); return false;
    }
    if (!usb_text_equal(d->bot.vendor,USBW_VENDOR) || !usb_text_equal(d->bot.product,USBW_PRODUCT) ||
        !usb_text_equal(d->bot.revision,USBW_REVISION) || !d->usb_serial_length || !usb_text_equal(d->usb_serial,USBW_SERIAL)) {
        log_text("USB experimental identity rejected: INQUIRY or USB serial mismatch.\n");
        d->active=false; return false;
    }
#endif
#if defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) || defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) || defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    if (!usb_storage_identity_vpd(&d->bot,d->vpd80,&d->vpd80_length,d->vpd83,&d->vpd83_length)) {
        d->vpd80_length=0; d->vpd83_length=0;
        xhci_warn("USB_PREFLIGHT_VPD_QUERY_FAILURE=");
        xhci_warn(usb_storage_identity_failure_name(d->bot.identity_failure)); xhci_warn("\n");
        xhci_diagnostic_hex("USB_PREFLIGHT_VPD_QUERY_PAGE=",d->bot.identity_failure_page);
        xhci_warn("USB_PREFLIGHT_VPD_QUERY_RESULT="); xhci_warn(usb_scsi_result_name(d->bot.identity_result)); xhci_warn("\n");
        xhci_diagnostic_hex("USB_PREFLIGHT_VPD_SENSE_KEY=",d->bot.sense.key);
        xhci_diagnostic_hex("USB_PREFLIGHT_VPD_SENSE_ASC=",d->bot.sense.asc);
        xhci_diagnostic_hex("USB_PREFLIGHT_VPD_SENSE_ASCQ=",d->bot.sense.ascq);
    }
#else
    if (!d->usb_serial_length || !usb_storage_identity_vpd(&d->bot,d->vpd80,&d->vpd80_length,d->vpd83,&d->vpd83_length)) {
        d->active=false; log_text("USB experimental identity rejected: VPD page query failed.\n"); return false;
    }
#endif
    log_text("USB SCSI VPD 0x80/0x83 (bridge/device reported, byte hex):\n");
    log_vpd("USB VPD 0x80: ",d->vpd80,d->vpd80_length); log_vpd("USB VPD 0x83: ",d->vpd83,d->vpd83_length);
#if !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
    if (!vpd83_well_formed(d->vpd83,d->vpd83_length)) {
        d->active=false;
        log_text("USB experimental identity rejected: VPD 0x83 is malformed.\n"); return false;
    }
#endif
#endif
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    log_text("USB preflight: storage retained for read-only inventory; no block device registered.\n");
    return true;
#elif defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER)
    log_text("USB verifier: storage discovered read-only; no block device is registered.\n");
    return true;
#else
    char name[BLOCK_NAME]={'u','s','b'}; char digits[10]; unsigned int k=0,v=storage_number,n=3;
    do { digits[k++]=(char)('0'+v%10); v/=10; } while (v); while (k) { name[n++]=digits[--k]; } name[n]=0;
    irq_state flags=arch_irq_save(); d->block=block_register(name,d->bot.sector,d->bot.blocks,storage_read,d);
    bool described=d->block && block_set_durability(d->block,BLOCK_DRIVER_USB_BOT,BLOCK_DURABILITY_UNKNOWN,BLOCK_OP_NONE);
    if (!described && d->block) { (void)block_unregister(d->block); d->block=0; }
    arch_irq_restore(flags);
    if (!d->block) {
        d->active=false; log_text("USB block "); log_text(name); log_text(": registration failed\n"); return false;
    }
    ++storage_number;
    log_text("USB block "); log_text(name); log_text(": registered read-only\n");
    log_hex("USB logical block bytes: ",d->bot.sector);
    log_hex("USB logical block count: ",d->bot.blocks);
    log_text("USB storage: "); log_text(name); log_text(" read-only BOT LUN0\n");
#if !defined(SEYRIX_PHYSICAL_WRITE) && !defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
    static struct gpt_table table;
    enum gpt_result g=gpt_scan(d->block,&table);
    if (g==GPT_OK) {
        log_hex("USB GPT partitions parsed: ",table.count);
        g=gpt_publish(d->block,&table);
        log_text("USB GPT "); log_text(name); log_text(g==GPT_OK ? ": OK\n" : ": rejected\n");
    } else if (g==GPT_NONE || g==GPT_INVALID) {
        log_text("USB GPT "); log_text(name); log_text(" scan: "); log_text(gpt_status(g));
        log_text("; trying MBR\n");
        static struct mbr_table mbr;
        enum mbr_result m=mbr_scan(d->block,&mbr);
        if (m==MBR_OK) { m=mbr_publish(d->block,&mbr); }
        log_text("USB MBR "); log_text(name);
        if (m==MBR_OK) { log_text(": primary partitions published\n"); }
        else { log_text(": "); log_text(mbr_status(m)); log_text("\n"); }
    } else {
        log_text("USB GPT "); log_text(name); log_text(" scan: "); log_text(gpt_status(g)); log_text("; MBR fallback skipped\n");
    }
#elif defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL)
    log_text("USB experimental build: GPT/MBR scans and partition publication disabled.\n");
#endif
    return true;
#endif
}
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
static enum block_result preflight_last_read_result;
static void preflight_log_u64(const char *name,uint64_t value)
{
    char digits[21]; size_t n=0;
    do { digits[n++]=(char)('0'+value%10); value/=10; } while (value && n<sizeof(digits));
    log_text(name);
    while (n) { char c[2]={digits[--n],0}; log_text(c); }
    log_text("\n");
}
static bool preflight_equal(const char *a,const char *b)
{
    if (!a || !b) { return false; }
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static bool preflight_read(void *context,uint64_t lba,uint32_t count,void *buffer,size_t bytes)
{
    struct xhci_device *d=context;
    preflight_last_read_result=BLOCK_RANGE;
    if (!d || !count || !d->bot.sector || count>USB_PREFLIGHT_GPT_BYTES/d->bot.sector ||
        count>SIZE_MAX/d->bot.sector || bytes!=(size_t)count*d->bot.sector || bytes>16384 ||
        lba>=d->bot.blocks || count>d->bot.blocks-lba) { return false; }
    preflight_last_read_result=storage_read_transport(d,lba,count,buffer,bytes);
    return preflight_last_read_result==BLOCK_OK;
}
static void preflight_log_read_failure(void)
{
    const char *reason=preflight_last_read_result==BLOCK_TIMEOUT ? "TIMEOUT" :
        preflight_last_read_result==BLOCK_OFFLINE ? "DEVICE_UNAVAILABLE" :
        preflight_last_read_result==BLOCK_BUSY ? "BUSY" :
        preflight_last_read_result==BLOCK_RANGE ? "OUT_OF_RANGE" : "IO_ERROR";
    log_text("USB_PREFLIGHT_READ_FAILURE="); log_text(reason); log_text("\n");
}
static enum usb_preflight_result preflight_read_failure(void)
{
    preflight_log_read_failure();
    if (preflight_last_read_result==BLOCK_TIMEOUT || preflight_last_read_result==BLOCK_OFFLINE ||
        preflight_last_read_result==BLOCK_BUSY) {
        log_text("USB_PREFLIGHT_READ_TEST=INCONCLUSIVE\n");
        return USB_PREFLIGHT_INCONCLUSIVE;
    }
    log_text("USB_PREFLIGHT_READ_TEST=FAIL\n");
    return USB_PREFLIGHT_FAIL;
}
bool xhci_storage_preflight_identity(struct xhci_device *d,struct usb_preflight_identity *identity)
{
    if (!d || !identity || !d->occupied || !d->storage) { return false; }
    memset(identity,0,sizeof(*identity));
    struct pci_device *pci=&d->controller->pci;
    identity->pci_segment=pci->segment; identity->pci_bus=pci->bus; identity->pci_slot=pci->device;
    identity->pci_function=pci->function; identity->pci_vendor=pci->vendor_id; identity->pci_device=pci->device_id;
    identity->usb_vid=d->vid; identity->usb_pid=d->pid; identity->usb_revision=d->bcd_device;
    identity->device_class=d->diagnostic_device_class;
    identity->device_subclass=d->diagnostic_device_subclass;
    identity->device_protocol=d->diagnostic_device_protocol;
    identity->storage_interface_class=d->storage_interface.class_code;
    identity->storage_interface_subclass=d->storage_interface.subclass;
    identity->storage_interface_protocol=d->storage_interface.protocol;
    identity->root_port=(uint8_t)d->port; identity->hub_depth=(uint8_t)d->depth; identity->route=d->route;
    identity->lun=0; identity->mass_storage=true; identity->bot_supported=d->bot.online;
    identity->usb_serial_valid=d->usb_serial_valid;
    identity->usb_serial_length=d->usb_serial_length;
    if (identity->usb_serial_length>=sizeof(identity->usb_serial)) { identity->usb_serial_length=0; identity->usb_serial_valid=false; }
    if (identity->usb_serial_valid && identity->usb_serial_length) {
        memcpy(identity->usb_serial,d->usb_serial,identity->usb_serial_length);
    }
    memcpy(identity->usb_descriptor_snapshot,d->preflight_device_descriptor,sizeof(identity->usb_descriptor_snapshot));
    identity->storage_configuration_length=d->preflight_storage_configuration_length;
    if (identity->storage_configuration_length<=sizeof(identity->storage_configuration_snapshot)) {
        memcpy(identity->storage_configuration_snapshot,d->preflight_storage_configuration,identity->storage_configuration_length);
    } else { identity->storage_configuration_length=0; }
    identity->inquiry_valid=d->bot.inquiry_valid;
    if (identity->inquiry_valid) {
        memcpy(identity->inquiry_vendor,d->bot.vendor,sizeof(identity->inquiry_vendor));
        memcpy(identity->inquiry_product,d->bot.product,sizeof(identity->inquiry_product));
        memcpy(identity->inquiry_revision,d->bot.revision,sizeof(identity->inquiry_revision));
    }
    identity->removable=d->bot.removable;
    identity->geometry_valid=d->bot.geometry_valid &&
        usb_preflight_geometry(d->bot.blocks,d->bot.sector,&identity->capacity_bytes);
    if (identity->geometry_valid) {
        identity->logical_blocks=d->bot.blocks; identity->logical_sector_size=d->bot.sector;
    }
    identity->vpd80_length=d->vpd80_length; identity->vpd83_length=d->vpd83_length;
    if (identity->vpd80_length<=sizeof(identity->vpd80)) { memcpy(identity->vpd80,d->vpd80,identity->vpd80_length); }
    else { identity->vpd80_length=0; }
    if (identity->vpd83_length<=sizeof(identity->vpd83)) { memcpy(identity->vpd83,d->vpd83,identity->vpd83_length); }
    else { identity->vpd83_length=0; }
    identity->geometry_valid &= d->preflight_discovery_complete;
    return true;
}
static bool preflight_revalidate(struct xhci_device *d,const struct usb_preflight_identity *before)
{
    size_t actual=0; uint16_t packet=0;
    if (!d || !before || !storage_connected(d) || d->controller->failed ||
        !descriptor(d,1,18,&actual) || actual!=18 || !usb_device_descriptor(d->buffer,actual,d->speed,&packet) ||
        (uint16_t)(d->buffer[8]|(uint16_t)d->buffer[9]<<8)!=before->usb_vid ||
        (uint16_t)(d->buffer[10]|(uint16_t)d->buffer[11]<<8)!=before->usb_pid ||
        (uint16_t)(d->buffer[12]|(uint16_t)d->buffer[13]<<8)!=before->usb_revision || d->buffer[16]!=d->serial_index) { return false; }
    if (memcmp(d->buffer,d->preflight_device_descriptor,sizeof(d->preflight_device_descriptor)) ||
        memcmp(d->buffer,before->usb_descriptor_snapshot,sizeof(before->usb_descriptor_snapshot))) { return false; }
    if (d->serial_index) {
        char serial[64]; size_t length=0;
        bool valid=usb_string_ascii(d,d->serial_index,serial,sizeof(serial),&length);
        if (valid!=before->usb_serial_valid || (valid && (length!=before->usb_serial_length || memcmp(serial,before->usb_serial,length)))) { return false; }
    } else if (before->usb_serial_valid || before->usb_serial_length) { return false; }
    if (!descriptor(d,2,9,&actual) || actual!=9 || d->buffer[0]!=9 || d->buffer[1]!=2) { return false; }
    uint16_t total=(uint16_t)(d->buffer[2]|(uint16_t)d->buffer[3]<<8);
    if (total<9 || total>USB_CONFIG_MAX || total!=d->preflight_storage_configuration_length ||
        !descriptor(d,2,total,&actual) || actual!=total ||
        memcmp(d->buffer,d->preflight_storage_configuration,total) ||
        memcmp(d->buffer,before->storage_configuration_snapshot,total)) { return false; }
    struct usb_storage_interface current;
    if (!usb_storage_configuration(d->buffer,total,&current) ||
        current.configuration!=d->storage_interface.configuration || current.interface!=d->storage_interface.interface ||
        current.class_code!=before->storage_interface_class || current.subclass!=before->storage_interface_subclass ||
        current.protocol!=before->storage_interface_protocol ||
        current.in!=d->storage_interface.in || current.out!=d->storage_interface.out ||
        current.in_packet!=d->storage_interface.in_packet || current.out_packet!=d->storage_interface.out_packet ||
        current.in_burst!=d->storage_interface.in_burst || current.out_burst!=d->storage_interface.out_burst ||
        current.in_companion!=d->storage_interface.in_companion || current.out_companion!=d->storage_interface.out_companion) { return false; }
    if (!usb_scsi_discover(&d->bot) || !d->bot.inquiry_valid || !d->bot.geometry_valid ||
        d->bot.blocks!=before->logical_blocks || d->bot.sector!=before->logical_sector_size ||
        d->bot.removable!=before->removable || !preflight_equal(d->bot.vendor,before->inquiry_vendor) ||
        !preflight_equal(d->bot.product,before->inquiry_product) || !preflight_equal(d->bot.revision,before->inquiry_revision)) { return false; }
    uint8_t page80[255],page83[255]; size_t length80=0,length83=0;
    if (!usb_storage_identity_vpd(&d->bot,page80,&length80,page83,&length83) ||
        length80!=before->vpd80_length || length83!=before->vpd83_length ||
        (length80 && memcmp(page80,before->vpd80,length80)) || (length83 && memcmp(page83,before->vpd83,length83))) { return false; }
    d->vpd80_length=length80; d->vpd83_length=length83;
    if (length80) { memcpy(d->vpd80,page80,length80); }
    if (length83) { memcpy(d->vpd83,page83,length83); }
    static struct usb_preflight_identity after;
    if (!xhci_storage_preflight_identity(d,&after) || !usb_preflight_identity_unchanged(before,&after)) { return false; }
#ifdef SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID
    char identifier[40];
    if (!usb_preflight_vpd83_identifier(page83,length83,identifier,sizeof(identifier)) ||
        !preflight_equal(identifier,SEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID) ||
        before->usb_vid!=SEYRIX_USB_PREFLIGHT_EXPECTED_USB_VID || before->usb_pid!=SEYRIX_USB_PREFLIGHT_EXPECTED_USB_PID ||
        !preflight_equal(before->inquiry_vendor,SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_VENDOR) ||
        !preflight_equal(before->inquiry_product,SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_PRODUCT) ||
        !preflight_equal(before->inquiry_revision,SEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_REVISION)) { return false; }
#endif
    return storage_connected(d);
}
static bool preflight_capacity16(struct xhci_device *d,bool *supported)
{
    uint8_t cdb[16]={0x9e,0x10},data[32]; cdb[13]=32; *supported=false;
    preflight_last_read_result=BLOCK_OK;
    enum usb_scsi_result result=usb_scsi_command(&d->bot,cdb,16,data,sizeof(data));
    if (result!=USB_SCSI_OK) {
        if (result==USB_SCSI_FAILED && d->bot.sense.key==5 &&
            (d->bot.sense.asc==0x20 || d->bot.sense.asc==0x24)) { return true; }
        preflight_last_read_result=result==USB_SCSI_TIMEOUT ? BLOCK_TIMEOUT :
            result==USB_SCSI_GONE || !d->bot.online ? BLOCK_OFFLINE : BLOCK_IO;
        return false;
    }
    uint64_t blocks=0; uint32_t sector=0;
    if (!usb_capacity(data,sizeof(data),true,&blocks,&sector) || blocks!=d->bot.blocks || sector!=d->bot.sector) { return false; }
    *supported=true;
    return true;
}
static bool preflight_read16(struct xhci_device *d,bool *supported)
{
    static uint8_t data[4096];
    uint8_t cdb[16]={0x88}; cdb[13]=1; *supported=false;
    preflight_last_read_result=BLOCK_OK;
    enum usb_scsi_result result=usb_scsi_command(&d->bot,cdb,16,data,d->bot.sector);
    if (result!=USB_SCSI_OK) {
        if (result==USB_SCSI_FAILED && d->bot.sense.key==5 &&
            (d->bot.sense.asc==0x20 || d->bot.sense.asc==0x24)) { return true; }
        preflight_last_read_result=result==USB_SCSI_TIMEOUT ? BLOCK_TIMEOUT :
            result==USB_SCSI_GONE || !d->bot.online ? BLOCK_OFFLINE : BLOCK_IO;
        return false;
    }
    *supported=true;
    return true;
}
static bool preflight_read_one(struct xhci_device *d,uint64_t lba,uint8_t *buffer)
{
    return preflight_read(d,lba,1,buffer,d->bot.sector);
}
static enum usb_preflight_result preflight_test_inner(struct xhci_device *d,const struct usb_preflight_identity *before)
{
    static uint8_t test_bytes[16385];
    bool capacity16=false,read16=false;
    if (!preflight_revalidate(d,before)) {
        log_text("USB_PREFLIGHT_READ_TEST=INCONCLUSIVE\nUSB_PREFLIGHT_REVALIDATION=FAIL\n");
        return USB_PREFLIGHT_INCONCLUSIVE;
    }
    log_text("USB_PREFLIGHT_REVALIDATION=PASS\n");
    log_text("USB_PREFLIGHT_READ_CAPACITY10=PASS\n");
    if (!preflight_capacity16(d,&capacity16)) {
        if (preflight_last_read_result==BLOCK_TIMEOUT || preflight_last_read_result==BLOCK_OFFLINE || preflight_last_read_result==BLOCK_BUSY) {
            log_text("USB_PREFLIGHT_READ_CAPACITY16=INCONCLUSIVE\nUSB_PREFLIGHT_GEOMETRY=INCONCLUSIVE\n");
            return preflight_read_failure();
        }
        log_text("USB_PREFLIGHT_READ_CAPACITY16=FAIL\nUSB_PREFLIGHT_GEOMETRY=FAIL\n");
        return USB_PREFLIGHT_FAIL;
    }
    log_text(capacity16 ? "USB_PREFLIGHT_READ_CAPACITY16=PASS\n" : "USB_PREFLIGHT_READ_CAPACITY16=NOT_TESTED\n");
    if (!preflight_read16(d,&read16)) {
        if (preflight_last_read_result==BLOCK_TIMEOUT || preflight_last_read_result==BLOCK_OFFLINE || preflight_last_read_result==BLOCK_BUSY) {
            log_text("USB_PREFLIGHT_READ16=INCONCLUSIVE\nUSB_PREFLIGHT_GEOMETRY=INCONCLUSIVE\n");
            return preflight_read_failure();
        }
        log_text("USB_PREFLIGHT_READ16=FAIL\nUSB_PREFLIGHT_GEOMETRY=FAIL\n");
        return USB_PREFLIGHT_FAIL;
    }
    log_text(read16 ? "USB_PREFLIGHT_READ16=PASS\n" : "USB_PREFLIGHT_READ16=NOT_TESTED\n");
    log_text("USB_PREFLIGHT_GEOMETRY=PASS\n");
    if (!preflight_read_one(d,0,test_bytes)) {
        log_text("USB_PREFLIGHT_LBA0_READ=FAIL\n");
        return preflight_read_failure();
    }
    log_text("USB_PREFLIGHT_LBA0_READ=PASS\n");
    if (!preflight_read_one(d,d->bot.blocks-1,test_bytes)) {
        log_text("USB_PREFLIGHT_LAST_LBA_READ=FAIL\n");
        return preflight_read_failure();
    }
    log_text("USB_PREFLIGHT_LAST_LBA_READ=PASS\n");
    uint32_t multi_count=d->bot.blocks>4 ? 4u : (uint32_t)d->bot.blocks;
    size_t multi_bytes=(size_t)multi_count*d->bot.sector;
    if (multi_count<2 || multi_bytes>16384 || !preflight_read(d,1,multi_count,test_bytes,multi_bytes)) {
        log_text("USB_PREFLIGHT_MULTI_SECTOR_READ=FAIL\n");
        if (multi_count<2 || multi_bytes>16384) { log_text("USB_PREFLIGHT_READ_FAILURE=BOUNDED_TEST_UNAVAILABLE\nUSB_PREFLIGHT_READ_TEST=INCONCLUSIVE\n"); return USB_PREFLIGHT_INCONCLUSIVE; }
        return preflight_read_failure();
    }
    log_text("USB_PREFLIGHT_MULTI_SECTOR_READ=PASS\n");
    if (!preflight_read(d,1,1,test_bytes+1,d->bot.sector)) {
        log_text("USB_PREFLIGHT_UNALIGNED_BUFFER_READ=FAIL\n");
        return preflight_read_failure();
    }
    log_text("USB_PREFLIGHT_UNALIGNED_BUFFER_READ=PASS\n");
    bool sequential=true;
    for (uint64_t lba=1; lba<=4 && lba<d->bot.blocks; ++lba) {
        if (!preflight_read_one(d,lba,test_bytes)) { sequential=false; break; }
    }
    if (!sequential) { log_text("USB_PREFLIGHT_SEQUENTIAL_READ=FAIL\n"); return preflight_read_failure(); }
    log_text("USB_PREFLIGHT_SEQUENTIAL_READ=PASS\n");
    uint8_t reject_cdb[16]; unsigned int reject_length=0;
    if (usb_read_cdb(reject_cdb,&reject_length,d->bot.blocks,1,d->bot.blocks)) {
        log_text("USB_PREFLIGHT_OUT_OF_RANGE_REJECTION=FAIL\nUSB_PREFLIGHT_READ_TEST=FAIL\n"); return USB_PREFLIGHT_FAIL;
    }
    log_text("USB_PREFLIGHT_OUT_OF_RANGE_REJECTION=PASS\nUSB_PREFLIGHT_READ_TEST=PASS\n");
    struct usb_preflight_partition_table table;
    enum usb_preflight_partition_status partitions=usb_preflight_partition_inspect(
        preflight_read,d,d->bot.blocks,d->bot.sector,&table);
    log_text("USB_PREFLIGHT_PARTITION_STATUS="); log_text(usb_preflight_partition_status_name(partitions)); log_text("\n");
    preflight_log_u64("USB_PREFLIGHT_PARTITION_COUNT=",table.count);
    for (uint32_t i=0;i<table.count;++i) {
        preflight_log_u64("USB_PREFLIGHT_PARTITION_INDEX=",table.partitions[i].index);
        preflight_log_u64("USB_PREFLIGHT_PARTITION_START_LBA=",table.partitions[i].first_lba);
        preflight_log_u64("USB_PREFLIGHT_PARTITION_END_LBA=",table.partitions[i].last_lba);
    }
    if (partitions==USB_PREFLIGHT_PARTITION_GPT_VALID) {
        log_text(table.primary_crc_valid && table.backup_crc_valid ? "USB_PREFLIGHT_GPT_CRC=PASS\n" : "USB_PREFLIGHT_GPT_CRC=FAIL\n");
    } else if (table.protective_mbr && partitions==USB_PREFLIGHT_PARTITION_INVALID) { log_text("USB_PREFLIGHT_GPT_CRC=FAIL\n"); }
    else { log_text("USB_PREFLIGHT_GPT_CRC=NOT_TESTED\n"); }
    if (partitions==USB_PREFLIGHT_PARTITION_IO_ERROR) { preflight_log_read_failure(); return USB_PREFLIGHT_INCONCLUSIVE; }
    if (partitions==USB_PREFLIGHT_PARTITION_INVALID) { return USB_PREFLIGHT_FAIL; }
    if (partitions==USB_PREFLIGHT_PARTITION_UNSUPPORTED || partitions==USB_PREFLIGHT_PARTITION_LIMIT) { return USB_PREFLIGHT_INCONCLUSIVE; }
    return USB_PREFLIGHT_PASS;
}
enum usb_preflight_result xhci_storage_preflight_test(struct xhci_device *d,const struct usb_preflight_identity *before)
{
    if (!d || !before) { return USB_PREFLIGHT_INCONCLUSIVE; }
    struct xhci_controller *c=d->controller;
    irq_state flags=arch_irq_save();
    if (c->servicing || c->storage_busy || c->preflight_busy || c->failed) { arch_irq_restore(flags); return USB_PREFLIGHT_INCONCLUSIVE; }
    c->preflight_busy=true; c->preflight_owner=thread_current_id()+1;
    arch_irq_restore(flags);
    enum usb_preflight_result result=preflight_test_inner(d,before);
    flags=arch_irq_save(); c->preflight_busy=false; c->preflight_owner=0; arch_irq_restore(flags);
    return result;
}
#endif
#endif
static void remember_configuration_interfaces(struct xhci_device *d,const uint8_t *configuration,
    size_t length,unsigned int *best_rank,bool *uasp_present)
{
    if (!d || !configuration || !best_rank || length<9) { return; }
    for (size_t at=9;at+2<=length;) {
        size_t descriptor_length=configuration[at];
        if (descriptor_length<2 || descriptor_length>length-at) { return; }
        if (configuration[at+1]==4 && descriptor_length>=9) {
            uint8_t cls=configuration[at+5],subclass=configuration[at+6],protocol=configuration[at+7];
            unsigned int rank=1;
            if (cls==8 && subclass==6) {
                rank=2;
                if (protocol==0x50) { rank=3; }
                if (protocol==0x62 && uasp_present) { *uasp_present=true; }
            }
            if (rank>*best_rank) {
                *best_rank=rank;
                d->diagnostic_interface_class=cls;
                d->diagnostic_interface_subclass=subclass;
                d->diagnostic_interface_protocol=protocol;
                d->diagnostic_interface_number=configuration[at+2];
                d->diagnostic_interface_alternate=configuration[at+3];
                d->diagnostic_interface_descriptor_valid=true;
            }
        }
        at+=descriptor_length;
    }
}
static bool enumerate_device(struct xhci_device *d)
{
    struct xhci_controller *c = d->controller;
    if (!allocate_device(c,d)) { return usb_enumeration_reject(d,"ALLOCATE_DEVICE","USB_DMA_DEVICE_ALLOCATION_FAILED"); }
    if (!xhci_command(c,0,(9u << 10) | ((unsigned int)c->root_ports[d->port].slot_type << 16),&d->slot)) {
        return usb_enumeration_reject(d,"ENABLE_SLOT","XHCI_ENABLE_SLOT_COMMAND_FAILED");
    }
    if (!d->slot || d->slot > c->slots) { return usb_enumeration_reject(d,"ENABLE_SLOT","XHCI_RETURNED_INVALID_SLOT_ID"); }
    c->dcbaa[d->slot] = d->output_device_address;
    d->input[1] = 3; /* Input Control: add Slot + EP0. */
    uint32_t *slot = input_context(d,1), *ep0 = input_context(d,2);
    slot[0] = d->route | (d->speed_id << 20) | (1u << 27); slot[1] = d->port << 16;
    slot[2] = d->tt_slot | (d->tt_port << 8);
    unsigned int packet = d->speed == 4 ? 512u : d->speed == 3 ? 64u : 8u;
    endpoint_context(ep0,4,packet,0,d->control.device_address);
    if (!xhci_command(c,d->input_device_address,(11u << 10) | (d->slot << 24),0)) {
        return usb_enumeration_reject(d,"ADDRESS_DEVICE","XHCI_ADDRESS_DEVICE_COMMAND_FAILED");
    }
    xhci_debug("USB PHASE: device addressed.\n");
    size_t actual;
    /* Read first eight bytes using the speed-specific default EP0 size, then
     * Evaluate Context for full-speed keyboards with larger EP0 packets. */
    if (!descriptor(d,1,8,&actual)) { return usb_enumeration_reject(d,"DEVICE_DESCRIPTOR_PREFIX","USB_CONTROL_TRANSFER_FAILED"); }
    if (actual!=8 || d->buffer[0]!=18 || d->buffer[1]!=1) {
        return usb_enumeration_reject(d,"DEVICE_DESCRIPTOR_PREFIX","SHORT_OR_INVALID_USB_DEVICE_DESCRIPTOR");
    }
    unsigned int advertised = d->buffer[7];
    if (d->speed==4) {
        if (advertised!=9) { return usb_enumeration_reject(d,"DEVICE_DESCRIPTOR_PREFIX","INVALID_SUPERSPEED_EP0_PACKET_SIZE"); }
        advertised=512;
    }
    if ((d->speed == 2 && advertised != 8) || (d->speed == 3 && advertised != 64) ||
        (d->speed == 1 && advertised != 8 && advertised != 16 && advertised != 32 && advertised != 64)) {
        return usb_enumeration_reject(d,"DEVICE_DESCRIPTOR_PREFIX","EP0_PACKET_SIZE_INVALID_FOR_USB_SPEED");
    }
    if (advertised != packet) {
        clear_input(d); d->input[1] = 2;
        uint32_t *old = d->output+c->context_size/4;
        ep0 = input_context(d,2);
        for (unsigned int i = 0; i < 5; ++i) { ep0[i] = old[i]; }
        ep0[0] &= ~7u; /* EP State is output-only; opaque words stay zero. */
        ep0[1] = (ep0[1] & 65535u) | (advertised << 16);
        if (!xhci_command(c,d->input_device_address,(13u << 10) | (d->slot << 24),0)) {
            return usb_enumeration_reject(d,"EVALUATE_CONTEXT","XHCI_EVALUATE_CONTEXT_COMMAND_FAILED");
        }
    }
    uint16_t validated;
    if (!descriptor(d,1,18,&actual)) { return usb_enumeration_reject(d,"DEVICE_DESCRIPTOR","USB_CONTROL_TRANSFER_FAILED"); }
    if (!usb_device_descriptor(d->buffer,actual,d->speed,&validated)) {
        return usb_enumeration_reject(d,"DEVICE_DESCRIPTOR","MALFORMED_OR_SPEED_INCOMPATIBLE_USB_DEVICE_DESCRIPTOR");
    }
    log_debug_hex("USB device class: ",d->buffer[4]);
    unsigned int device_class = d->buffer[4], protocol = d->buffer[6], configurations = d->buffer[17];
    log_debug_hex("USB VID: ",d->buffer[8] | (unsigned int)d->buffer[9] << 8);
    log_debug_hex("USB PID: ",d->buffer[10] | (unsigned int)d->buffer[11] << 8);
    d->vid=(uint16_t)(d->buffer[8]|(unsigned int)d->buffer[9]<<8);
    d->pid=(uint16_t)(d->buffer[10]|(unsigned int)d->buffer[11]<<8);
    d->diagnostic_device_class=d->buffer[4]; d->diagnostic_device_subclass=d->buffer[5];
    d->diagnostic_device_protocol=d->buffer[6]; d->diagnostic_device_descriptor_valid=true;
#if defined(SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL) || defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) || defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    memcpy(d->preflight_device_descriptor,d->buffer,sizeof(d->preflight_device_descriptor));
#endif
    d->bcd_device=(uint16_t)(d->buffer[12]|(unsigned int)d->buffer[13]<<8);
    d->serial_index=d->buffer[16];
    d->usb_serial[0]=0; d->usb_serial_length=0;
    d->usb_serial_valid=d->serial_index && usb_string_ascii(d,d->serial_index,d->usb_serial,sizeof(d->usb_serial),&d->usb_serial_length);
#ifndef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
    if (!d->usb_serial_valid) { return usb_enumeration_reject(d,"USB_SERIAL_DESCRIPTOR","USB_SERIAL_MISSING_OR_INVALID"); }
#endif
    log_debug_hex("USB bcdDevice: ",d->bcd_device);
    if (d->usb_serial_length) { log_debug("USB serial descriptor: "); log_debug(d->usb_serial); log_debug("\n"); }
#endif
    if (configurations > USB_CONFIGURATIONS) { return usb_enumeration_reject(d,"DEVICE_DESCRIPTOR","CONFIGURATION_COUNT_EXCEEDS_DRIVER_LIMIT"); }
    xhci_debug("USB PHASE: device descriptor validated.\n");
    bool found = false;
    bool uasp_present=false;
    unsigned int diagnostic_interface_rank=0;
#ifndef SEYRIX_AUTH_DIAGNOSTIC
    bool storage_found=false;
#endif
    for (unsigned int config = 0; config < configurations; ++config) {
        if (!control_transfer(d,128,6,(uint16_t)(0x200u | config),0,9,&actual)) {
            return usb_enumeration_reject(d,"CONFIGURATION_HEADER","USB_CONTROL_TRANSFER_FAILED");
        }
        if (actual!=9 || d->buffer[0]!=9 || d->buffer[1]!=2) {
            return usb_enumeration_reject(d,"CONFIGURATION_HEADER","SHORT_OR_INVALID_CONFIGURATION_DESCRIPTOR");
        }
        unsigned int total = (unsigned int)d->buffer[2] | (unsigned int)d->buffer[3] << 8;
        if (total < 9 || total > USB_CONFIG_MAX || !d->buffer[5]) {
            return usb_enumeration_reject(d,"CONFIGURATION_HEADER","INVALID_TOTAL_LENGTH_OR_CONFIGURATION_VALUE");
        }
        if (!control_transfer(d,128,6,(uint16_t)(0x200u | config),0,(uint16_t)total,&actual)) {
            return usb_enumeration_reject(d,"CONFIGURATION_BODY","USB_CONTROL_TRANSFER_FAILED");
        }
        if (actual!=total) { return usb_enumeration_reject(d,"CONFIGURATION_BODY","SHORT_CONFIGURATION_DESCRIPTOR"); }
        remember_configuration_interfaces(d,d->buffer,actual,&diagnostic_interface_rank,&uasp_present);
        if (!usb_configuration(d->buffer,actual,device_class == 9 ? 9 : 3,&d->interface)) {
            return usb_enumeration_reject(d,"CONFIGURATION_PARSE","MALFORMED_INTERFACE_OR_ENDPOINT_DESCRIPTOR_STRUCTURE");
        }
        if (device_class!=9 && !d->interface.endpoint) {
            if (!usb_mouse_configuration(d->buffer,actual,&d->interface)) {
                return usb_enumeration_reject(d,"MOUSE_INTERFACE_PARSE","MALFORMED_INTERFACE_OR_ENDPOINT_DESCRIPTOR_STRUCTURE");
            }
            d->mouse=d->interface.endpoint!=0;
        }
#ifndef SEYRIX_AUTH_DIAGNOSTIC
        if (device_class!=9 && !d->interface.endpoint) {
            struct usb_storage_interface storage;
            if (!usb_storage_configuration(d->buffer,actual,&storage)) {
                return usb_enumeration_reject(d,"BOT_INTERFACE_PARSE","MALFORMED_STORAGE_CONFIGURATION_OR_INVALID_BOT_ENDPOINTS");
            }
            if (storage.in && !storage_found) { d->storage_interface=storage; storage_found=true; }
#ifdef SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT
            if (storage.in && !d->preflight_storage_configuration_length) {
                d->preflight_storage_configuration_length=(uint16_t)actual;
                memcpy(d->preflight_storage_configuration,d->buffer,actual);
            }
#endif
        }
#endif
        if (!d->interface.endpoint) { continue; }
        if (device_class == 9) {
            if (!configure_hub(d,d->interface.configuration,protocol)) {
                return usb_enumeration_reject(d,"HUB_CONFIGURATION","HUB_DESCRIPTOR_OR_PORT_SETUP_FAILED");
            }
            return true;
        }
        found = true; break;
    }
#ifndef SEYRIX_AUTH_DIAGNOSTIC
    if (!found && storage_found) { return configure_storage(d); }
#endif
    if (!found) {
        if (uasp_present && !storage_found) {
            xhci_diagnostic("USB_STORAGE_UASP=UNSUPPORTED; BOT protocol 0x50 is required; no storage transport was submitted.\n");
            return usb_enumeration_reject(d,"INTERFACE_SELECTION","UASP_PROTOCOL_0X62_UNSUPPORTED_BOT_PROTOCOL_0X50_REQUIRED");
        }
        return usb_enumeration_reject(d,"INTERFACE_SELECTION","NO_SUPPORTED_HID_BOT_OR_USB2_HUB_INTERFACE");
    }
    if (d->mouse) {
        if (pointer_device && pointer_device!=d) { return usb_enumeration_reject(d,"HID_INTERFACE_SELECTION","POINTER_DEVICE_ALREADY_ASSIGNED"); }
    }
    xhci_debug(d->mouse ? "USB PHASE: HID mouse interface found.\n" : "USB PHASE: HID keyboard interface found.\n");
    if (d->speed==4 || (d->speed == 2 && d->interface.packet > 8) || (d->speed == 1 && d->interface.packet > 64)) {
        return usb_enumeration_reject(d,"HID_INTERFACE_VALIDATION","UNSUPPORTED_HID_SPEED_OR_PACKET_SIZE");
    }
    if (!control_transfer(d,0,9,d->interface.configuration,0,0,0)) {
        return usb_enumeration_reject(d,"HID_SET_CONFIGURATION","USB_CONTROL_TRANSFER_FAILED");
    }
    xhci_debug("USB PHASE: configuration selected.\n");
    if (!control_transfer(d,0x21,11,0,d->interface.interface,0,0)) {
        return usb_enumeration_reject(d,"HID_SET_PROTOCOL","BOOT_PROTOCOL_CONTROL_TRANSFER_FAILED");
    }
    /* Boot protocol is mandatory. SET_IDLE(0) is requested to suppress idle
     * retransmission; a STALL is optional and does not invalidate Boot mode. */
    (void)control_transfer(d,0x21,10,0,d->interface.interface,0,0);
    if (c->failed) { return usb_enumeration_reject(d,"HID_SET_IDLE","XHCI_CONTROLLER_FAILED_AFTER_CONTROL_TRANSFER"); }
    d->dci = (d->interface.endpoint & 15)*2+1;
    unsigned int interval;
    if (d->speed == 3) {
        if (d->interface.interval > 16) { return usb_enumeration_reject(d,"HID_ENDPOINT_INTERVAL","HIGH_SPEED_INTERVAL_OUT_OF_RANGE"); }
        interval = d->interface.interval-1;
    } else {
        /* Round full/low-speed bInterval down to its power-of-two frame rate,
         * expressed as microframe exponent (xHCI 6.2.3.6). */
        interval = 3; unsigned int frames = d->interface.interval;
        while (frames > 1) { ++interval; frames >>= 1; }
    }
    clear_input(d); d->input[1] = 1u | (1u << d->dci);
    slot = input_context(d,1);
    copy_slot(d,slot);
    slot[0] = (slot[0] & ~(31u << 27)) | (d->dci << 27);
    endpoint_context(input_context(d,d->dci+1),7,d->interface.packet,interval,d->interrupt.device_address);
    if (!xhci_command(c,d->input_device_address,(12u << 10) | (d->slot << 24),0)) {
        return usb_enumeration_reject(d,"HID_ENDPOINT_CONFIGURATION","XHCI_CONFIGURE_ENDPOINT_COMMAND_FAILED");
    }
    xhci_debug("USB PHASE: endpoint configured.\n");
    irq_state flags = arch_irq_save(); d->active = true; if (d->mouse) { pointer_device=d; } submit_report(d); arch_irq_restore(flags);
    xhci_diagnostic(d->mouse ? "USB PHASE: HID boot mouse configured, interrupt IN armed.\n" : "USB PHASE: HID boot keyboard configured, interrupt IN armed.\n"); return true;
}
static void reset_device(struct xhci_device *d)
{
    uint64_t dma_device_address[6];
    for (unsigned int i = 0; i < 6; ++i) { dma_device_address[i] = d->dma_device_address[i]; }
    *d = (struct xhci_device){0};
    for (unsigned int i = 0; i < 6; ++i) { d->dma_device_address[i] = dma_device_address[i]; }
}
static void discard_character(char c,void *context) { (void)c; (void)context; }
void xhci_input_disconnect(struct xhci_device *d)
{
    irq_state flags=arch_irq_save();
    if (!d->input_notified && !d->storage && !d->hub && d->report_trb) {
        if (!d->mouse) {
            const uint8_t empty[8]={0};
            (void)hid_keyboard_events(&d->keyboard,empty,sizeof(empty),discard_character,graphics_key,0);
        }
        if (pointer_device==d) { pointer_device=0; }
        graphics_disconnect(d->mouse ? GFX_MOUSE : GFX_KEYBOARD); d->input_notified=true;
    }
    arch_irq_restore(flags);
}
static void quarantine_controller(struct xhci_controller *c)
{
    c->failed = true;
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
        if (c->devices[i].occupied) { c->devices[i].active = false; xhci_input_disconnect(&c->devices[i]); c->devices[i].quarantined = true; }
    }
}
static void detach(struct xhci_device *d)
{
    struct xhci_controller *c = d->controller;
    if (!d->retirement_logged) {
        d->retirement_logged=true;
        xhci_diagnostic("USB: device removal or retirement detected.\n");
        device_diagnostic(d);
    }
    /* Invalidate producer before issuing Disable Slot. DMA is retained until
     * that command completes; on uncertainty retain object/slot/pages forever. */
    irq_state flags = arch_irq_save(); d->active = false; d->retiring = true;
    xhci_input_disconnect(d);
    arch_irq_restore(flags);
    d->bot.online=false;
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
    if (d->block) { block_offline(d->block); }
#endif
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
        if (c->devices[i].occupied && c->devices[i].parent == d) { detach(&c->devices[i]); }
    }
    for (unsigned int i=0;i<XHCI_DEVICES;++i) {
        if (c->devices[i].occupied && c->devices[i].parent==d) { return; }
    }
    if (d->quarantined) { return; }
    if (d->storage_retired) { goto unpublish; }
    /* EP0 has no outstanding TD after the serialized control wait. An armed
     * interrupt IN may still be Running, including while unplugged. Stop it
     * first; its forced stopped event precedes command completion on ring 0. */
    if (d->slot && d->report_trb && !c->failed) {
        __asm__ volatile ("lfence" : : : "memory");
        unsigned int state = d->output[d->dci*(c->context_size/4)] & 7u;
        if (!state || state > 4) { quarantine_controller(c); }
        if (state == 1 && !xhci_command(c,0,(15u << 10) | (d->dci << 16) | (d->slot << 24),0)) {
            __asm__ volatile ("lfence" : : : "memory");
            unsigned int final = d->output[d->dci*(c->context_size/4)] & 7u;
            if (c->failed || !c->request.done || c->request.code != 19 || (final != 2 && final != 3 && final != 4)) {
                quarantine_controller(c);
            }
        }
    }
    if (d->slot && (c->failed || !xhci_command(c,0,(10u << 10) | (d->slot << 24),0))) {
        quarantine_controller(c); xhci_error("USB: detached device DMA quarantined.\n"); return;
    }
    if (d->slot) { c->dcbaa[d->slot] = 0; }
    d->slot=0; d->storage_retired=d->storage;
unpublish:
#if !defined(SEYRIX_USB_STORAGE_REBOOT_VERIFIER) && !defined(SEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT)
    if (d->block) {
        /* Keep the stable device/context and the entire tree while any mount or
         * open handle retains a node. Offline callbacks fail without DMA. */
        flags=arch_irq_save();
        for (unsigned int i=0;i<BLOCK_LIMIT;++i) {
            struct block_device *b=block_at(i);
            if (b && (b==d->block || b->parent==d->block) && b->references) { arch_irq_restore(flags); return; }
        }
        for (unsigned int i=0;i<BLOCK_LIMIT;++i) { struct block_device *b=block_at(i); if (b && b->parent==d->block) { (void)block_unregister(b); } }
        if (!block_unregister(d->block)) { arch_irq_restore(flags); return; }
        d->block=0; arch_irq_restore(flags);
    }
#endif
    reset_device(d);
    xhci_diagnostic("USB PHASE: device detached, slot and DMA retired.\n");
}
static struct xhci_device *child(struct xhci_controller *c, struct xhci_device *parent, unsigned int port)
{
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
        struct xhci_device *d = &c->devices[i];
        if (d->occupied && d->parent == parent && (parent ? d->parent_port : d->port) == port) { return d; }
    }
    return 0;
}
static void attach(struct xhci_controller *c, struct xhci_device *parent, unsigned int port, unsigned int speed, unsigned int speed_id)
{
    if (c->failed || child(c,parent,port)) { return; }
    unsigned int occupied = 0;
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) { occupied += c->devices[i].occupied ? 1u : 0u; }
    if (occupied >= c->slots) { xhci_warn("USB: controller slot capacity reached.\n"); return; }
    struct xhci_device *d = 0;
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) { if (!c->devices[i].occupied) { d = &c->devices[i]; break; } }
    if (!d) { xhci_warn("USB: device pool full.\n"); return; }
    uint64_t dma_device_address[6]; for (unsigned int i = 0; i < 6; ++i) { dma_device_address[i] = d->dma_device_address[i]; }
    *d = (struct xhci_device){.controller=c,.occupied=true,.parent=parent,.parent_port=parent ? port : 0,
        .port=parent ? parent->port : port,.depth=parent ? parent->depth+1u : 0,.speed=speed,.speed_id=speed_id};
    for (unsigned int i = 0; i < 6; ++i) { d->dma_device_address[i] = dma_device_address[i]; }
    if (parent) {
        if (!usb_route_child(parent->route,parent->depth,port,&d->route)) { reset_device(d); return; }
        if (speed == 1 || speed == 2) {
            d->tt_slot = parent->speed == 3 ? parent->slot : parent->tt_slot;
            d->tt_port = parent->speed == 3 ? port : parent->tt_port;
        }
    }
    c->device_count = XHCI_DEVICES; /* fixed pool iteration, never an append-only lifetime limit */
    xhci_diagnostic("USB: device connected; enumeration started.\n");
    log_debug_hex("USB root port: ",d->port); log_debug_hex("USB route string: ",d->route); log_debug_hex("USB hub depth: ",d->depth);
    log_debug_hex("USB port speed ID: ",d->speed_id); log_debug_hex("USB decoded speed: ",d->speed);
    if (d->tt_slot) { log_debug_hex("USB TT hub slot: ",d->tt_slot); log_debug_hex("USB TT port: ",d->tt_port); }
    if (!enumerate_device(d)) { detach(d); }
}
static void hub_ports(struct xhci_device *hub)
{
    struct xhci_controller *c = hub->controller;
    if (hub->hub_pending && (hub->report[0] & 1u)) {
        size_t actual;
        if (!control_transfer(hub,0xa0,0,0,0,4,&actual) || actual != 4) { detach(hub); return; }
        unsigned int change = hub->buffer[2] | (unsigned int)hub->buffer[3] << 8;
        for (unsigned int bit = 0; bit < 2; ++bit) {
            if ((change & (1u << bit)) && !control_transfer(hub,0x20,1,(uint16_t)bit,0,0,0)) { detach(hub); return; }
        }
    }
    for (unsigned int p = 1; p <= hub->hub_descriptor.ports && !c->failed; ++p) {
        uint16_t status, change;
        if (!hub_status(hub,p,&status,&change)) { detach(hub); return; }
        struct xhci_device *d = child(c,hub,p);
        if (!(status & 1u) || (change & 1u) || (d && (!(status & 2u) || (status & 8u)))) {
            if (d) { detach(d); if (d->occupied) { continue; } }
            hub->hub_attempted &= (uint16_t)~(1u << p);
        }
        for (unsigned int bit = 0; bit < 5; ++bit) {
            if ((change & (1u << bit)) && !hub_feature(hub,p,16u+bit,false)) { detach(hub); return; }
        }
        d = child(c,hub,p);
        if (d && (status & 3u) == 3u && !(status & 8u)) {
            irq_state flags = arch_irq_save();
            /* Resume only this direct child. Nested children are checked by
             * their own hub, so an outer change cannot unmask stale reports. */
            d->suppressed = false;
            if (d->active && !d->hub && d->report_pending) {
                d->report_pending = false; submit_report(d);
            }
            arch_irq_restore(flags);
        }
        if (!(status & 1u) || (status & 8u) || (hub->hub_attempted & (1u << p))) { continue; }
        hub->hub_attempted |= (uint16_t)(1u << p);
        if (!hub_feature(hub,p,4,true)) { continue; }
        bool ready = false;
        for (unsigned int n = 0; n < 50 && !c->failed; ++n) {
            xhci_delay(1);
            if (!hub_status(hub,p,&status,&change) || !(status & 1u) || (status & 8u)) { break; }
            if (!(status & 16u) && (status & 2u) && (change & 16u)) { ready = true; break; }
        }
        if (!ready) { xhci_warn("USB: hub port reset/disconnect timeout.\n"); continue; }
        bool cleared = true;
        for (unsigned int bit = 0; bit < 5; ++bit) {
            if ((change & (1u << bit)) && !hub_feature(hub,p,16u+bit,false)) { cleared = false; break; }
        }
        if (!cleared) { continue; }
        if ((status & 1536u) == 1536u || ((status & 1024u) && hub->speed != 3)) {
            xhci_warn("USB: impossible hub child speed.\n"); continue;
        }
        unsigned int speed = status & 512u ? 2u : status & 1024u ? 3u : 1u;
        /* Hub wPortStatus encodes USB2 speed, not controller-specific PSIV. */
        unsigned int speed_id = 0;
        for (unsigned int id = 1; id < 16; ++id) { if (c->root_ports[hub->port].speeds[id] == speed) { speed_id = id; break; } }
        if (speed_id) { attach(c,hub,p,speed,speed_id); }
    }
    irq_state flags = arch_irq_save();
    if (hub->active && hub->hub_pending && !c->failed) { hub->hub_pending = false; submit_report(hub); }
    arch_irq_restore(flags);
}
void xhci_topology_service(struct xhci_controller *c)
{
    irq_state service_flags=arch_irq_save();
    if (c->servicing || c->storage_busy || c->preflight_busy || c->failed) { arch_irq_restore(service_flags); return; }
    c->servicing = true; c->topology_owner=thread_current_id()+1; arch_irq_restore(service_flags);
    for (unsigned int i = 0; i < XHCI_DEVICES && !c->failed; ++i) {
        if (c->devices[i].occupied && !c->devices[i].active) { detach(&c->devices[i]); }
    }
    for (unsigned int port = 1; port <= c->ports && !c->failed; ++port) {
        uint32_t offset = c->op+0x400+(port-1)*16, value = xhci_read(c,offset);
        struct xhci_root_port *root = &c->root_ports[port];
        struct xhci_device *d = child(c,0,port);
        bool connected = (value & 1u) != 0;
        irq_state flags = arch_irq_save(); bool changed = root->changed; root->changed = false; arch_irq_restore(flags);
        if (!connected || changed || (value & (1u << 17)) || (d && !(value & 2u))) {
            if (d && !d->retirement_logged) { xhci_debug_hex("USB DIAG: root topology retirement PORTSC: ",value); xhci_debug_hex(" root event flag: ",changed); }
            if (d) { detach(d); if (d->occupied) { continue; } }
            root->attempted = false;
        }
        root->connected = connected; root->enabled = (value & 2u) != 0;
        root->speed_id = (uint8_t)((value >> 10) & 15u);
        xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | (value & UINT32_C(0x00fe0000)));
        if (!connected || root->attempted) { continue; }
        root->attempted = true;
        if (!root->capability) { continue; }
        if (!(value & 512u) && c->port_power_control) { xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | 512u); xhci_delay(10); }
        value = xhci_read(c,offset); if (!(value & 1u)) { continue; }
        root->resetting = true;
        xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | 16u);
        bool ready = false;
        for (unsigned int n = 0; n < 100; ++n) {
            value = xhci_read(c,offset);
            if (!(value & 1u)) { break; }
            if (!(value & 16u) && (value & 2u)) { ready = true; break; }
            xhci_delay(1);
        }
        root->resetting = false; root->enabled = ready;
        xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | (value & UINT32_C(0x00fe0000)));
        if (!ready) { xhci_warn("USB: port reset/enable timeout or disconnect.\n"); continue; }
        unsigned int id = (value >> 10) & 15u, speed = root->speeds[id]; root->speed_id = (uint8_t)id;
        if (speed >= 1 && speed <= 4) { attach(c,0,port,speed,id); }
    }
    /* Parent slots precede children at initial attach. Two passes ensure nested
     * hub discovery is bounded even when replug fills an earlier free object. */
    for (unsigned int depth = 0; depth < USB_HUB_DEPTH && !c->failed; ++depth) {
        for (unsigned int i = 0; i < XHCI_DEVICES && !c->failed; ++i) {
            struct xhci_device *d = &c->devices[i];
            if (d->occupied && d->active && d->hub && d->depth == depth) { hub_ports(d); }
        }
    }
    service_flags=arch_irq_save(); c->servicing = false; c->topology_owner=0; arch_irq_restore(service_flags);
}
void xhci_ports(struct xhci_controller *c)
{
    /* Reserve reusable DMA capacity before the interactive PMM baseline.
     * Detach returns objects to this pool after Disable Slot, never to PMM. */
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
        c->devices[i].controller = c;
        if (!allocate_device(c,&c->devices[i])) { c->failed = true; return; }
    }
    bool powered = false;
    if (c->port_power_control) {
        for (unsigned int port = 1; port <= c->ports; ++port) {
            uint32_t offset = c->op+0x400+(port-1)*16, value = xhci_read(c,offset);
            if (!(value & 512u)) { xhci_write(c,offset,(value & UINT32_C(0x0e000200)) | 512u); powered = true; }
        }
    }
    if (powered) { xhci_delay(10); }
    xhci_topology_service(c);
}
static void emit(char c, void *context)
{
    struct xhci_controller *controller = context;
    controller->first_input = true; if (!graphics_active()) { keyboard_push(c); }
}
bool xhci_retire_event(struct xhci_controller *c, const struct xhci_trb *e)
{
    unsigned int code = e->status >> 24, slot = e->control >> 24, endpoint = (e->control >> 16) & 31u;
    if (code < 26 || code > 28 || ((e->control >> 10) & 63u) != 32 || (e->control & 4u)) { return false; }
    for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
        struct xhci_device *d = &c->devices[i];
        if (!d->occupied || !d->retiring || d->slot != slot || endpoint != d->dci) { continue; }
        uint64_t pointer = e->parameter & ~UINT64_C(15);
        return pointer >= d->interrupt.device_address && pointer < d->interrupt.device_address+4096u;
    }
    return false;
}
void xhci_report_event(struct xhci_controller *c, const struct xhci_trb *e)
{
    if (c->failed) { return; }
    unsigned int slot = e->control >> 24, endpoint = (e->control >> 16) & 31;
    for (unsigned int i = 0; i < c->device_count; ++i) {
        struct xhci_device *d = &c->devices[i];
        if (!d->occupied || d->slot != slot || d->dci != endpoint || (e->parameter & ~UINT64_C(15)) != d->report_trb) { continue; }
        if (!d->active) { return; }
        count_report(&d->report_completions);
        uint64_t report_start=latency_time_ns();
        if(d->mouse) {
            if(d->report_completions>1) {
                uint64_t delta=report_start-d->report_last_ns;
                if(!d->report_intervals || delta<d->report_interval_min_ns) { d->report_interval_min_ns=delta; }
                if(delta>d->report_interval_max_ns) { d->report_interval_max_ns=delta; }
                ++d->report_intervals;
            }
            d->report_last_ns=report_start;
        }
        d->report_code=e->status>>24; d->report_remaining=e->status&0xffffff;
        struct xhci_device *parent = d->parent;
        for (unsigned int depth = 0; parent && depth < USB_HUB_DEPTH; ++depth) {
            if (!parent->active) { d->suppressed = true; d->report_pending = true; return; }
            parent = parent->parent;
        }
        if (!(xhci_read(c,c->op+0x400+(d->port-1)*16) & 1u)) { d->active = false; return; }
        unsigned int code = e->status >> 24, remaining = e->status & 0xffffff;
        if (code != 1 && code != 13) { count_report(&d->report_invalid); ++c->errors; d->active = false; return; }
        if (d->hub) {
            unsigned int length = (d->hub_descriptor.ports+8u)/8u;
            unsigned int bits = (d->hub_descriptor.ports+1u) % 8u;
            if (remaining || (bits && (d->report[length-1] >> bits))) { ++c->errors; d->active = false; return; }
            unsigned int bitmap = d->report[0] | (length == 2 ? (unsigned int)d->report[1] << 8 : 0);
            for (unsigned int i = 0; i < XHCI_DEVICES; ++i) {
                struct xhci_device *descendant = &c->devices[i], *ancestor = descendant;
                for (unsigned int depth = 0; ancestor && depth < USB_HUB_DEPTH; ++depth) {
                    if (ancestor->parent == d && ((bitmap & 1u) || (bitmap & (1u << ancestor->parent_port)))) {
                        descendant->suppressed = true; break;
                    }
                    ancestor = ancestor->parent;
                }
            }
            d->hub_pending = true; /* Rearm only after worker clears port changes. */
            return;
        }
        if (d->suppressed) { d->report_pending = true; return; }
        int8_t dx=0,dy=0,wheel=0; uint8_t buttons=0;
#if SEYRIX_LOG_LEVEL >= SEYRIX_LOG_TRACE_VALUE
        uint8_t traced_keyboard_report[8];
        uint8_t traced_mouse_x=0,traced_mouse_y=0;
#endif
        if (d->mouse && remaining<=d->report_length && d->report_length-remaining>=3) {
            d->report_prefix=(uint32_t)d->report[0]<<16|(uint32_t)d->report[1]<<8|d->report[2];
        }
        bool valid=d->mouse ? remaining<=d->report_length && hid_mouse_report_ex(d->report,d->report_length-remaining,&dx,&dy,&buttons,&wheel) :
            !remaining && hid_keyboard_events(&d->keyboard,d->report,8,emit,graphics_key,c);
        uint64_t parsed=d->mouse ? latency_time_ns() : 0;
        if (valid) {
            count_report(&d->report_valid);
            if (d->mouse) {
                graphics_latency_sample(GFX_STAGE_PARSE,parsed-report_start);
                graphics_mouse_wheel(dx,dy,buttons,wheel);
                graphics_latency_sample(GFX_STAGE_ENQUEUE,latency_time_ns()-parsed);
            }
#if SEYRIX_LOG_LEVEL >= SEYRIX_LOG_TRACE_VALUE
            if (!d->mouse) { memcpy(traced_keyboard_report,d->report,sizeof(traced_keyboard_report)); }
            else { traced_mouse_x=d->report[1]; traced_mouse_y=d->report[2]; }
#endif
#ifndef SEYRIX_AUTH_DIAGNOSTIC
            if (!c->reports) { xhci_debug("USB PHASE: first HID report.\n"); }
#endif
             ++c->reports; }
        else { count_report(&d->report_invalid); ++c->errors; }
        uint64_t rearm=d->mouse ? latency_time_ns() : 0;
        submit_report(d);
        uint64_t finished=latency_time_ns();
        if(d->mouse && valid) { graphics_latency_sample(GFX_STAGE_REARM,finished-rearm); }
#if SEYRIX_LOG_LEVEL >= SEYRIX_LOG_TRACE_VALUE
        if(valid && d->mouse && (dx || dy || buttons || wheel) && mouse_trace_reports<32u) {
            trace_hid_report(d,dx,dy,traced_mouse_x,traced_mouse_y,buttons,traced_keyboard_report);
            ++mouse_trace_reports;
        } else if(valid && !d->mouse &&
                  (!keyboard_trace_have_report || memcmp(traced_keyboard_report,keyboard_trace_last_report,
                                                         sizeof(keyboard_trace_last_report))!=0)) {
            memcpy(keyboard_trace_last_report,traced_keyboard_report,sizeof(keyboard_trace_last_report));
            keyboard_trace_have_report=true;
            if(keyboard_report_active(traced_keyboard_report) && keyboard_trace_reports<32u) {
                trace_hid_report(d,dx,dy,traced_mouse_x,traced_mouse_y,buttons,traced_keyboard_report);
                ++keyboard_trace_reports;
            }
        }
#endif
        uint64_t elapsed=finished-report_start;
        if(elapsed>d->report_service_max_ns) { d->report_service_max_ns=elapsed; }
        return;
    }
    ++c->unexpected;
}

#ifdef SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL
static bool usbw_revalidate(struct xhci_device *d)
{
    size_t actual=0,serial_length=0,vpd80_length=0,vpd83_length=0;
    uint8_t serial_index=0, vpd80[255],vpd83[255]; char serial[64];
    uint16_t packet=0;
    if (!d || !storage_connected(d) || d->controller->failed ||
        !descriptor(d,1,18,&actual) || !usb_device_descriptor(d->buffer,actual,d->speed,&packet) ||
        d->buffer[8]!=(uint8_t)USBW_VID || d->buffer[9]!=(uint8_t)(USBW_VID>>8) ||
        d->buffer[10]!=(uint8_t)USBW_PID || d->buffer[11]!=(uint8_t)(USBW_PID>>8) ||
        ((uint16_t)d->buffer[12]|(uint16_t)d->buffer[13]<<8)!=USBW_BCD_DEVICE) { return false; }
    serial_index=d->buffer[16];
    if (!usb_string_ascii(d,serial_index,serial,sizeof(serial),&serial_length) ||
        !usb_text_equal(serial,USBW_SERIAL) || !usb_scsi_discover(&d->bot) ||
        d->bot.blocks!=USBW_BLOCKS || d->bot.sector!=USBW_SECTOR ||
        !usb_text_equal(d->bot.vendor,USBW_VENDOR) || !usb_text_equal(d->bot.product,USBW_PRODUCT) ||
        !usb_text_equal(d->bot.revision,USBW_REVISION) ||
        !usb_storage_identity_vpd(&d->bot,vpd80,&vpd80_length,vpd83,&vpd83_length) ||
        vpd80_length!=d->vpd80_length || vpd83_length!=d->vpd83_length ||
        memcmp(vpd80,d->vpd80,vpd80_length) || memcmp(vpd83,d->vpd83,vpd83_length) ||
        !vpd83_well_formed(vpd83,vpd83_length) || serial_length!=d->usb_serial_length ||
        memcmp(serial,d->usb_serial,serial_length)) { return false; }
    return storage_connected(d);
}

bool xhci_storage_experimental_controller(struct xhci_controller *c)
{
    if (!c || c->failed || c->quarantined || c->pci.vendor_id!=USBW_PCI_VENDOR || c->pci.device_id!=USBW_PCI_DEVICE_ID ||
        c->pci.segment!=USBW_PCI_SEGMENT || c->pci.bus!=USBW_PCI_BUS ||
        c->pci.device!=USBW_PCI_DEVICE || c->pci.function!=USBW_PCI_FUNCTION) {
        log_text("USB experimental controller identity rejected.\n"); return false;
    }
    struct xhci_device *target=0; unsigned int serial_matches=0,keyboards=0,storage_count=0;
    for (unsigned int i=0;i<XHCI_DEVICES;++i) {
        struct xhci_device *d=&c->devices[i];
        if (!d->occupied) { continue; }
        if (d->storage) {
            ++storage_count;
            if (usb_text_equal(d->usb_serial,USBW_SERIAL)) { ++serial_matches; target=d; }
        } else if (d->active && !d->hub && !d->mouse && d->report_trb) { ++keyboards; }
    }
    if (serial_matches!=1 || !target || !target->active || target->retiring || target->parent ||
        target->vid!=USBW_VID || target->pid!=USBW_PID || target->bcd_device!=USBW_BCD_DEVICE ||
        target->port!=USBW_ROOT_PORT || target->route!=USBW_ROUTE || target->depth!=USBW_DEPTH ||
        target->bot.blocks!=USBW_BLOCKS || target->bot.sector!=USBW_SECTOR || !keyboards || !storage_count) {
        log_text("USB experimental target selection rejected: no unique exact device, geometry, topology or USB keyboard.\n"); return false;
    }
    if (!usbw_revalidate(target)) { log_text("USB experimental target identity revalidation failed before authorization.\n"); return false; }
    log_text("USB experimental run ID: "); log_text(USBW_RUN_ID); log_text("\n");
    log_hex("USB experiment controller PCI segment/bus/device/function: ",
        ((uint64_t)c->pci.segment<<24)|((uint64_t)c->pci.bus<<16)|((uint64_t)c->pci.device<<8)|c->pci.function);
    log_hex("USB experiment root port/route/depth: ",((uint64_t)target->port<<40)|((uint64_t)target->route<<8)|target->depth);
    log_text("USB experiment target VID:PID / bcdDevice: "); log_hex("VID:PID: ",((uint64_t)target->vid<<16)|target->pid);
    log_hex("bcdDevice: ",target->bcd_device);
    log_text("USB experiment serial: "); log_text(target->usb_serial); log_text("\n");
    log_text("USB experiment SCSI INQUIRY: "); log_text(target->bot.vendor); log_text(" | ");
    log_text(target->bot.product); log_text(" | "); log_text(target->bot.revision); log_text("\n");
    log_text("USB experiment block bytes/count: "); log_hex("sector: ",target->bot.sector); log_hex("blocks: ",target->bot.blocks);
    log_vpd("USB experiment VPD 0x80: ",target->vpd80,target->vpd80_length);
    log_vpd("USB experiment VPD 0x83: ",target->vpd83,target->vpd83_length);
    log_hex("USB experimental scratch start LBA: ",USBW_LBA);
    log_hex("USB experimental scratch count: ",USBW_COUNT);
    log_hex("USB experimental scratch last LBA: ",USBW_LBA+USBW_COUNT-1);
    log_text("USB experimental snapshot SHA-256: "); log_text(USBW_SNAPSHOT_SHA256); log_text("\n");
    log_text("USB experimental pattern SHA-256: "); log_text(USBW_PATTERN_SHA256); log_text("\n");
    static const char owner_token[]="Seyrix Phase 8B.2 disposable QEMU lease";
    irq_state flags=arch_irq_save();
    bool claimed=block_usb_experiment_claim(target->block,owner_token,USBW_LBA,USBW_COUNT);
    arch_irq_restore(flags);
    if (!claimed) { log_text("USB experimental ownership lease rejected; no write command submitted.\n"); return false; }

    static const char prompt[]="Disposable QEMU regular-file USB write experiment. One run-bound 4096-byte scratch transaction; no restoration.\n";
    static const char instruction[]="Type the exact one-time confirmation shown below on the USB keyboard.\n";
    tty_write(prompt,sizeof(prompt)-1); tty_write(instruction,sizeof(instruction)-1);
    tty_write(USBW_CONFIRMATION,sizeof(USBW_CONFIRMATION)-1); tty_write("\n> ",3);
    char confirmation[96];
    if (!tty_runbound_line(confirmation,sizeof(confirmation)) || !usb_text_equal(confirmation,USBW_CONFIRMATION)) {
        flags=arch_irq_save(); (void)block_usb_experiment_release(target->block,owner_token,false); arch_irq_restore(flags);
        log_text("USB experimental confirmation rejected; no write command submitted.\n"); return false;
    }
    /* Freshly rediscover USB and SCSI identity after confirmation. The exact
     * current topology must still select this sole run-serial match. */
    serial_matches=0;
    for (unsigned int i=0;i<XHCI_DEVICES;++i) {
        struct xhci_device *d=&c->devices[i];
        if (d->occupied && d->storage && usb_text_equal(d->usb_serial,USBW_SERIAL)) { ++serial_matches; }
    }
    if (serial_matches!=1 || !usbw_revalidate(target)) {
        flags=arch_irq_save(); (void)block_usb_experiment_release(target->block,owner_token,false); arch_irq_restore(flags);
        log_text("USB experimental post-confirmation rediscovery failed; no write command submitted.\n"); return false;
    }
    log_text("USB experimental one-time run-bound authorization accepted.\n");
    enum usb_storage_experiment_failure failure=USB_STORAGE_EXPERIMENT_FAILURE_NONE;
    enum usb_storage_experiment_transport transport=USB_STORAGE_TRANSPORT_OK;
    enum usb_storage_experiment_transport_stage transport_stage=USB_STORAGE_STAGE_NONE;
    enum usb_storage_experiment_result result=usb_storage_experimental_transaction(&target->bot,target->block,owner_token,
        &failure,&transport,&transport_stage);
    const char *result_name=result==USB_STORAGE_EXPERIMENT_PATTERN_VERIFIED ? "PATTERN_VERIFIED" :
        result==USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN ? "WRITE_OUTCOME_UNKNOWN" :
        result==USB_STORAGE_EXPERIMENT_PREFLIGHT_FAILED ? "PREFLIGHT_FAILED" : "REJECTED";
    const char *failure_name=failure==USB_STORAGE_EXPERIMENT_FAILURE_NONE ? "none" :
        failure==USB_STORAGE_EXPERIMENT_FAILURE_PREFLIGHT_INVALID ? "preflight_invalid" :
        failure==USB_STORAGE_EXPERIMENT_FAILURE_PREWRITE_READ ? "prewrite_read_failed" :
        failure==USB_STORAGE_EXPERIMENT_FAILURE_SNAPSHOT_MISMATCH ? "snapshot_mismatch" :
        failure==USB_STORAGE_EXPERIMENT_FAILURE_WRITE_TRANSPORT_OR_CSW ? "write_transport_or_csw_uncertain" :
        failure==USB_STORAGE_EXPERIMENT_FAILURE_WRITE_DEVICE_ERROR ? "write_device_error_uncertain" :
        failure==USB_STORAGE_EXPERIMENT_FAILURE_WRITE_XHCI_COMPLETION ? "write_xhci_completion_uncertain" :
        failure==USB_STORAGE_EXPERIMENT_FAILURE_SYNCHRONIZE_CACHE ? "synchronize_cache_uncertain" : "readback_failed_or_mismatched";
    const char *outcome=result==USB_STORAGE_EXPERIMENT_PATTERN_VERIFIED ? "pattern_verified" :
        result==USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN ? "unknown" : "write_not_submitted";
    bool lease_frozen=false,lease_released=false;
    if (result==USB_STORAGE_EXPERIMENT_PATTERN_VERIFIED) {
        flags=arch_irq_save(); lease_released=block_usb_experiment_release(target->block,owner_token,false); arch_irq_restore(flags);
        if (!lease_released) { log_text("USB experiment lease release failed after verified readback.\n"); }
    } else if (result==USB_STORAGE_EXPERIMENT_OUTCOME_UNKNOWN) {
        target->bot.online=false;
        flags=arch_irq_save(); lease_frozen=block_usb_experiment_release(target->block,owner_token,true); arch_irq_restore(flags);
    } else {
        flags=arch_irq_save(); lease_released=block_usb_experiment_release(target->block,owner_token,false); arch_irq_restore(flags);
    }
    log_text("USB_WRITE_TRANSACTION_RESULT {\"schema\":2,\"run_id\":\""); log_text(USBW_RUN_ID);
    log_text("\",\"result\":\""); log_text(result_name); log_text("\",\"failure_reason\":\"");
    log_text(failure_name); log_text("\",\"outcome\":\""); log_text(outcome);
    log_text("\",\"transport_outcome\":\""); log_text(usb_storage_experiment_transport_name(transport));
    log_text("\",\"transport_stage\":\""); log_text(usb_storage_experiment_stage_name(transport_stage));
    log_text("\",\"lease_frozen\":"); log_text(lease_frozen ? "true" : "false");
    log_text(",\"lease_released\":"); log_text(lease_released ? "true" : "false");
    log_text(",\"controller_failed\":"); log_text(target->controller->failed ? "true" : "false");
    log_text(",\"dma_quarantined\":"); log_text(target->controller->quarantined ? "true" : "false");
    log_text(",\"interrupts_masked\":"); log_text(target->controller->containment_interrupt_masked ? "true" : "false");
    log_text(",\"halt_requested\":"); log_text(target->controller->containment_halt_requested ? "true" : "false");
    log_text(",\"halt_confirmed\":"); log_text(target->controller->containment_halt_confirmed ? "true" : "false");
    log_text(",\"pci_bus_master_disabled\":"); log_text(target->controller->containment_bus_master_disabled ? "true" : "false");
#ifdef SEYRIX_USB_STORAGE_FAULT_INJECTION
    log_text(",\"fault_id\":\""); log_text(USBW_FAULT_ID);
    log_text("\",\"fault_event_fired\":"); log_text(target->controller->fault_event_fired ? "true" : "false");
    log_text(",\"fault_gate_fired\":"); log_text(target->controller->fault_gate_fired ? "true" : "false");
    log_text(",\"fault_device_error_observed\":"); log_text(target->bot.fault_fired ? "true" : "false");
#else
    log_text(",\"fault_id\":null,\"fault_event_fired\":false");
#endif
    log_text("}\n");
    return result==USB_STORAGE_EXPERIMENT_PATTERN_VERIFIED && lease_released;
}
#endif
