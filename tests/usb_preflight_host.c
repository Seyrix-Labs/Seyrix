#include <seyrix/usb_preflight.h>
#include <stdio.h>
#include <string.h>

#define TEST_BLOCKS 128u
#define MEDIA_BYTES (TEST_BLOCKS * 4096u)
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"usb_preflight_host:%d: %s\n",__LINE__,#x); return 1; } } while (0)

static uint8_t media[MEDIA_BYTES];
static uint32_t sector_size;
static uint64_t block_count;
static unsigned int reads;
static int fail_read;

static uint32_t crc32(const uint8_t *data,size_t length)
{
    uint32_t crc=UINT32_C(0xffffffff);
    for (size_t i=0;i<length;++i) {
        crc^=data[i];
        for (unsigned int bit=0;bit<8;++bit) { crc=(crc>>1)^(UINT32_C(0xedb88320)&(uint32_t)-(int32_t)(crc&1u)); }
    }
    return ~crc;
}
static void le32(uint8_t *p,uint32_t value)
{ for (unsigned int i=0;i<4;++i) { p[i]=(uint8_t)value; value>>=8; } }
static void le64(uint8_t *p,uint64_t value)
{ for (unsigned int i=0;i<8;++i) { p[i]=(uint8_t)value; value>>=8; } }
static bool read_media(void *context,uint64_t lba,uint32_t count,void *buffer,size_t bytes)
{
    (void)context;
    if (!count || !buffer || lba>=block_count || count>block_count-lba ||
        count>SIZE_MAX/sector_size || bytes!=(size_t)count*sector_size) { return false; }
    ++reads;
    if (fail_read) { return false; }
    memcpy(buffer,media+(size_t)lba*sector_size,bytes);
    return true;
}
static void reset_media(uint32_t sector)
{
    memset(media,0,sizeof(media)); sector_size=sector; block_count=TEST_BLOCKS; reads=0;
}
static void protective_mbr(void)
{
    uint8_t *entry=media+446; entry[4]=0xee; le32(entry+8,1); le32(entry+12,(uint32_t)(block_count-1));
    media[510]=0x55; media[511]=0xaa;
}
static void gpt_header(uint8_t *p,uint64_t current,uint64_t backup,uint64_t entries_lba,
                       uint64_t last_usable,uint32_t entries_crc)
{
    memcpy(p,"EFI PART",8); le32(p+8,UINT32_C(0x00010000)); le32(p+12,92);
    le64(p+24,current); le64(p+32,backup); le64(p+40,34); le64(p+48,last_usable);
    p[56]=0x11; p[72]=(uint8_t)entries_lba; le64(p+72,entries_lba);
    le32(p+80,1); le32(p+84,128); le32(p+88,entries_crc);
    le32(p+16,crc32(p,92));
}
static void make_gpt(uint32_t sector,bool bad_entry_crc,bool bad_partition_range)
{
    reset_media(sector); protective_mbr();
    uint8_t *primary_entry=media+2u*sector;
    uint8_t *backup_entry=media+(TEST_BLOCKS-2u)*sector;
    primary_entry[0]=1; primary_entry[16]=2;
    le64(primary_entry+32,40); le64(primary_entry+40,bad_partition_range ? TEST_BLOCKS : 60);
    memcpy(backup_entry,primary_entry,128);
    uint32_t entry_crc=crc32(primary_entry,128);
    if (bad_entry_crc) { primary_entry[64]^=0x80; backup_entry[64]^=0x80; }
    uint8_t *primary=media+sector,*backup=media+(TEST_BLOCKS-1u)*sector;
    gpt_header(primary,1,TEST_BLOCKS-1,2,TEST_BLOCKS-34,entry_crc);
    gpt_header(backup,TEST_BLOCKS-1,1,TEST_BLOCKS-2,TEST_BLOCKS-34,entry_crc);
}
static void put_vpd83(struct usb_preflight_identity *id,uint8_t last)
{
    uint8_t page[]={0,0x83,0,12,1,3,0,8,0x50,0x01,0x02,0x03,0x04,0x05,0x06,0x07};
    page[15]=last; memcpy(id->vpd83,page,sizeof(page)); id->vpd83_length=sizeof(page);
}
static void put_ambiguous_vpd83(struct usb_preflight_identity *id)
{
    uint8_t page[]={0,0x83,0,24,
        1,3,0,8,0x50,0x01,0x02,0x03,0x04,0x05,0x06,0x07,
        1,3,0,8,0x50,0x01,0x02,0x03,0x04,0x05,0x06,0x08};
    memcpy(id->vpd83,page,sizeof(page)); id->vpd83_length=sizeof(page);
}
static struct usb_preflight_identity target(void)
{
    struct usb_preflight_identity id={0};
    id.mass_storage=true; id.bot_supported=true; id.geometry_valid=true; id.inquiry_valid=true;
    id.logical_blocks=USB_PREFLIGHT_EXPECTED_BLOCKS; id.logical_sector_size=USB_PREFLIGHT_EXPECTED_SECTOR;
    id.capacity_bytes=USB_PREFLIGHT_EXPECTED_BYTES;
    /* These are synthetic host fixture strings. Phase 8B.5 has no captured
     * SCSI INQUIRY identity for the physical Hitachi disk. */
    memcpy(id.inquiry_vendor,"TESTDISK",8); memcpy(id.inquiry_product,"SYNTHETIC FIXTURE",16); memcpy(id.inquiry_revision,"1.0",3);
    id.usb_serial_valid=true; id.usb_serial_length=16; memcpy(id.usb_serial,"0123456789ABCDEF",16);
    put_vpd83(&id,0x07);
    return id;
}

int main(void)
{
    uint64_t capacity=0;
    CHECK(usb_preflight_geometry(USB_PREFLIGHT_EXPECTED_BLOCKS,512,&capacity));
    CHECK(capacity==USB_PREFLIGHT_EXPECTED_BYTES);
    CHECK(!usb_preflight_geometry(UINT64_MAX,512,&capacity));
    CHECK(!usb_preflight_geometry(100,520,&capacity));

    struct usb_preflight_identity devices[2]={target(),target()};
    size_t candidates=0;
    char identifier[40];
    CHECK(usb_preflight_target_candidate(&devices[0]));
    CHECK(usb_preflight_target_classify(devices,1,SIZE_MAX,false,&candidates)==USB_PREFLIGHT_TARGET_CANDIDATE && candidates==1);
    CHECK(usb_preflight_target_classify(devices,1,0,true,&candidates)==USB_PREFLIGHT_TARGET_CONFIRMED);
    CHECK(usb_preflight_identity_unchanged(&devices[0],&devices[0]));
    struct usb_preflight_identity changed=devices[0]; changed.logical_blocks++;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.usb_pid++;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.storage_interface_protocol=0x62;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.usb_descriptor_snapshot[7]^=1;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.storage_configuration_length=1;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.usb_serial[0]^=1;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.bot_supported=false;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.inquiry_vendor[0]^=1;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.inquiry_product[0]^=1;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.inquiry_revision[0]^=1;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    changed=devices[0]; changed.vpd83[15]^=1;
    CHECK(!usb_preflight_identity_unchanged(&devices[0],&changed));
    CHECK(usb_preflight_target_classify(devices,1,0,false,&candidates)==USB_PREFLIGHT_IDENTITY_INSUFFICIENT);
    CHECK(usb_preflight_target_classify(devices,2,0,true,&candidates)==USB_PREFLIGHT_MULTIPLE_CANDIDATES && candidates==2);
    struct usb_preflight_identity reordered[2]={devices[1],devices[0]};
    CHECK(usb_preflight_target_classify(reordered,2,1,true,&candidates)==USB_PREFLIGHT_MULTIPLE_CANDIDATES && candidates==2);
    devices[1].logical_blocks=100; devices[1].logical_sector_size=512; devices[1].capacity_bytes=51200;
    memcpy(devices[1].usb_serial,devices[0].usb_serial,sizeof(devices[0].usb_serial));
    put_vpd83(&devices[1],0x08);
    CHECK(usb_preflight_target_classify(devices,2,0,true,&candidates)==USB_PREFLIGHT_TARGET_CONFIRMED);
    put_vpd83(&devices[1],0x07);
    CHECK(usb_preflight_target_classify(devices,2,0,true,&candidates)==USB_PREFLIGHT_IDENTITY_INSUFFICIENT);
    devices[0].vpd83_length=0;
    CHECK(usb_preflight_target_classify(devices,1,0,true,&candidates)==USB_PREFLIGHT_IDENTITY_INSUFFICIENT);
    devices[0]=target(); devices[0].vpd83[7]=0xff;
    CHECK(usb_preflight_vpd83_identifier_status(devices[0].vpd83,devices[0].vpd83_length,identifier,sizeof(identifier))==USB_PREFLIGHT_VPD83_MALFORMED);
    CHECK(usb_preflight_target_classify(devices,1,0,true,&candidates)==USB_PREFLIGHT_IDENTITY_INSUFFICIENT);
    devices[0]=target(); put_ambiguous_vpd83(&devices[0]);
    CHECK(usb_preflight_vpd83_identifier_status(devices[0].vpd83,devices[0].vpd83_length,identifier,sizeof(identifier))==USB_PREFLIGHT_VPD83_AMBIGUOUS);
    CHECK(!usb_preflight_vpd83_identifier(devices[0].vpd83,devices[0].vpd83_length,identifier,sizeof(identifier)));
    CHECK(usb_preflight_target_classify(devices,1,0,true,&candidates)==USB_PREFLIGHT_IDENTITY_INSUFFICIENT);
    devices[0]=target(); devices[0].vpd83_length=0;
    CHECK(usb_preflight_vpd83_identifier_status(devices[0].vpd83,devices[0].vpd83_length,identifier,sizeof(identifier))==USB_PREFLIGHT_VPD83_ABSENT);
    devices[0]=target();
    uint8_t no_lu[]={0,0x83,0,5,1,0x10,0,1,0};
    memcpy(devices[0].vpd83,no_lu,sizeof(no_lu)); devices[0].vpd83_length=sizeof(no_lu);
    CHECK(usb_preflight_vpd83_identifier_status(devices[0].vpd83,devices[0].vpd83_length,identifier,sizeof(identifier))==USB_PREFLIGHT_VPD83_NO_LU_DESIGNATOR);
    devices[0]=target(); devices[0].inquiry_valid=false;
    CHECK(!usb_preflight_target_candidate(&devices[0]));
    devices[0]=target(); devices[0].capacity_bytes--;
    CHECK(!usb_preflight_target_candidate(&devices[0]));
    CHECK(usb_preflight_target_classify(devices,1,0,true,&candidates)==USB_PREFLIGHT_TARGET_MISMATCH);
    CHECK(usb_preflight_target_classify(0,0,0,false,&candidates)==USB_PREFLIGHT_DEVICE_UNAVAILABLE);
    devices[0]=target();
    CHECK(usb_preflight_vpd83_identifier(devices[0].vpd83,devices[0].vpd83_length,identifier,sizeof(identifier)));
    CHECK(!strcmp(identifier,"t3:5001020304050607"));
    devices[0].vpd83[7]=0xff;
    CHECK(!usb_preflight_vpd83_identifier(devices[0].vpd83,devices[0].vpd83_length,identifier,sizeof(identifier)));

    reset_media(512); media[510]=0x55; media[511]=0xaa;
    media[450]=0x07; le32(media+454,8); le32(media+458,16);
    struct usb_preflight_partition_table table;
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_MBR_VALID);
    CHECK(table.count==1 && table.partitions[0].first_lba==8 && table.partitions[0].last_lba==23);
    media[466]=0x83; le32(media+470,16); le32(media+474,16);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_INVALID);
    reset_media(512); media[510]=0x55; media[511]=0xaa; media[450]=0x07; le32(media+454,120); le32(media+458,20);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_INVALID);

    make_gpt(512,false,false);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_GPT_VALID);
    CHECK(table.count==1 && table.primary_crc_valid && table.backup_crc_valid && table.partitions[0].first_lba==40 && table.partitions[0].last_lba==60);
    make_gpt(4096,false,false);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_GPT_VALID);
    make_gpt(512,true,false);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_INVALID);
    make_gpt(512,false,true);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_INVALID);
    make_gpt(512,false,false);
    /* GPT entry metadata may not alias either GPT header sector. */
    le64(media+sector_size+72,1); le32(media+sector_size+16,0);
    le32(media+sector_size+16,crc32(media+sector_size,92));
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_INVALID);
    reset_media(512);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_NONE);
    fail_read=1;
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_IO_ERROR);
    fail_read=0;
    reset_media(520);
    CHECK(usb_preflight_partition_inspect(read_media,0,block_count,sector_size,&table)==USB_PREFLIGHT_PARTITION_UNSUPPORTED);
    puts("PASS: USB physical preflight host identity, geometry, MBR/GPT CRC, overlap, range, malformed identifier, and fail-closed selection checks.");
    return 0;
}
